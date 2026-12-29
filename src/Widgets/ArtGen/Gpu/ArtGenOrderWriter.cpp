#include "ArtGenOrderWriter.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Base64.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/ArtGenPresetForm.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderPictures.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>

namespace BECore {

    namespace {

        constexpr size_t kMaxJsonFileBytes = 1024 * 1024;
        // MAX_REFERENCE_BYTES of the Python reader
        constexpr size_t kMaxPictureFileBytes = 16 * 1024 * 1024;
        constexpr size_t kMaxSubjectCharacters = 500;
        constexpr size_t kMaxObjectNameBytes = 48;
        constexpr size_t kMaxAppNameBytes = 40;
        constexpr size_t kMaxPicturePathBytes = 200;
        constexpr size_t kMaxSegmentBytes = 100;
        constexpr StringView kDefaultDraftName = "draft";
        constexpr StringView kDefaultAppName = "app";
        constexpr StringView kSketchesFolder = "artgen/sketches";

        /// Where the order is read from
        struct Folders {
            Path app;  // canonical
            Path engine;
        };

        struct Preset {
            String name;
            String data;  // CompactObject() of its file or draft
            String workflow;
            bool carried = false;                 // the machine does not have it
            String kind;                          // of its workflow
            Optional<ArtGenReference> reference;  // its own
        };

        struct Workflow {
            String name;
            String graph;
            String inputs;
            bool carried = false;
            String kind;
            Vector<String> mapped;  // of its `reference` map
        };

        struct Order {
            String app;
            bool listed = false;  // `subjects`, not the one `subject`
            Vector<ArtGenOrderItem> items;
            Optional<int64_t> seed;
            Vector<Preset> presets;
            Optional<ArtGenReference> reference;  // the run's
            Vector<Workflow> workflows;           // the carried ones, by name
            Vector<ArtGenOrderPicture> pictures;
        };

        bool IsFile(StringView path) {
            const Optional<FileInfo> info = GetFileInfo(path);
            return info && info->kind == FileKind::File;
        }

        /// A name of a preset or a workflow: it becomes a file name, so it is also no path and no device
        bool IsPresetName(StringView name) {
            // The rule of an id: 1 to 64 of `A-Z a-z 0-9 _ -`
            return IsArtGenGpuId(name) && !IsArtGenGpuDeviceName(name);
        }

        /// The characters of a UTF-8 text: every byte but a continuation
        bool StartsCharacter(char symbol) {
            return (static_cast<uint8_t>(symbol) & 0xC0) != 0x80;
        }

        bool IsC1Control(StringView text, size_t at) {
            return static_cast<uint8_t>(text[at]) == 0xC2 && at + 1 < text.size() && static_cast<uint8_t>(text[at + 1]) >= 0x80 && static_cast<uint8_t>(text[at + 1]) <= 0x9F;
        }

        /// A subject as the reader of the order makes it: one line, a run of blanks one space
        std::expected<String, String> OneLine(StringView text, StringView what) {
            constexpr StringView kBlanks = " \t\n\v\f\r\x1C\x1D\x1E\x1F";
            String line;
            size_t characters = 0;
            bool blank = false;
            for (size_t i = 0; i < text.size(); ++i) {
                const char symbol = text[i];
                if (kBlanks.find(symbol) != StringView::npos) {
                    blank = true;
                    continue;
                }
                if (static_cast<uint8_t>(symbol) < ' ' || symbol == '\x7F' || IsC1Control(text, i)) {
                    return std::unexpected(Format("{} holds a control character", what));
                }
                if (blank && !line.empty()) {
                    line.push_back(' ');
                    ++characters;
                }
                blank = false;
                line.push_back(symbol);
                characters += StartsCharacter(symbol) ? 1 : 0;
            }
            if (line.empty()) {
                return std::unexpected(Format("{} is empty", what));
            }
            if (characters > kMaxSubjectCharacters) {
                return std::unexpected(Format("{} is {} characters, at most {}", what, characters, kMaxSubjectCharacters));
            }
            return line;
        }

