#include "ArtInbox.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderWriter.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kRecordSuffix = ".artgen.json";
        constexpr StringView kGpuFolderPrefix = "gpu-";
        constexpr StringView kCiFolder = "ci";
        constexpr StringView kCiFolderPrefix = "ci-";
        constexpr StringView kGpuTitle = "My GPU machine";
        constexpr StringView kCiTitle = "CI";
        constexpr StringView kComputerTitle = "This computer";
        // A run that made a model gives the model: the picture beside it only shows it
        constexpr StringView kVariantSuffixes[] = {".glb", ".flac", ".png", ".jpg", ".jpeg", ".webp"};
        constexpr StringView kRawModelSuffix = ".raw.glb";
        constexpr size_t kTimestampDateLength = 19;  // `2026-11-17T12:34:56`
        constexpr size_t kOrderHashBytes = 4;

        /// What a `.artgen.json` says, as far as the inbox lists it
        struct Record {
            String bytes;
            int64_t seed = 0;
            String subject;
            String preset;
            String provider;
            String app;
            String date;  // empty when it holds none that reads
            bool fromCiStore = false;
        };

        StringView KindOfName(StringView name) {
            if (AsciiText::EndsWithIgnoreCase(name, ".glb")) {
                return kKindModel;
            }
            return AsciiText::EndsWithIgnoreCase(name, ".flac") ? kKindAudio : kKindImage;
        }

        /// The first 19 characters of an ISO time in UTC as `ArtGenTimestamp` writes it; empty for any other text
        String NormalizedDate(StringView text) {
            if (text.size() <= kTimestampDateLength || !(text.ends_with("Z") || text.ends_with("+00:00"))) {
                return {};
            }
            String stamp(text.substr(0, kTimestampDateLength));
            stamp += 'Z';
            return ParseArtGenTimestamp(StringView(stamp)) ? stamp : String();
        }

        String DateOfFile(const FileInfo& info) {
            const std::chrono::nanoseconds since(info.modifyTimeNs);
            return ArtGenTimestamp(std::chrono::system_clock::time_point(std::chrono::duration_cast<std::chrono::system_clock::duration>(since)));
        }

        Optional<Record> ReadRecord(const Path& path) {
            auto text = ReadTextFile(path.View(), kArtInboxMaxRecordBytes);
            if (!text) {
                return std::nullopt;
            }
            JsonTape tape;
            if (!tape.Parse(WithoutUtf8Bom(StringView(*text)))) {
                return std::nullopt;
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::nullopt;
            }
            const Optional<int64_t> seed = GetParamInt(root, "seed");
            if (!seed || *seed < 0) {
                return std::nullopt;
            }
            Record record;
            record.seed = *seed;
            record.subject = GetParamString(root, "subject").value_or(String());
            record.preset = GetParamString(root, "preset").value_or(String());
            record.provider = GetParamString(root, "provider").value_or(String());
            record.app = GetParamString(root, "app").value_or(String());
            record.date = NormalizedDate(StringView(GetParamString(root, "date").value_or(String())));
            if (const Optional<JsonView> model = FindParam(root, "modelFile"); model && model->IsObject()) {
                record.fromCiStore = FindParam(*model, "path").has_value();
            }
            record.bytes = std::move(*text);
            return record;
        }

        /// Two records with the same key are copies of one variant
        String CopyKey(const Record& record, uint64_t fileSize) {
            const Sha256Digest digest = Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(record.bytes.data()), record.bytes.size()));
            String key;
            for (const uint8_t byte : digest) {
                key += Format("{:02x}", byte);
            }
            key += Format(":{}", fileSize);
            return key;
        }

        String OrderId(StringView folder, StringView preset, StringView subject) {
            const String named = Format("{}\n{}", preset, subject);
            const Sha256Digest digest = Sha256(Span<const uint8_t>(reinterpret_cast<const uint8_t*>(named.data()), named.size()));
            String id(folder);
            id += '#';
            for (size_t index = 0; index < kOrderHashBytes; ++index) {
                id += Format("{:02x}", digest[index]);
            }
            return id;
        }

        StringView FirstName(StringView folder) {
            return folder.substr(0, folder.find('/'));
        }

        Pair<ArtInboxSource, String> SourceOf(StringView folder, const Optional<Record>& record) {
            const StringView first = FirstName(folder);
            if (first.starts_with(kGpuFolderPrefix)) {
                return {ArtInboxSource::Gpu, String(kGpuTitle)};
            }
            if (first == kCiFolder || first.starts_with(kCiFolderPrefix) || (record && record->fromCiStore)) {
                return {ArtInboxSource::Ci, String(kCiTitle)};
            }
            if (record && !record->provider.empty() && StringView(record->provider) != "comfyui" && StringView(record->provider) != kArtGenGpuProvider) {
                String title = record->provider;
                if (title[0] >= 'a' && title[0] <= 'z') {
                    title[0] = static_cast<char>(title[0] - 'a' + 'A');
                }
                return {ArtInboxSource::Provider, std::move(title)};
            }
            return {ArtInboxSource::Computer, String(kComputerTitle)};
        }

        class Collector {
        public:
            /// Adds @p variant to the order of @p folder, @p preset and @p subject; a seed already there stays with the newer one
            ArtInboxOrder& Add(StringView folder, StringView preset, StringView subject, ArtInboxVariant variant, const Optional<Record>& record) {
                String id = OrderId(folder, preset, subject);
                const auto [it, isNew] = _byId.try_emplace(id, orders.size());
                if (isNew) {
                    ArtInboxOrder& order = orders.emplace_back();
                    order.id = std::move(id);
                    order.folder = String(folder);
                    order.preset = String(preset);
                    order.subject = String(subject);
                }
                ArtInboxOrder& order = orders[it->second];
                if (order.date.empty() || variant.date > order.date) {
                    order.date = variant.date;
                    order.app = record ? record->app : String();
                    auto [source, title] = SourceOf(folder, record);
                    order.source = source;
                    order.sourceTitle = std::move(title);
                }
                const auto same = std::find_if(order.variants.begin(), order.variants.end(), [&](const ArtInboxVariant& known) { return known.seed == variant.seed; });
                if (same == order.variants.end()) {
                    order.variants.push_back(std::move(variant));
                } else if (variant.date > same->date) {
                    *same = std::move(variant);
                }
                return order;
            }

            Vector<ArtInboxOrder> orders;

        private:
            HashMap<String, size_t> _byId;
        };

        /// The variant of a set's job: its files by the manifest; the record may be missing
        void AddSetRows(const Path& appRoot, const ArtGenSet& set, Collector& collector, HashSet<String>& copies) {
            for (const ArtGenSetJob& job : set.jobs) {
                const String folder = OutDirOf(StringView(set.name), StringView(job.name));
                for (const ArtGenSetVariant& entry : job.variants) {
                    const Path file = AbsoluteInSet(appRoot, StringView(set.name), StringView(entry.file));
                    const Optional<FileInfo> info = file.Empty() ? Optional<FileInfo>() : GetFileInfo(file.View());
                    if (!info || info->kind != FileKind::File) {
                        continue;
                    }
                    const Path recordPath = AbsoluteInSet(appRoot, StringView(set.name), StringView(entry.provenance));
                    const Optional<Record> record = recordPath.Empty() ? Optional<Record>() : ReadRecord(recordPath);
                    if (record) {
                        copies.insert(CopyKey(*record, info->size));
                    }
                    ArtInboxVariant variant{entry.seed, String(file.View()), record ? String(recordPath.View()) : String(), entry.kind,
                                            record && !record->date.empty() ? record->date : DateOfFile(*info)};
                    ArtInboxOrder& order = collector.Add(StringView(folder), StringView(set.preset), StringView(job.subject), std::move(variant), record);
                    order.set = set.name;
                    order.job = job.name;
                    order.setPick = job.pick;
                    if (set.target == ArtGenTarget::Gpu) {
                        order.source = ArtInboxSource::Gpu;
                        order.sourceTitle = String(kGpuTitle);
                    }
                }
            }
        }

        /// The records under `artgen/out/` outside the set folders, relative to it, sorted
        Vector<String> FindRecords(const Path& outRoot, const HashSet<String>& setFolders) {
            Vector<String> records;
            size_t entries = 0;
            const auto listed = WalkDirectory(outRoot.View(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
                if (kind == FileKind::File && relative.ends_with(kRecordSuffix) && !setFolders.contains(String(FirstName(relative))) &&
                    static_cast<size_t>(std::count(relative.begin(), relative.end(), '/')) < kArtInboxMaxDepth) {
                    records.emplace_back(relative);
                }
                return ++entries < kArtInboxMaxEntries;
            });
            if (!listed) {
                return records;
            }
            std::sort(records.begin(), records.end());
            if (records.size() > kArtInboxMaxRecords) {
                records.resize(kArtInboxMaxRecords);
            }
            return records;
        }

        void AddRecord(const Path& outRoot, StringView relative, const HashSet<String>& copies, Collector& collector) {
            const StringView stem = relative.substr(0, relative.size() - kRecordSuffix.size());
            Path file;
            Optional<FileInfo> info;
            for (const StringView suffix : kVariantSuffixes) {
                const String name = Format("{}{}", stem, suffix);
                if (AsciiText::EndsWithIgnoreCase(StringView(name), kRawModelSuffix)) {
                    continue;
                }
                file = outRoot / StringView(name);
                info = GetFileInfo(file.View());
                if (info && info->kind == FileKind::File) {
                    break;
                }
                info.reset();
            }
            if (!info) {
                return;
            }
            const Path recordPath = outRoot / relative;
            const Optional<Record> record = ReadRecord(recordPath);
            if (!record || copies.contains(CopyKey(*record, info->size))) {
                return;
            }
            const size_t slash = relative.rfind('/');
            const StringView folder = slash == StringView::npos ? StringView() : relative.substr(0, slash);
            ArtInboxVariant variant{record->seed, String(file.View()), String(recordPath.View()), String(KindOfName(file.View())), record->date.empty() ? DateOfFile(*info) : record->date};
            collector.Add(folder, StringView(record->preset), StringView(record->subject), std::move(variant), record);
        }

    }  // namespace

    Vector<ArtInboxOrder> ScanArtInbox(const Path& appRoot) {
        Collector collector;
        HashSet<String> copies;
        HashSet<String> setFolders;
        for (const ArtGenSet& set : LoadSets(appRoot)) {
            setFolders.insert(set.name);
            AddSetRows(appRoot, set, collector, copies);
        }
        const Path outRoot = appRoot / kArtGenOutFolder;
        for (const String& relative : FindRecords(outRoot, setFolders)) {
            AddRecord(outRoot, StringView(relative), copies, collector);
        }
        for (ArtInboxOrder& order : collector.orders) {
            std::sort(order.variants.begin(), order.variants.end(), [](const ArtInboxVariant& left, const ArtInboxVariant& right) { return left.seed < right.seed; });
            order.kind = order.variants.front().kind;
        }
        std::sort(collector.orders.begin(), collector.orders.end(),
                  [](const ArtInboxOrder& left, const ArtInboxOrder& right) { return left.date != right.date ? left.date > right.date : left.id < right.id; });
        return std::move(collector.orders);
    }

    String ArtInboxPresetDataOf(StringView recordPath) {
        const auto text = ReadTextFile(recordPath, kArtInboxMaxRecordBytes);
        JsonTape tape;
        if (!text || !tape.Parse(WithoutUtf8Bom(StringView(*text)))) {
            return {};
        }
        const Optional<JsonView> data = FindParam(JsonView(tape, 0), "presetData");
        return data && data->IsObject() ? SortedTextOf(*data) : String();
    }

    void ArtInbox::SetRoot(StringView appRoot) {
        if (StringView(_appRoot) == appRoot) {
            return;
        }
        _appRoot = String(appRoot);
        _state = _appRoot.empty() ? ArtInboxState() : ArtInboxState::Load(Path(appRoot));
        _appName = _appRoot.empty() ? String() : ArtGenOrderAppName(Path(appRoot));
        Rescan();
    }

    void ArtInbox::Rescan() {
        _orders = _appRoot.empty() ? Vector<ArtInboxOrder>() : ScanArtInbox(Path(StringView(_appRoot)));
        const Path root{StringView(_appRoot)};
        for (ArtInboxOrder& order : _orders) {
            // The service names a project by its folder, an order of the machine by the same name made fit for the server
            if (!order.app.empty() && order.app != _appName && StringView(order.app) != root.Filename().View()) {
                order.madeFor = order.app;
            }
        }
        ++_version;
    }

    const ArtInboxOrder* ArtInbox::Find(StringView id) const {
        const auto it = std::find_if(_orders.begin(), _orders.end(), [id](const ArtInboxOrder& order) { return StringView(order.id) == id; });
        return it != _orders.end() ? &*it : nullptr;
    }

    bool ArtInbox::IsSeen(StringView id) const {
        const ArtInboxMark* mark = _state.Find(id);
        return mark != nullptr && mark->seen;
    }

    Optional<int64_t> ArtInbox::ChosenOf(const ArtInboxOrder& order) const {
        const ArtInboxMark* mark = _state.Find(StringView(order.id));
        const Optional<int64_t> chosen = mark != nullptr && mark->chosen ? mark->chosen : order.setPick;
        return chosen && !IsRejected(StringView(order.id), *chosen) ? chosen : Optional<int64_t>();
    }

    bool ArtInbox::IsRejected(StringView id, int64_t seed) const {
        const ArtInboxMark* mark = _state.Find(id);
        return mark != nullptr && mark->IsRejected(seed);
    }

    std::expected<void, String> ArtInbox::Save() {
        ++_version;
        return _state.Save(Path(StringView(_appRoot)));
    }

    std::expected<void, String> ArtInbox::MarkSeen(StringView id) {
        if (Find(id) == nullptr) {
            return std::unexpected(Format("no order '{}'", id));
        }
        if (IsSeen(id)) {
            return {};
        }
        _state.At(id).seen = true;
        return Save();
    }

    std::expected<void, String> ArtInbox::SetChoice(StringView id, Optional<int64_t> seed, ArtInboxChoice choice) {
        const ArtInboxOrder* order = Find(id);
        if (order == nullptr) {
            return std::unexpected(Format("no order '{}'", id));
        }
        if (seed && std::none_of(order->variants.begin(), order->variants.end(), [&](const ArtInboxVariant& variant) { return variant.seed == *seed; })) {
            return std::unexpected(Format("the order '{}' has no variant of seed {}", id, *seed));
        }
        if (!seed && choice == ArtInboxChoice::Chosen) {
            return std::unexpected(String("a choice names a seed"));
        }
        ArtInboxMark& mark = _state.At(id);
        const auto unreject = [&mark](int64_t taken) { mark.rejected.erase(std::remove(mark.rejected.begin(), mark.rejected.end(), taken), mark.rejected.end()); };
        const auto reject = [&mark](int64_t taken) {
            if (!mark.IsRejected(taken)) {
                mark.rejected.push_back(taken);
            }
            if (mark.chosen == taken) {
                mark.chosen.reset();
            }
        };
        switch (choice) {
            case ArtInboxChoice::Chosen:
                unreject(*seed);
                mark.chosen = seed;
                break;
            case ArtInboxChoice::Rejected:
                if (seed) {
                    reject(*seed);
                } else {
                    for (const ArtInboxVariant& variant : order->variants) {
                        reject(variant.seed);
                    }
                }
                break;
            case ArtInboxChoice::None:
                if (seed) {
                    unreject(*seed);
                    if (mark.chosen == seed) {
                        mark.chosen.reset();
                    }
                } else {
                    mark.rejected.clear();
                    mark.chosen.reset();
                }
                break;
        }
        return Save();
    }

    std::expected<void, String> ArtInbox::NoteAccepted(StringView id, int64_t seed, StringView name) {
        if (auto chosen = SetChoice(id, seed, ArtInboxChoice::Chosen); !chosen) {
            return chosen;
        }
        _state.At(id).accepted = String(name);
        return Save();
    }

}  // namespace BECore
