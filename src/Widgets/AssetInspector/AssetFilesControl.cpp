#include "AssetFilesControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <Generated/AssetFilesControl.gen.hpp>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetBrowser/AssetListing.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>

namespace BECore {

    namespace {

        constexpr StringView kListMethod = "asset_list";
        constexpr StringView kImportMethod = "asset_import";

        constexpr StringView kKindKey = "kind";
        constexpr StringView kFolderKey = "folder";
        constexpr StringView kNameKey = "name";
        constexpr StringView kLimitKey = "limit";
        constexpr StringView kSourceKey = "source";
        constexpr StringView kSpriteKey = "sprite";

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
            widget.AssetsAdded();

            AssetImportAnswer answer;
            answer.bytes = imported->bytes;
            answer.height = imported->height;
            answer.kind = imported->kind;
            answer.path = TextView(StringView(imported->path));
            answer.savedLibrary = imported->savedLibrary;
            if (imported->sprite) {
                answer.sprite = TextView(StringView(*imported->sprite));
            }
            answer.width = imported->width;
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterAssetFilesControl(ControlService& service, AssetInspectorWidget& widget) {
        service.RegisterHandler(kListMethod, [&widget](ControlCall& call) { HandleList(call, widget); });
        service.RegisterHandler(kImportMethod, [&widget](ControlCall& call) { HandleImport(call, widget); });
        service.DescribeMethod(kListMethod, {"The content files by kind, sorted by path, with the sprites of a picture's library entries; reads nothing but the file system",
                                             {{"kind", "string", false, "An AssetKind name, case ignored: Texture, Font, Sound, Model, Material, UiDocument, Node, Scene, Config or Other"},
                                              {"folder", "string", false, "A virtual folder such as assets/ui: every file below it"},
                                              {"name", "string", false, "A substring of the file name, case ignored"},
                                              {"limit", "integer", false, "1 to 500, default 200; total and truncated say how many matched"}},
                                             /*quiet=*/true});
        service.DescribeMethod(kImportMethod, {"Copies a picture, sound, font or model from this machine into the game's assets, with a sprite entry for a picture if asked; never replaces a file",
                                               {{"source", "string", true, "The absolute path of an existing file on this machine"},
                                                {"folder", "string", false, "Virtual: assets or assets/<part>/...; default assets/textures, fonts, sounds or models by the kind"},
                                                {"name", "string", false, "The new file's name without the extension; default the source's"},
                                                {"sprite", "string", false, "A picture only: the name of a TextureLibrary entry that shows the whole file"}}});
    }

    void UnregisterAssetFilesControl(ControlService& service) {
        service.UnregisterHandler(kListMethod);
        service.UnregisterHandler(kImportMethod);
    }

}  // namespace BECore