        bool IsAppName(StringView name) {
            const auto allowed = [](char symbol) { return AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '_' || symbol == '-'; };
            return !name.empty() && name.size() <= kMaxAppNameBytes && (AsciiText::IsAlpha(name.front()) || AsciiText::IsDigit(name.front())) && std::all_of(name.begin(), name.end(), allowed) &&
                   !AsciiText::EqualsIgnoreCase(name, "inbox") && !IsArtGenGpuDeviceName(name);
        }

        /// `fitted_app_name` of the Python writer: the folder's name made into one IsAppName() takes
        String FitAppName(StringView folder) {
            String fitted;
            for (const char symbol : folder) {
                if (!StartsCharacter(symbol)) {
                    continue;
                }
                const bool kept = AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '_' || symbol == '-';
                fitted.push_back(kept ? symbol : '_');
            }
            fitted.erase(0, std::min(fitted.find_first_not_of("_-"), fitted.size()));
            fitted = String(StringView(fitted).substr(0, kMaxAppNameBytes));
            if (fitted.empty()) {
                fitted = kDefaultAppName;
            }
            if (IsAppName(fitted)) {
                return fitted;
            }
            const String prefixed = Format("{}-{}", kDefaultAppName, fitted);
            return String(StringView(prefixed).substr(0, kMaxAppNameBytes));
        }

        /// The name a draft is ordered under
        String FitPresetName(StringView name) {
            String fitted;
            for (const char symbol : name) {
                if (StartsCharacter(symbol) && fitted.size() < kMaxArtGenGpuIdBytes) {
                    const bool kept = AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '_' || symbol == '-';
                    fitted.push_back(kept ? symbol : '_');
                }
            }
            return IsPresetName(fitted) ? fitted : String(kDefaultDraftName);
        }

        /// Of a key written twice the last value stands, at the first one's place: what the reader of the order takes, so what is checked here
        void WriteInFileOrder(JsonWriter& writer, JsonView value) {
            if (value.IsObject()) {
                Vector<Pair<String, JsonView>> members;
                for (const JsonMember member : value.Members()) {
                    String key;
                    member.key.ReadText(key);
                    const auto found = std::find_if(members.begin(), members.end(), [&](const Pair<String, JsonView>& taken) { return taken.first == key; });
                    if (found != members.end()) {
                        found->second = member.value;
                    } else {
                        members.emplace_back(std::move(key), member.value);
                    }
                }
                writer.BeginObject();
                for (const auto& [key, member] : members) {
                    writer.Key(key);
                    WriteInFileOrder(writer, member);
                }
                writer.EndObject();
            } else if (value.IsArray()) {
                writer.BeginArray();
                for (const JsonView item : value.Items()) {
                    WriteInFileOrder(writer, item);
                }
                writer.EndArray();
            } else if (value.IsString()) {
                String text;
                value.ReadText(text);
                writer.Value(StringView(text));
            } else {
                writer.Raw(value.Raw());
            }
        }

        /// A JSON object as compact text with its keys in their order
        std::expected<String, String> CompactObject(StringView text, StringView what) {
            JsonTape tape;
            if (const auto parsed = tape.Parse(WithoutUtf8Bom(text)); !parsed) {
                return std::unexpected(Format("{} is no JSON: {} at offset {}", what, parsed.error().message, parsed.error().offset));
            }
            const JsonView root(tape, 0);
            if (!root.IsObject()) {
                return std::unexpected(Format("{} is no JSON object", what));
            }
            String compact;
            JsonWriter writer(compact);
            WriteInFileOrder(writer, root);
            return compact;
        }

        /// The file @p relative of the project with its links followed; one that leaves the project is not read
        std::expected<String, String> ResolveInProject(const Folders& folders, StringView relative) {
            auto real = CanonicalPath((folders.app / relative).View());
            if (!real) {
                return std::unexpected(Format("'{}' cannot be read: {}", relative, real.error()));
            }
            if (!Path(*real).IsUnder(folders.app)) {
                return std::unexpected(Format("'{}' leads out of the project, so it is not sent", relative));
            }
            return real;
        }

