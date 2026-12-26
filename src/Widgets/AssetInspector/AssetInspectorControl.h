#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class AssetInspectorWidget;
    class ControlService;

    namespace AssetInspectorControlErrors {
        /// `asset_open`, `asset_delete`: the path is no asset the content lists
        inline constexpr StringView kAssetNotFound = "asset_not_found";
    }  // namespace AssetInspectorControlErrors

    /**
     * @brief Registers `asset_open`, `asset_inspectors`, `asset_list`, `asset_import`, `asset_delete` and `model_check` (`AssetFilesControl.h`), `terrain_edit` and `terrain_paint`
     * (`TerrainFilesControl.h`) on @p service (`.claude/rules/control-editor-api.md`)
     *
     * @p widget must outlive the registration, which `UnregisterAssetInspectorControl` ends.
     */
    void RegisterAssetInspectorControl(ControlService& service, AssetInspectorWidget& widget);

    /// Takes the methods away from @p service
    void UnregisterAssetInspectorControl(ControlService& service);

}  // namespace BECore
