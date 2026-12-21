#include "AssetFilesControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <EASTL/algorithm.h>
#include <Generated/AssetFilesControl.gen.hpp>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetBrowser/AssetListing.h>
#include <Widgets/AssetBrowser/AssetReferences.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>

namespace BECore {

    namespace {

        constexpr StringView kListMethod = "asset_list";
        constexpr StringView kImportMethod = "asset_import";
        constexpr StringView kDeleteMethod = "asset_delete";
        constexpr StringView kModelCheckMethod = "model_check";

        constexpr StringView kKindKey = "kind";
        constexpr StringView kFolderKey = "folder";
        constexpr StringView kNameKey = "name";
        constexpr StringView kLimitKey = "limit";
        constexpr StringView kSourceKey = "source";
        constexpr StringView kSpriteKey = "sprite";
        constexpr StringView kPathKey = "path";

        /// The users a refusal lists; the rest are counted
        constexpr size_t kMaxListedUsers = 8;

        constexpr StringView kAssetsRoot = "assets/";
        constexpr StringView kModelExtension = ".glb";

        constexpr StringView kInvalidParams = ControlErrors::kInvalidParams;

        /// The `invalid_params` of a member the method does not take: the whole list of those it does, so a client that guessed a name sees the real ones
        [[nodiscard]] Optional<ControlError> CheckKeys(JsonView params, StringView method, Span<const StringView> keys) {
            String key;
            for (const JsonMember member : params.Members()) {
                member.key.ReadText(key);
                bool known = false;
                for (const StringView allowed : keys) {
                    known = known || key == allowed;
                }
                if (!known) {
                    String allowed;
                    for (const StringView name : keys) {
                        allowed.append(allowed.empty() ? "" : ", ");
                        allowed.append(name.data(), name.size());
                    }
                    return MakeControlError(kInvalidParams, Format("'{}' is not a parameter of {}: it takes {}", ShownClientText(key), method, allowed));
                }
            }
            return std::nullopt;
        }

        /// A string member that may be left out (or null); a member of another type is the `invalid_params` that names it
        [[nodiscard]] std::expected<String, ControlError> OptionalString(JsonView params, StringView key) {
            const Optional<JsonView> found = FindParam(params, key);
            if (!found || found->IsNull()) {
                return String();
            }
            return RequireParamString(params, key);
        }

        struct StringParam {
            StringView key;
            String* target = nullptr;
        };

        /// Reads each of @p params into its target; the first member of another type is the error
        [[nodiscard]] Optional<ControlError> ReadOptionalStrings(JsonView params, Span<const StringParam> reads) {
            for (const StringParam& read : reads) {
                std::expected<String, ControlError> text = OptionalString(params, read.key);
                if (!text) {
                    return text.error();
                }
                *read.target = std::move(*text);
            }
            return std::nullopt;
        }

        [[nodiscard]] StringView ErrorCodeOf(AssetImportCode code) {
            switch (code) {
                case AssetImportCode::InvalidParams:
                    return kInvalidParams;
                case AssetImportCode::SourceNotFound:
                    return AssetFilesControlErrors::kSourceNotFound;
                case AssetImportCode::UnsupportedAsset:
                    return AssetFilesControlErrors::kUnsupportedAsset;
                case AssetImportCode::AssetExists:
                    return AssetFilesControlErrors::kAssetExists;
                case AssetImportCode::SpriteExists:
                    return AssetFilesControlErrors::kSpriteExists;
                case AssetImportCode::ImportFailed:
                    break;
            }
            return AssetFilesControlErrors::kImportFailed;
        }

        /// The answer for a model the engine read; the texts point into @p report, which must outlive the reply
        [[nodiscard]] ModelReportAnswer MakeModelAnswer(const ModelReport& report) {
            ModelReportAnswer answer;
            answer.clips = report.counts.clips;
            answer.images = report.counts.images;
            answer.joints = report.counts.joints;
            answer.materials = report.counts.materials;
            answer.meshes = report.counts.meshes;
            answer.skins = report.counts.skins;
            answer.triangles = report.counts.triangles;
            answer.vertices = report.counts.vertices;
            answer.warnings.reserve(report.warnings.size());
            for (const String& warning : report.warnings) {
                answer.warnings.push_back(TextView(StringView(warning)));
            }
            return answer;
        }