        bool HasProjectFile(const Folders& folders, StringView kind, StringView file) {
            return IsFile((folders.app / "artgen" / kind / file).View());
        }

        bool HasEngineFile(const Folders& folders, StringView kind, StringView file) {
            return IsFile((folders.engine / kind / file).View());
        }

        /// CompactObject() of `<kind>/<file>`: the project's when @p own, else the engine's
        std::expected<String, String> ReadArtGenJson(const Folders& folders, bool own, StringView kind, StringView file) {
            const String relative = Format("artgen/{}/{}", kind, file);
            String path = String((folders.engine / kind / file).View());
            if (own) {
                auto real = ResolveInProject(folders, relative);
                if (!real) {
                    return std::unexpected(std::move(real.error()));
                }
                path = std::move(*real);
            }
            const auto text = ReadTextFile(path, kMaxJsonFileBytes);
            if (!text) {
                return std::unexpected(Format("'{}' cannot be read: {}", relative, text.error()));
            }
            return CompactObject(*text, relative);
        }

        std::expected<Workflow, String> ReadWorkflow(const Folders& folders, StringView name) {
            Workflow workflow;
            workflow.name = name;
            const String graphFile = Format("{}.json", name);
            const String inputsFile = Format("{}.inputs.json", name);
            workflow.carried = HasProjectFile(folders, "workflows", graphFile);
            if (!workflow.carried && !HasEngineFile(folders, "workflows", graphFile)) {
                return std::unexpected(Format("there is no workflow '{}' in the project's artgen/workflows/ or the engine's", name));
            }
            auto graph = ReadArtGenJson(folders, workflow.carried, "workflows", graphFile);
            if (!graph) {
                return std::unexpected(std::move(graph.error()));
            }
            auto inputs = ReadArtGenJson(folders, workflow.carried, "workflows", inputsFile);
            if (!inputs) {
                return std::unexpected(std::move(inputs.error()));
            }
            workflow.graph = std::move(*graph);
            workflow.inputs = std::move(*inputs);

            JsonTape tape;
            static_cast<void>(tape.Parse(workflow.inputs));
            const JsonView root(tape, 0);
            workflow.kind = GetParamString(root, "kind").value_or(String(kKindImage));
            if (const Optional<JsonView> map = FindParam(root, "reference")) {
                for (const JsonMember member : map->Members()) {
                    String mapped;
                    if (!member.value.ReadText(mapped) || !IsPresetName(mapped)) {
                        return std::unexpected(Format("the \"reference\" of the workflow '{}' names no workflow", name));
                    }
                    workflow.mapped.push_back(std::move(mapped));
                }
            }
            return workflow;
        }

        std::expected<Preset, String> ReadPreset(const Folders& folders, StringView name, StringView draft) {
            Preset preset;
            preset.name = name;
            const String file = Format("{}.json", name);
            preset.carried = !draft.empty() || HasProjectFile(folders, "presets", file);
            if (!preset.carried && !HasEngineFile(folders, "presets", file)) {
                return std::unexpected(Format("there is no preset '{}' in the project's artgen/presets/ or the engine's", name));
            }
            auto data = draft.empty() ? ReadArtGenJson(folders, preset.carried, "presets", file) : CompactObject(draft, "the edited preset");
            if (!data) {
                return std::unexpected(std::move(data.error()));
            }
            preset.data = std::move(*data);

            JsonTape tape;
            static_cast<void>(tape.Parse(preset.data));
            const JsonView root(tape, 0);
            if (const String provider = ArtGenProviderOfContent(root); StringView(provider) != kArtGenDefaultProvider) {
                return std::unexpected(Format("the preset '{}' is for the provider '{}': the GPU machine runs only '{}' presets", name, provider, kArtGenDefaultProvider));
            }
            if (const auto shape = CheckArtGenPresetShape(root); !shape) {
                return std::unexpected(Format("the preset '{}': {}", name, shape.error()));
            }
            preset.workflow = GetParamString(root, "workflow").value_or(String());
            if (!IsPresetName(preset.workflow)) {
                return std::unexpected(Format("the preset '{}' names no usable workflow", name));
            }
            const auto workflow = ReadWorkflow(folders, preset.workflow);
            if (!workflow) {
                return std::unexpected(workflow.error());
            }
            preset.kind = workflow->kind;
            if (const Optional<JsonView> reference = FindParam(root, "reference")) {
                auto read = ReadArtGenReference(*reference);
                if (!read) {
                    return std::unexpected(Format("the preset '{}': {}", name, read.error()));
                }
                preset.reference = std::move(*read);
            }
            return preset;
        }

