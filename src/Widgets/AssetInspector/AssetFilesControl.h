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
        /// `asset_import`, `model_check`: the file is of a kind no import takes, or is not what its name says; `model_make_lods`: no .glb, or a model that gets no levels
        inline constexpr StringView kUnsupportedAsset = "unsupported_asset";
        /// `asset_import`, `asset_make`: the content has a file of that name already
        inline constexpr StringView kAssetExists = "asset_exists";
        /// `asset_import`, `asset_make`: the library has a sprite of that name already
        inline constexpr StringView kSpriteExists = "sprite_exists";
        /// `asset_import`, `asset_make`, `model_make_lods`: nothing was written for a reason of the disk or the library file; `model_check`: the file cannot be read
        inline constexpr StringView kImportFailed = "import_failed";
        /// `asset_import` with `replace`: the person did not make this file over to the agent, so their word is needed (`personAgreed`)
        inline constexpr StringView kNeedsConsent = "needs_consent";
        /// `asset_delete`, `model_make_lods`, `asset_import` with `replace`: a file the game does not change (another layer's, a config, a scene file, a link, a content overlay)
        inline constexpr StringView kAssetProtected = "asset_protected";
        /// `asset_delete`: an editor document holds edits that a saved file does not show
        inline constexpr StringView kUnsavedChanges = "unsaved_changes";
        /// `asset_delete`: saved content or a script names the file
        inline constexpr StringView kAssetInUse = "asset_in_use";
        /// `asset_delete`: something that may name the file could not be read
        inline constexpr StringView kCheckIncomplete = "check_incomplete";
        /// `asset_delete`: the disk did not remove the file
        inline constexpr StringView kDeleteFailed = "delete_failed";
    }  // namespace AssetFilesControlErrors

    /// One level of detail of a model, level 0 the model itself
    struct ModelLevelAnswer {
        BE_CLASS(ModelLevelAnswer)

        BE_REFLECT_FIELD float screenSize = 0.0f;
        BE_REFLECT_FIELD uint64_t triangles = 0;
    };

    /// What the engine's own import makes of a model: the members of `--check-model`, `warnings` an array of the importer's sentences. The texts are those of the handler's own locals
    struct ModelReportAnswer {
        BE_CLASS(ModelReportAnswer)

        BE_REFLECT_FIELD uint64_t clips = 0;
        BE_REFLECT_FIELD uint64_t collisionParts = 0;
        BE_REFLECT_FIELD uint64_t images = 0;
        BE_REFLECT_FIELD uint64_t joints = 0;  ///< of the largest skin
        BE_REFLECT_FIELD ArenaVector<ModelLevelAnswer> levels;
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

    /// `asset_import`, `asset_make`. The texts are those of the handler's own locals
    struct AssetImportAnswer {
        BE_CLASS(AssetImportAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD Optional<uint32_t> height;
        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD Optional<ModelReportAnswer> model;  ///< a model only
        BE_REFLECT_FIELD TextView path;                      ///< virtual: what a field of the content takes
        BE_REFLECT_FIELD bool replaced = false;
        BE_REFLECT_FIELD Optional<uint64_t> restorePoint;  ///< of the project's history: holds the replaced version
        BE_REFLECT_FIELD bool savedLibrary = false;
        BE_REFLECT_FIELD Optional<TextView> sprite;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> warnings;
        BE_REFLECT_FIELD Optional<uint32_t> width;
        BE_REFLECT_FIELD ArenaVector<TextView> written;  ///< every file the call wrote
    };

    /// Why one file of a batch was not imported
    struct AssetImportFailure {
        BE_CLASS(AssetImportFailure)

        BE_REFLECT_FIELD TextView code;
        BE_REFLECT_FIELD TextView message;
    };

    /// One file of a batch: the members of `AssetImportAnswer` when `ok`, else `error`
    struct AssetImportResult {
        BE_CLASS(AssetImportResult)

        BE_REFLECT_FIELD Optional<uint64_t> bytes;
        BE_REFLECT_FIELD Optional<AssetImportFailure> error;
        BE_REFLECT_FIELD Optional<uint32_t> height;
        BE_REFLECT_FIELD Optional<AssetKind> kind;
        BE_REFLECT_FIELD Optional<ModelReportAnswer> model;
        BE_REFLECT_FIELD bool ok = false;
        BE_REFLECT_FIELD Optional<TextView> path;
        BE_REFLECT_FIELD Optional<bool> replaced;
        BE_REFLECT_FIELD TextView source;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> warnings;
        BE_REFLECT_FIELD Optional<uint32_t> width;
    };

    /// `asset_import` of `sources` or of a folder. The texts are those of the handler's own locals
    struct AssetImportBatchAnswer {
        BE_CLASS(AssetImportBatchAnswer)

        BE_REFLECT_FIELD uint64_t failed = 0;
        BE_REFLECT_FIELD uint64_t imported = 0;
        BE_REFLECT_FIELD Optional<uint64_t> restorePoint;  ///< one for the whole call: holds every replaced version
        BE_REFLECT_FIELD ArenaVector<AssetImportResult> results;
        BE_REFLECT_FIELD Optional<ArenaVector<TextView>> skipped;  ///< of a folder: the first names by order
        BE_REFLECT_FIELD Optional<uint64_t> skippedCount;          ///< all of them, given with `skipped`
        BE_REFLECT_FIELD ArenaVector<TextView> written;            ///< every file the call wrote
    };

    /// `asset_delete`. The text is that of the handler's own local
    struct AssetDeleteAnswer {
        BE_CLASS(AssetDeleteAnswer)

        BE_REFLECT_FIELD bool lowerLayerShows = false;
        BE_REFLECT_FIELD TextView path;
    };

    /// `model_make_lods`. The texts are those of the handler's own locals
    struct ModelLodsAnswer {
        BE_CLASS(ModelLodsAnswer)

        BE_REFLECT_FIELD ArenaVector<ModelLevelAnswer> levels;
        BE_REFLECT_FIELD TextView path;
        BE_REFLECT_FIELD ArenaVector<TextView> warnings;
    };

    /**
     * @brief Registers `asset_list`, `asset_import`, `asset_make`, `asset_delete`, `model_check` and `model_make_lods` on @p service (`.claude/rules/control-editor-api.md`, "asset_list, asset_import,
     * asset_make, asset_delete, model_check, model_make_lods")
     *
     * Called by `RegisterAssetInspectorControl`: the methods live as long as the widget does. @p widget must outlive the registration.
     */
    void RegisterAssetFilesControl(ControlService& service, AssetInspectorWidget& widget);

    /// Takes the methods away from @p service
    void UnregisterAssetFilesControl(ControlService& service);

}  // namespace BECore
