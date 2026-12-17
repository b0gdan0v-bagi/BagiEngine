#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Resource/AssetKind.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class AssetInspectorWidget;
    class ControlService;

    namespace AssetFilesControlErrors {
        /// `asset_import`: the source is no file the program can read
        inline constexpr StringView kSourceNotFound = "source_not_found";
        /// `asset_import`: the file is of a kind no import takes, or is not what its name says
        inline constexpr StringView kUnsupportedAsset = "unsupported_asset";
        /// `asset_import`: the content has a file of that name already
        inline constexpr StringView kAssetExists = "asset_exists";
        /// `asset_import`: the library has a sprite of that name already
        inline constexpr StringView kSpriteExists = "sprite_exists";
        /// `asset_import`: nothing was imported for a reason of the disk or the library file
        inline constexpr StringView kImportFailed = "import_failed";
    }  // namespace AssetFilesControlErrors

    /// `asset_import`. The texts are those of the handler's own locals
    struct AssetImportAnswer {
        BE_CLASS(AssetImportAnswer)

        BE_REFLECT_FIELD uint64_t bytes = 0;
        BE_REFLECT_FIELD Optional<uint32_t> height;
        BE_REFLECT_FIELD AssetKind kind = AssetKind::None;
        BE_REFLECT_FIELD TextView path;  ///< virtual: what a field of the content takes
        BE_REFLECT_FIELD bool savedLibrary = false;
        BE_REFLECT_FIELD Optional<TextView> sprite;
        BE_REFLECT_FIELD Optional<uint32_t> width;
    };

    /**
     * @brief Registers `asset_list` and `asset_import` on @p service (`.claude/rules/control-editor-api.md`, "asset_list, asset_import")
     *
     * Called by `RegisterAssetInspectorControl`: the methods live as long as the widget does. @p widget must outlive the registration.
     */
    void RegisterAssetFilesControl(ControlService& service, AssetInspectorWidget& widget);

    /// Takes both methods away from @p service
    void UnregisterAssetFilesControl(ControlService& service);

}  // namespace BECore