        /// The preset @p name of the order, read once
        std::expected<void, String> AddPreset(const Folders& folders, Vector<Preset>& presets, StringView name, StringView draft) {
            for (const Preset& preset : presets) {
                if (preset.name == name) {
                    return {};
                }
                if (AsciiText::EqualsIgnoreCase(preset.name, name)) {
                    return std::unexpected(Format("two presets of the run differ only in case, '{}' and '{}'", preset.name, name));
                }
            }
            if (!IsPresetName(name)) {
                return std::unexpected(Format("'{}' is no preset name: 1 to 64 of A-Z a-z 0-9 _ -", name));
            }
            auto preset = ReadPreset(folders, name, draft);
            if (!preset) {
                return std::unexpected(std::move(preset.error()));
            }
            presets.push_back(std::move(*preset));
            return {};
        }

        std::expected<void, String> TakeItems(const Vector<ArtGenOrderItem>& items, Order& order) {
            if (items.empty()) {
                return std::unexpected(String("an order needs a subject"));
            }
            order.listed = items.size() > 1 || !items.front().name.empty();
            for (const ArtGenOrderItem& item : items) {
                if (order.listed) {
                    if (!IsArtGenGpuId(item.name) || item.name.size() > kMaxObjectNameBytes) {
                        return std::unexpected(Format("the name of an object must be 1 to {} of A-Z a-z 0-9 _ -, not '{}'", kMaxObjectNameBytes, item.name));
                    }
                    const auto same = [&](const ArtGenOrderItem& taken) { return AsciiText::EqualsIgnoreCase(taken.name, item.name); };
                    if (std::any_of(order.items.begin(), order.items.end(), same)) {
                        return std::unexpected(Format("the object '{}' is listed twice", item.name));
                    }
                }
                auto text = OneLine(item.text, order.listed ? Format("the text of '{}'", item.name) : String("the subject"));
                if (!text) {
                    return std::unexpected(std::move(text.error()));
                }
                order.items.push_back({item.name, std::move(*text), order.listed ? item.preset : String()});
            }
            return {};
        }

        /// A name of a folder or a file of a carried picture: `SEGMENT` of the Python reader
        bool IsPathSegment(StringView part) {
            const auto word = [](char symbol) { return AsciiText::IsAlpha(symbol) || AsciiText::IsDigit(symbol) || symbol == '_' || symbol == '-'; };
            const auto last = [&](char symbol) { return word(symbol) || symbol == '(' || symbol == ')' || symbol == '+'; };
            const auto inner = [&](char symbol) { return last(symbol) || symbol == ' ' || symbol == '.'; };
            return !part.empty() && part.size() <= kMaxSegmentBytes && word(part.front()) && (part.size() == 1 || last(part.back())) && std::all_of(part.begin(), part.end(), inner) &&
                   !IsArtGenGpuDeviceName(part);
        }

