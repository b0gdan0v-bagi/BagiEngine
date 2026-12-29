#include "ArtInbox.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuFiles.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderWriter.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kGpuFolderPrefix = "gpu-";
        constexpr StringView kCiFolder = "ci";
        constexpr StringView kCiFolderPrefix = "ci-";
        constexpr StringView kGpuTitle = "My GPU machine";
        constexpr StringView kCiTitle = "CI";
        constexpr StringView kComputerTitle = "This computer";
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
            String key = ArtGenGpuHexOf(digest);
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

        /// The id of the server order whose folder @p folder is; empty for any other folder
        StringView ServerIdOfFolder(StringView folder) {
            if (!folder.starts_with(kGpuFolderPrefix)) {
                return {};
            }
            const StringView id = folder.substr(kGpuFolderPrefix.size());
            return IsArtGenGpuId(id) ? id : StringView();
        }

        /// Which variant of a set a copy of its files is
        struct CopyOf {
            String order;
            int64_t seed = 0;
        };

        /// Says @p word of the variant @p seed of @p order in @p mark; a chosen one joins those chosen already
        void Say(ArtInboxMark& mark, const ArtInboxOrder& order, int64_t seed, ArtInboxChoice word) {
            // A set row nothing was said of holds the manifest's pick, which the list starts from once something changes it
            const bool picked = word == ArtInboxChoice::Chosen ? order.setPick.has_value() : order.setPick == seed && word == ArtInboxChoice::None;
            if (!mark.chosen && picked) {
                mark.chosen = Vector<int64_t>{*order.setPick};
            }
            mark.rejected.erase(std::remove(mark.rejected.begin(), mark.rejected.end(), seed), mark.rejected.end());
            if (word == ArtInboxChoice::Rejected) {
                mark.rejected.push_back(seed);
            }
            if (word == ArtInboxChoice::Chosen) {
                if (!mark.chosen) {
                    mark.chosen.emplace();
                }
                if (std::find(mark.chosen->begin(), mark.chosen->end(), seed) == mark.chosen->end()) {
                    mark.chosen->push_back(seed);
                }
            } else if (mark.chosen) {
                mark.chosen->erase(std::remove(mark.chosen->begin(), mark.chosen->end(), seed), mark.chosen->end());
            }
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

            /// The variant @p copy names; null when the order holds none of its seed
            ArtInboxVariant* Find(const CopyOf& copy) {
                const auto it = _byId.find(copy.order);
                if (it == _byId.end()) {
                    return nullptr;
                }
                Vector<ArtInboxVariant>& variants = orders[it->second].variants;
                const auto found = std::find_if(variants.begin(), variants.end(), [&](const ArtInboxVariant& variant) { return variant.seed == copy.seed; });
                return found != variants.end() ? &*found : nullptr;
            }

            Vector<ArtInboxOrder> orders;

        private:
            HashMap<String, size_t> _byId;
        };

        /// The variant of a set's job: its files by the manifest; the record may be missing
        void AddSetRows(const Path& appRoot, const ArtGenSet& set, Collector& collector, HashMap<String, CopyOf>& copies) {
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
                    ArtInboxVariant variant{entry.seed, String(file.View()), record ? String(recordPath.View()) : String(), entry.kind,
                                            record && !record->date.empty() ? record->date : DateOfFile(*info)};
                    variant.fileSize = info->size;
                    variant.fileTimeNs = info->modifyTimeNs;
                    ArtInboxOrder& order = collector.Add(StringView(folder), StringView(set.preset), StringView(job.subject), std::move(variant), record);
                    order.set = set.name;
                    order.job = job.name;
                    order.setPick = job.pick;
                    if (record) {
                        copies.try_emplace(CopyKey(*record, info->size), CopyOf{order.id, entry.seed});
                    }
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
                if (kind == FileKind::File && relative.ends_with(kArtGenGpuRecordSuffix) && !setFolders.contains(String(FirstName(relative))) &&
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

        void AddRecord(const Path& outRoot, StringView relative, const HashMap<String, CopyOf>& copies, Collector& collector) {
            const StringView stem = relative.substr(0, relative.size() - kArtGenGpuRecordSuffix.size());
            Path file;
            Optional<FileInfo> info;
            for (const StringView suffix : kArtGenGpuVariantSuffixes) {
                const String name = Format("{}{}", stem, suffix);
                if (AsciiText::EndsWithIgnoreCase(StringView(name), kArtGenGpuRawModelSuffix)) {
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
            if (!record) {
                return;
            }
            const size_t slash = relative.rfind('/');
            const StringView folder = slash == StringView::npos ? StringView() : relative.substr(0, slash);
            const StringView serverId = ServerIdOfFolder(folder);
            if (const auto copy = copies.find(CopyKey(*record, info->size)); copy != copies.end()) {
                // Not listed again, but the copy in the order's folder says which file of the server the set's variant is
                if (ArtInboxVariant* known = serverId.empty() ? nullptr : collector.Find(copy->second); known != nullptr && known->serverId.empty()) {
                    known->serverId = String(serverId);
                    known->serverFile = String(file.Filename().View());
                }
                return;
            }
            ArtInboxVariant variant{record->seed, String(file.View()), String(recordPath.View()), String(ArtGenGpuKindOfFile(file.View()).value_or(kKindImage)),
                                    record->date.empty() ? DateOfFile(*info) : record->date};
            variant.fileSize = info->size;
            variant.fileTimeNs = info->modifyTimeNs;
            if (!serverId.empty()) {
                variant.serverId = String(serverId);
                variant.serverFile = String(file.Filename().View());
            }
            collector.Add(folder, StringView(record->preset), StringView(record->subject), std::move(variant), record);
        }

    }  // namespace

    Vector<ArtInboxOrder> ScanArtInbox(const Path& appRoot) {
        Collector collector;
        HashMap<String, CopyOf> copies;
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
        for (ArtInboxOrder& order : _orders) {
            if (IsAnotherApp(StringView(order.app))) {
                order.madeFor = order.app;
            }
        }
        ++_version;
    }

    bool ArtInbox::IsAnotherApp(StringView app) const {
        // The service names a project by its folder, an order of the machine by the same name made fit for the server
        return !app.empty() && app != StringView(_appName) && app != Path(StringView(_appRoot)).Filename().View();
    }

    const ArtInboxOrder* ArtInbox::Find(StringView id) const {
        const auto it = std::find_if(_orders.begin(), _orders.end(), [id](const ArtInboxOrder& order) { return StringView(order.id) == id; });
        return it != _orders.end() ? &*it : nullptr;
    }

    bool ArtInbox::IsSeen(StringView id) const {
        const ArtInboxMark* mark = _state.Find(id);
        return mark != nullptr && mark->seen;
    }

    bool ArtInbox::IsChosen(const ArtInboxOrder& order, int64_t seed) const {
        const ArtInboxMark* mark = _state.Find(StringView(order.id));
        if (mark != nullptr && mark->IsRejected(seed)) {
            return false;
        }
        if (mark != nullptr && mark->chosen) {
            return std::find(mark->chosen->begin(), mark->chosen->end(), seed) != mark->chosen->end();
        }
        return order.setPick == seed;
    }

    Optional<int64_t> ArtInbox::ChosenOf(const ArtInboxOrder& order) const {
        const ArtInboxMark* mark = _state.Find(StringView(order.id));
        if (mark != nullptr && mark->chosen) {
            const auto it = std::find_if(mark->chosen->begin(), mark->chosen->end(), [mark](int64_t seed) { return !mark->IsRejected(seed); });
            return it != mark->chosen->end() ? Optional<int64_t>(*it) : Optional<int64_t>();
        }
        return order.setPick && !IsRejected(StringView(order.id), *order.setPick) ? order.setPick : Optional<int64_t>();
    }

    bool ArtInbox::IsRejected(StringView id, int64_t seed) const {
        const ArtInboxMark* mark = _state.Find(id);
        return mark != nullptr && mark->IsRejected(seed);
    }

    ArtInboxChoice ArtInbox::WordOf(const ArtInboxOrder& order, int64_t seed) const {
        if (IsRejected(StringView(order.id), seed)) {
            return ArtInboxChoice::Rejected;
        }
        return IsChosen(order, seed) ? ArtInboxChoice::Chosen : ArtInboxChoice::None;
    }

    ArtInboxChoice ArtInbox::ServerWordOf(StringView id, int64_t seed) const {
        const ArtInboxMark* mark = _state.Find(id);
        return mark != nullptr ? mark->ServerWordOf(seed) : ArtInboxChoice::None;
    }

    std::expected<void, String> ArtInbox::Save() {
        ++_version;
        return _state.Save(Path(StringView(_appRoot)));
    }

    std::expected<void, String> ArtInbox::NoteFetched(StringView serverId) {
        _state.NoteFetched(serverId);
        return Save();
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
        if (seed && choice == ArtInboxChoice::Chosen) {
            mark.chosen = Vector<int64_t>();
        }
        if (seed) {
            Say(mark, *order, *seed, choice);
        } else if (choice == ArtInboxChoice::Rejected) {
            for (const ArtInboxVariant& variant : order->variants) {
                Say(mark, *order, variant.seed, choice);
            }
        } else {
            mark.rejected.clear();
            mark.chosen.reset();
            // An empty list, not an absent one: a set row's pick is marked no longer
            if (order->setPick) {
                mark.chosen = Vector<int64_t>();
            }
        }
        return Save();
    }

    std::expected<void, String> ArtInbox::ApplyServerChoices(StringView id, const Vector<ArtInboxWord>& here, const Vector<ArtInboxWord>& server) {
        const ArtInboxOrder* order = Find(id);
        if (order == nullptr) {
            return std::unexpected(Format("no order '{}'", id));
        }
        if (here.empty() && server.empty()) {
            return {};
        }
        ArtInboxMark& mark = _state.At(id);
        for (const ArtInboxWord& word : here) {
            Say(mark, *order, word.seed, word.choice);
        }
        for (const ArtInboxWord& word : server) {
            mark.SetServerWord(word.seed, word.choice);
        }
        return Save();
    }

    std::expected<void, String> ArtInbox::NotePicked(StringView set, StringView job, int64_t seed) {
        const auto order = std::find_if(_orders.begin(), _orders.end(), [&](const ArtInboxOrder& row) { return StringView(row.set) == set && StringView(row.job) == job; });
        if (order == _orders.end()) {
            return {};
        }
        const bool moved = order->setPick != seed;
        order->setPick = seed;
        const ArtInboxMark* mark = _state.Find(StringView(order->id));
        if (mark != nullptr && (mark->chosen || mark->IsRejected(seed))) {
            ArtInboxMark& kept = _state.At(StringView(order->id));
            kept.chosen.reset();
            kept.rejected.erase(std::remove(kept.rejected.begin(), kept.rejected.end(), seed), kept.rejected.end());
            return Save();
        }
        if (moved) {
            ++_version;
        }
        return {};
    }

    std::expected<void, String> ArtInbox::NoteAccepted(StringView id, int64_t seed, StringView name) {
        if (auto chosen = SetChoice(id, seed, ArtInboxChoice::Chosen); !chosen) {
            return chosen;
        }
        _state.At(id).accepted = String(name);
        return Save();
    }

}  // namespace BECore
