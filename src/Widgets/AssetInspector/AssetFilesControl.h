#pragma once

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class AssetInspectorWidget;
    class ControlService;

    namespace AssetFilesControlErrors {
        /// `asset_import`, `model_check`: the source is no file the program can read
        inline constexpr StringView kSourceNotFound = "source_not_found";
        /// `asset_import`, `model_check`: the file is of a kind no import takes, or is not what its name says
        inline constexpr StringView kUnsupportedAsset = "unsupported_asset";
        /// `asset_import`: the content has a file of that name already
        inline constexpr StringView kAssetExists = "asset_exists";
        /// `asset_import`: the library has a sprite of that name already
        inline constexpr StringView kSpriteExists = "sprite_exists";
        /// `asset_import`: nothing was imported for a reason of the disk or the library file; `model_check`: the file cannot be read
        inline constexpr StringView kImportFailed = "import_failed";
    }  // namespace AssetFilesControlErrors

    /// What the engine's own import makes of a model: the members of `--check-model`, `warnings` an array of the importer's sentences. The texts are those of the handler's own locals
    struct ModelReportAnswer {
        BE_CLASS(ModelReportAnswer)

        BE_REFLECT_FIELD uint64_t clips = 0;
        BE_REFLECT_FIELD uint64_t images = 0;
        BE_REFLECT_FIELD uint64_t joints = 0;  ///< of the largest skin
        BE_REFLECT_FIELD uint64_t materials = 0;
        BE_REFLECT_FIELD uint64_t meshes = 0;
        BE_REFLECT_FIELD uint64_t skins = 0;
        BE_REFLECT_FIELD uint64_t triangles = 0;
        BE_REFLECT_FIELD uint64_t vertices = 0;
        BE_REFLECT_FIELD ArenaVector<TextView> warnings;
    };

    /// `model_check`: a refused file is `ok: false` and the importer's sentence in `error`, not a failed call
    struct ModelCheckAnswer {
        BE_CLASS(ModelCheckAnswer)

        BE_REFLECT_FIELD Optional<TextView> error;
        BE_REFLECT_FIELD Optional<ModelReportAnswer> model;
        BE_REFLECT_FIELD bool ok = false;
    };

    /// `asset_import`. The texts are those of the handler's own locals
    struct AssetImportAnswer {
        BE_CLASS(AssetImportAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD Optional<uint32_t> height;
        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD Optional<ModelReportAnswer> model;  ///< a model only
        BE_REFLECT_FIELD TextView path;                      ///< virtual: what a field of the content takes
        BE_REFLECT_FIELD bool savedLibrary = false;
        BE_REFLECT_FIELD Optional<TextView> sprite;
        BE_REFLECT_FIELD Optional<uint32_t> width;
    };

    /**
     * @brief Registers `asset_list`, `asset_import` and `model_check` on @p service (`.claude/rules/control-editor-api.md`, "asset_list, asset_import, model_check")
     *
     * Called by `RegisterAssetInspectorControl`: the methods live as long as the widget does. @p widget must outlive the registration.
     */
    void RegisterAssetFilesControl(ControlService& service, AssetInspectorWidget& widget);

    /// Takes the three methods away from @p service
    void UnregisterAssetFilesControl(ControlService& service);

}  // namespace BECore