        /// Whether the reader of an order takes @p path for a picture (`_check_path`): relative, so no drive, `..` or leading `/` passes
        bool IsPicturePath(StringView path) {
            if (path.size() > kMaxPicturePathBytes || !(AsciiText::EndsWithIgnoreCase(path, ".png") || AsciiText::EndsWithIgnoreCase(path, ".jpg") || AsciiText::EndsWithIgnoreCase(path, ".jpeg"))) {
                return false;
            }
            for (size_t start = 0; start <= path.size();) {
                const size_t slash = std::min(path.find('/', start), path.size());
                if (!IsPathSegment(path.substr(start, slash - start))) {
                    return false;
                }
                start = slash + 1;
            }
            // What the reader writes the order's own presets and workflows into
            return !AsciiText::StartsWithIgnoreCase(path, "artgen/presets/") && !AsciiText::StartsWithIgnoreCase(path, "artgen/workflows/");
        }

        /// The most bytes a picture can have in an order of @p limit: more, and its base64 alone is over it
        size_t PictureBudget(size_t limit) {
            return limit / 4 * 3;
        }

        std::expected<void, String> AddPicture(const Folders& folders, Vector<ArtGenOrderPicture>& pictures, StringView path, size_t budget, ArtGenOrderPictureCache* cache) {
            for (const ArtGenOrderPicture& picture : pictures) {
                if (picture.path == path) {
                    return {};
                }
                if (AsciiText::EqualsIgnoreCase(picture.path, path)) {
                    return std::unexpected(Format("two pictures of the run differ only in case, '{}' and '{}'", picture.path, path));
                }
            }
            if (!IsPicturePath(path)) {
                return std::unexpected(Format("the picture '{}' cannot go into an order: it needs a path inside the project of plain ASCII names with '/', ending .png, .jpg or .jpeg", path));
            }
            if (pictures.size() >= kMaxArtGenOrderFiles) {
                return std::unexpected(Format("the run needs more than {} pictures, which is what an order holds: order fewer objects", kMaxArtGenOrderFiles));
            }
            const auto real = ResolveInProject(folders, path);
            if (!real) {
                return std::unexpected(real.error());
            }
            // Asked before the bytes are read, so that a file written in between is not remembered as what was read
            const Optional<FileInfo> info = GetFileInfo(*real);
            auto bytes = ReadFileBytes(*real, kMaxPictureFileBytes);
            if (!bytes) {
                return std::unexpected(Format("the picture '{}' cannot be read: {}", path, bytes.error()));
            }
            ArtGenOrderPicture picture{String(path), std::move(*bytes)};
            if (info) {
                picture.file = {*real, info->modifyTimeNs, info->size};
            }
            if (const ArtGenOrderCachedPicture* known = cache != nullptr && info ? cache->Find(picture.file) : nullptr) {
                picture.width = known->width;
                picture.height = known->height;
            } else {
                auto decoded = DecodePngOrJpegImage(picture.bytes, kMaxArtGenOrderPictureSide);
                if (!decoded) {
                    return std::unexpected(Format("the picture '{}' is no PNG or JPEG an order takes: {}", path, decoded.error()));
                }
                picture.width = decoded->width;
                picture.height = decoded->height;
                if (cache != nullptr) {
                    cache->CountDecode();
                    if (info) {
                        cache->Add(picture.file, picture.width, picture.height);
                    }
                }
                // Such a picture is halved for certain; another's pixels are not held, an order may name many
                if (picture.bytes.size() > budget) {
                    picture.decoded = std::move(*decoded);
                }
            }
            pictures.push_back(std::move(picture));
            return {};
        }

        /// The run's reference with every picture named from the project's folder, which is where the order carries it
        std::expected<ArtGenReference, String> NamedFromProject(const Folders& folders, ArtGenReference reference) {
            const auto rename = [&folders](String& image) -> std::expected<void, String> {
                // Refused before the disk is asked: a network path would make Windows connect to the host it names
                if (PathIsNetwork(image)) {
                    return std::unexpected(Format("the reference picture '{}' is a network or device path", image));
                }
                if (!Path(image).IsAbsolute()) {
                    return {};
                }
                const auto real = CanonicalPath(image);
                if (!real || !Path(*real).IsUnder(folders.app)) {
                    return std::unexpected(Format("the reference picture '{}' is not inside the project: only a picture of the project is sent", image));
                }
                image = String(Path(*real).Relative(folders.app).View());
                return {};
            };
            if (const auto renamed = rename(reference.image); !renamed) {
                return std::unexpected(renamed.error());
            }
            for (String& image : reference.moreImages) {
                if (const auto renamed = rename(image); !renamed) {
                    return std::unexpected(renamed.error());
                }
            }
            return reference;
        }