        void HandleList(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kKindKey, kFolderKey, kNameKey, kLimitKey};
            if (const Optional<ControlError> refused = CheckKeys(call.Params(), kListMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            AssetListQuery query;
            const StringParam reads[] = {{kKindKey, &query.kind}, {kFolderKey, &query.folder}, {kNameKey, &query.name}};
            if (const Optional<ControlError> refused = ReadOptionalStrings(call.Params(), reads)) {
                call.Fail(*refused);
                return;
            }
            if (const Optional<JsonView> limit = FindParam(call.Params(), kLimitKey); limit && !limit->IsNull()) {
                query.limit = GetParamInt(call.Params(), kLimitKey);
                if (!query.limit) {
                    call.Fail(kInvalidParams, "'limit' must be an integer");
                    return;
                }
            }
            const TextureLibrary& library = widget.GetTextureLibrary();
            const std::expected<AssetListAnswer, String> answer = ListAssets(widget.GetHost().Files(), &library, query);
            if (!answer) {
                call.Fail(kInvalidParams, answer.error());
                return;
            }
            call.ReplyObject(*answer);
        }

        void HandleImport(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kSourceKey, kFolderKey, kNameKey, kSpriteKey};
            if (const Optional<ControlError> refused = CheckKeys(call.Params(), kImportMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            AssetImportRequest request;
            std::expected<String, ControlError> source = RequireParamString(call.Params(), kSourceKey);
            if (!source) {
                call.Fail(source.error());
                return;
            }
            request.source = std::move(*source);
            const StringParam reads[] = {{kFolderKey, &request.folder}, {kNameKey, &request.name}, {kSpriteKey, &request.sprite}};
            if (const Optional<ControlError> refused = ReadOptionalStrings(call.Params(), reads)) {
                call.Fail(*refused);
                return;
            }

            const auto save = [&widget]() { return widget.SaveTextureLibrary(); };
            const auto evict = [&widget](StringView path) { widget.GetHost().Evict(path); };
            const AssetImportServices services{&widget.GetTextureLibrary(), save, evict};
            const std::expected<AssetImported, AssetImportError> imported = ImportAsset(widget.GetHost().Files(), request, services);
            if (!imported) {
                call.Fail(ErrorCodeOf(imported.error().code), imported.error().message);
                return;
            }
            widget.AssetFilesChanged();

            AssetImportAnswer answer;
            answer.bytes = imported->bytes;
            answer.height = imported->height;
            answer.kind = imported->kind;
            if (imported->model) {
                answer.model = MakeModelAnswer(*imported->model);
            }
            answer.path = TextView(StringView(imported->path));
            answer.savedLibrary = imported->savedLibrary;
            if (imported->sprite) {
                answer.sprite = TextView(StringView(*imported->sprite));
            }
            answer.width = imported->width;
            call.ReplyObject(answer);
        }

        /// Whether @p path is a file under `assets/` in the very letters its listing has: a delete takes no other spelling of it
        [[nodiscard]] bool IsListedAsset(const FileSystem& files, StringView path) {
            const StringView extension = PathExtension(path);
            if (extension.empty()) {
                return false;
            }
            const Vector<PoolString> listed = files.EnumerateFiles(MountPoints::assets, Span<const StringView>(&extension, 1));
            return eastl::any_of(listed.begin(), listed.end(), [path](PoolString file) { return file.ToStringView() == path; });
        }

        /// The first of @p names with the count of the rest
        [[nodiscard]] String ListSome(const Vector<String>& names) {
            String list;
            const size_t shown = eastl::min(names.size(), kMaxListedUsers);
            for (size_t i = 0; i < shown; ++i) {
                list.append(i == 0 ? "" : ", ");
                list.append(names[i]);
            }
            if (names.size() > shown) {
                list.append(Format(" and {} more", names.size() - shown));
            }
            return list;
        }

        /// Why the content does not let go of the asset @p path: saved files and scripts that name it, or that could not be read
        [[nodiscard]] Optional<ControlError> CheckUnused(const FileSystem& files, StringView path) {
            const AssetReferences content = FindAssetReferences(files, path);
            const AssetReferences scripts = FindScriptReferences(files, path);
            Vector<String> users;
            Vector<String> unchecked = content.unchecked;
            for (const AssetReferences* references : {&content, &scripts}) {
                for (const AssetUse& use : references->uses) {
                    users.push_back(Format("{} line {}", use.file, use.line));
                }
            }
            unchecked.insert(unchecked.end(), scripts.unchecked.begin(), scripts.unchecked.end());
            if (!users.empty()) {
                return MakeControlError(AssetFilesControlErrors::kAssetInUse, Format("'{}' is used by {}: take the use out and save, or leave the file", path, ListSome(users)));
            }
            if (!unchecked.empty()) {
                return MakeControlError(AssetFilesControlErrors::kCheckIncomplete, Format("'{}' may be in use: {} could not be read", path, ListSome(unchecked)));
            }
            return std::nullopt;
        }

        void HandleDelete(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kPathKey};
            if (const Optional<ControlError> refused = CheckKeys(call.Params(), kDeleteMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            const std::expected<String, ControlError> path = RequireParamString(call.Params(), kPathKey);
            if (!path) {
                call.Fail(path.error());
                return;
            }
            if (!StringView(*path).starts_with(kAssetsRoot)) {
                call.Fail(kInvalidParams, Format("'{}' is not under assets/: asset_delete removes files of the app's assets only", ShownClientText(*path)));
                return;
            }
            const FileSystem& files = widget.GetHost().Files();
            if (!IsListedAsset(files, *path)) {
                call.Fail(AssetInspectorControlErrors::kAssetNotFound, Format("There is no file '{}': write the path as asset_list or script_list gives it", ShownClientText(*path)));
                return;
            }
            if (const auto target = CheckAssetChange(files, *path); !target) {
                call.Fail(AssetFilesControlErrors::kAssetProtected, target.error());
                return;
            }
            // The reference check reads the saved files, and a later Save would write the path back
            for (const EditorDocumentState& document : CoreManager::GetEditorDocuments().Collect()) {
                if (document.dirty) {
                    call.Fail(AssetFilesControlErrors::kUnsavedChanges, Format("Save or revert the unsaved changes first ({})", document.id));
                    return;
                }
            }
            if (const Optional<ControlError> refused = CheckUnused(files, *path)) {
                call.Fail(*refused);
                return;
            }

            const std::expected<AssetFileChange, String> done = DeleteAsset(files, *path);
            if (!done) {
                call.Fail(AssetFilesControlErrors::kDeleteFailed, done.error());
                return;
            }
            widget.GetHost().Evict(*path);
            AssetMovedEvent::Emit(PoolString::Intern(*path), PoolString());
            widget.AssetFilesChanged();

            AssetDeleteAnswer answer;
            answer.lowerLayerShows = done->lowerLayerShows;
            answer.path = TextView(StringView(*path));
            call.ReplyObject(answer);
        }

        void HandleModelCheck(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kSourceKey};
            if (const Optional<ControlError> refused = CheckKeys(call.Params(), kModelCheckMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            const std::expected<String, ControlError> source = RequireParamString(call.Params(), kSourceKey);
            if (!source) {
                call.Fail(source.error());
                return;
            }
            const bool absolute = PathIsAbsolute(*source);
            if (!absolute && !(StringView(*source).starts_with(kAssetsRoot) && IsConfinedVirtualPath(*source))) {
                call.Fail(kInvalidParams, Format("The source '{}' is neither an absolute path of a file on this machine nor a virtual path under assets/", ShownClientText(*source)));
                return;
            }
            if (AsciiText::ToLowerString(PathExtension(*source)) != kModelExtension) {
                call.Fail(AssetFilesControlErrors::kUnsupportedAsset, Format("'{}' is not a .glb: model_check reads a binary glTF", ShownClientText(PathFilename(*source))));
                return;
            }
            const Path file = absolute ? Path(*source) : widget.GetHost().Files().ResolvePath(*source);
            if (file.Empty()) {
                call.Fail(AssetFilesControlErrors::kSourceNotFound, Format("'{}' is not a file of the app", ShownClientText(*source)));
                return;
            }
            const std::expected<Vector<uint8_t>, AssetImportError> bytes = ReadImportSource(file.View());
            if (!bytes) {
                call.Fail(ErrorCodeOf(bytes.error().code), bytes.error().message);
                return;
            }

            const std::expected<ModelReport, String> report = InspectModel({bytes->data(), bytes->size()});
            ModelCheckAnswer answer;
            answer.ok = report.has_value();
            if (report) {
                answer.model = MakeModelAnswer(*report);
            } else {
                answer.error = TextView(StringView(report.error()));
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterAssetFilesControl(ControlService& service, AssetInspectorWidget& widget) {
        service.RegisterHandler(kListMethod, [&widget](ControlCall& call) { HandleList(call, widget); });
        service.RegisterHandler(kImportMethod, [&widget](ControlCall& call) { HandleImport(call, widget); });
        service.RegisterHandler(kDeleteMethod, [&widget](ControlCall& call) { HandleDelete(call, widget); });
        service.RegisterHandler(kModelCheckMethod, [&widget](ControlCall& call) { HandleModelCheck(call, widget); });
        service.DescribeMethod(kListMethod, {"The content files by kind, sorted by path, with the sprites of a picture's library entries; reads nothing but the file system",
                                             {{"kind", "string", false, "An AssetKind name, case ignored: Texture, Font, Sound, Model, Material, UiDocument, Node, Scene, Config or Other"},
                                              {"folder", "string", false, "A virtual folder such as assets/ui: every file below it"},
                                              {"name", "string", false, "A substring of the file name, case ignored"},
                                              {"limit", "integer", false, "1 to 500, default 200; total and truncated say how many matched"}},
                                             /*quiet=*/true});
        service.DescribeMethod(kImportMethod, {"Copies a picture, sound, font or model from this machine into the app's assets, with a sprite entry for a picture if asked; never replaces a file; a "
                                               "model the engine's import refuses is unsupported_asset",
                                               {{"source", "string", true, "The absolute path of an existing file on this machine"},
                                                {"folder", "string", false, "Virtual: assets or assets/<part>/...; default assets/textures, fonts, sounds or models by the kind"},
                                                {"name", "string", false, "The new file's name without the extension; default the source's"},
                                                {"sprite", "string", false, "A picture only: the name of a TextureLibrary entry that shows the whole file"}}});
        service.DescribeMethod(kDeleteMethod, {"Deletes a file of the app's assets for good, with no undo; refused while saved content or a script names it, while a document is unsaved, "
                                               "or for a file that is not the app's own",
                                               {{"path", "string", true, "The virtual path under assets/, as asset_list or script_list gives it"}}});
        service.DescribeMethod(kModelCheckMethod, {"What the engine's own import makes of a .glb: its counts and warnings, or the sentence that refuses it; imports and writes nothing",
                                                   {{"source", "string", true, "The absolute path of a .glb on this machine, or a virtual path of the app such as assets/models/rock.glb"}},
                                                   /*quiet=*/true});
    }

    void UnregisterAssetFilesControl(ControlService& service) {
        service.UnregisterHandler(kListMethod);
        service.UnregisterHandler(kImportMethod);
        service.UnregisterHandler(kDeleteMethod);
        service.UnregisterHandler(kModelCheckMethod);
    }

}  // namespace BECore