        /// The reference @p preset is run with: the run's replaces its own
        const Optional<ArtGenReference>& ReferenceOf(const Order& order, const Preset& preset) {
            return order.reference ? order.reference : preset.reference;
        }

        bool IsSource(const Optional<ArtGenReference>& reference) {
            return reference && StringView(reference->mode) == kArtGenReferenceSourceMode;
        }

        /// A model is made from a `source` picture, and only a picture follows one by another mode. A wrong pair is refused here, before
        /// the picture leaves this computer for a server that refuses it
        std::expected<void, String> CheckReferenceKind(const Preset& preset, const Optional<ArtGenReference>& reference) {
            if (!reference || preset.kind == (IsSource(reference) ? kKindModel : kKindImage)) {
                return {};
            }
            if (preset.kind == kKindModel) {
                return std::unexpected(Format("the preset '{}' makes a 3D model, which takes only a '{}' picture, not a '{}' one", preset.name, kArtGenReferenceSourceMode, reference->mode));
            }
            if (IsSource(reference)) {
                return std::unexpected(Format("the preset '{}' makes no 3D model, so it takes no '{}' picture", preset.name, kArtGenReferenceSourceMode));
            }
            return std::unexpected(Format("the preset '{}' makes no picture, so it takes no reference", preset.name));
        }

        /// The most bytes the text of @p order may have
        size_t TextLimit(const Order& order) {
            const bool fromPicture = std::any_of(order.presets.begin(), order.presets.end(), [&order](const Preset& preset) { return IsSource(ReferenceOf(order, preset)); });
            return fromPicture ? kMaxArtGenSourceOrderBytes : kMaxArtGenOrderBytes;
        }

        /// The reference pictures of the presets, then the sketches of the objects
        std::expected<void, String> TakePictures(const Folders& folders, Order& order, ArtGenOrderPictureCache* cache) {
            const size_t budget = PictureBudget(TextLimit(order));
            for (const Preset& preset : order.presets) {
                const Optional<ArtGenReference>& reference = ReferenceOf(order, preset);
                if (!reference) {
                    continue;
                }
                if (const auto added = AddPicture(folders, order.pictures, reference->image, budget, cache); !added) {
                    return added;
                }
                for (const String& image : reference->moreImages) {
                    if (const auto added = AddPicture(folders, order.pictures, image, budget, cache); !added) {
                        return added;
                    }
                }
            }
            for (const ArtGenOrderItem& item : order.items) {
                const StringView wanted = item.preset.empty() ? StringView(order.presets.front().name) : StringView(item.preset);
                const auto chosen = std::find_if(order.presets.begin(), order.presets.end(), [&](const Preset& preset) { return preset.name == wanted; });
                if (item.name.empty() || chosen->kind != kKindImage) {
                    continue;
                }
                const String sketch = Format("{}/{}.png", kSketchesFolder, item.name);
                if (!IsFile((folders.app / sketch).View())) {
                    continue;
                }
                if (const auto added = AddPicture(folders, order.pictures, sketch, budget, cache); !added) {
                    return added;
                }
            }
            return {};
        }

        /// The project's own workflows that the presets run, those their reference maps name included
        std::expected<void, String> TakeWorkflows(const Folders& folders, Order& order) {
            Vector<String> wanted;
            for (const Preset& preset : order.presets) {
                wanted.push_back(preset.workflow);
            }
            for (size_t i = 0; i < wanted.size(); ++i) {
                if (std::find(wanted.begin(), wanted.begin() + i, wanted[i]) != wanted.begin() + i) {
                    continue;
                }
                auto workflow = ReadWorkflow(folders, wanted[i]);
                if (!workflow) {
                    return std::unexpected(std::move(workflow.error()));
                }
                wanted.insert(wanted.end(), workflow->mapped.begin(), workflow->mapped.end());
                if (workflow->carried) {
                    order.workflows.push_back(std::move(*workflow));
                }
            }
            std::sort(order.workflows.begin(), order.workflows.end(), [](const Workflow& a, const Workflow& b) { return a.name < b.name; });
            return {};
        }

        void WritePreset(JsonWriter& writer, const Preset& preset, const Optional<ArtGenReference>& run) {
            if (!run) {
                writer.Raw(preset.data);
                return;
            }
            JsonTape tape;
            static_cast<void>(tape.Parse(preset.data));
            bool placed = false;
            writer.BeginObject();
            for (const JsonMember member : JsonView(tape, 0).Members()) {
                String key;
                member.key.ReadText(key);
                writer.Key(key);
                if (key == "reference") {
                    WriteArtGenReference(writer, *run);
                    placed = true;
                } else {
                    writer.Raw(member.value.Raw());
                }
            }
            if (!placed) {
                writer.Key("reference");
                WriteArtGenReference(writer, *run);
            }
            writer.EndObject();
        }

        /// The keys in the order the Python writer gives them
        String WriteBody(const Order& order) {
            String body;
            JsonWriter writer(body);
            writer.BeginObject();
            writer.Member("app", StringView(order.app));
            writer.Member("preset", StringView(order.presets.front().name));
            if (!order.listed) {
                writer.Member("subject", StringView(order.items.front().text));
            } else {
                writer.Key("subjects");
                writer.BeginArray();
                for (const ArtGenOrderItem& item : order.items) {
                    writer.BeginObject();
                    writer.Member("name", StringView(item.name));
                    writer.Member("text", StringView(item.text));
                    if (!item.preset.empty()) {
                        writer.Member("preset", StringView(item.preset));
                    }
                    writer.EndObject();
                }
                writer.EndArray();
            }
            if (order.seed) {
                writer.Member("seed", *order.seed);
            }
            if (std::any_of(order.presets.begin(), order.presets.end(), [](const Preset& preset) { return preset.carried; })) {
                writer.Key("presets");
                writer.BeginObject();
                for (const Preset& preset : order.presets) {
                    if (preset.carried) {
                        writer.Key(preset.name);
                        WritePreset(writer, preset, order.reference);
                    }
                }
                writer.EndObject();
            }
            if (!order.workflows.empty()) {
                writer.Key("workflows");
                writer.BeginObject();
                for (const Workflow& workflow : order.workflows) {
                    writer.Key(workflow.name);
                    writer.BeginObject();
                    writer.Key("graph");
                    writer.Raw(workflow.graph);
                    writer.Key("inputs");
                    writer.Raw(workflow.inputs);
                    writer.EndObject();
                }
                writer.EndObject();
            }
            if (!order.pictures.empty()) {
                writer.Key("files");
                writer.BeginObject();
                for (const ArtGenOrderPicture& picture : order.pictures) {
                    const String encoded = Base64Encode(picture.bytes);
                    writer.Member(picture.path, StringView(encoded));
                }
                writer.EndObject();
            }
            writer.EndObject();
            return body;
        }

        /// The marker line and the body. DEL and the C1 controls, which JSON leaves as they are, are escaped: the file the CI makes of an
        /// order may hold no control character
        String OrderText(const Order& order) {
            constexpr StringView kHex = "0123456789abcdef";
            const String body = WriteBody(order);
            String text(kArtGenOrderMarker);
            text.push_back('\n');
            text.reserve(text.size() + body.size() + 1);
            for (size_t i = 0; i < body.size(); ++i) {
                const bool c1 = IsC1Control(body, i);
                if (!c1 && body[i] != '\x7F') {
                    text.push_back(body[i]);
                    continue;
                }
                // The second byte of a C1 character in UTF-8 is its code point
                const auto code = static_cast<uint8_t>(body[c1 ? ++i : i]);
                text.append("\\u00");
                text.push_back(kHex[code >> 4]);
                text.push_back(kHex[code & 0xF]);
            }
            text.push_back('\n');
            return text;
        }

        std::expected<Order, String> ReadOrder(const Folders& folders, const ArtGenOrderRequest& request) {
            Order order;
            if (request.app.empty()) {
                order.app = FitAppName(folders.app.Filename().View());
            } else if (IsAppName(request.app)) {
                order.app = request.app;
            } else {
                return std::unexpected(Format("'{}' is no name of a project: 1 to {} of A-Z a-z 0-9 _ -, the first a letter or a digit", request.app, kMaxAppNameBytes));
            }
            if (request.seed && *request.seed < 0) {
                return std::unexpected(Format("the seed must be 0 or more, not {}", *request.seed));
            }
            order.seed = request.seed;
            if (const auto taken = TakeItems(request.items, order); !taken) {
                return std::unexpected(taken.error());
            }

            const String preset = request.draft.empty() ? request.preset : FitPresetName(request.preset);
            if (const auto added = AddPreset(folders, order.presets, preset, request.draft); !added) {
                return std::unexpected(added.error());
            }
            for (const ArtGenOrderItem& item : order.items) {
                if (item.preset.empty()) {
                    continue;
                }
                if (const auto added = AddPreset(folders, order.presets, item.preset, {}); !added) {
                    return std::unexpected(added.error());
                }
            }

            if (request.reference) {
                for (Preset& each : order.presets) {
                    // An engine preset too: the order's copy is what holds the reference
                    each.carried = true;
                }
                auto reference = NamedFromProject(folders, *request.reference);
                if (!reference) {
                    return std::unexpected(std::move(reference.error()));
                }
                order.reference = std::move(*reference);
            }
            for (const Preset& each : order.presets) {
                if (const auto fits = CheckReferenceKind(each, ReferenceOf(order, each)); !fits) {
                    return std::unexpected(fits.error());
                }
            }

            if (const auto taken = TakeWorkflows(folders, order); !taken) {
                return std::unexpected(taken.error());
            }
            if (const auto taken = TakePictures(folders, order, request.pictureCache); !taken) {
                return std::unexpected(taken.error());
            }
            return order;
        }

    }  // namespace

    String ArtGenOrderAppName(const Path& appRoot) {
        const auto real = CanonicalPath(appRoot.View());
        return FitAppName((real ? Path(*real) : appRoot).Filename().View());
    }

    String ArtGenOrderPresetName(StringView name) {
        return FitPresetName(name);
    }

    std::expected<String, String> WriteArtGenOrder(const ArtGenOrderRequest& request) {
        const auto appRoot = CanonicalPath(request.appRoot.View());
        if (!appRoot || !IsDirectory(*appRoot)) {
            return std::unexpected(Format("there is no project folder at '{}'", request.appRoot.View()));
        }
        auto order = ReadOrder({Path(*appRoot), request.engineRoot}, request);
        if (!order) {
            return std::unexpected(order.error());
        }
        const size_t limit = TextLimit(*order);
        while (true) {
            // A picture that was given up has no bytes: there is no text of the order until it is halved on
            String text;
            if (std::none_of(order->pictures.begin(), order->pictures.end(), [](const ArtGenOrderPicture& picture) { return picture.givenUp; })) {
                text = OrderText(*order);
                if (text.size() <= limit) {
                    return text;
                }
            }
            const auto halved = HalveLargestArtGenOrderPicture(order->pictures, PictureBudget(limit), request.pictureCache);
            if (!halved) {
                return std::unexpected(halved.error());
            }
            if (!*halved) {
                return std::unexpected(Format("the order is {} bytes, at most {}, and no picture above {} px is left to make smaller (pictures: {}): order fewer objects or shorten the texts",
                                              text.size(), limit, kMinArtGenOrderShrunkSide, DescribeArtGenOrderPictures(order->pictures)));
            }
        }
    }

}  // namespace BECore
