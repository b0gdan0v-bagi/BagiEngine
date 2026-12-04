#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class AssetInspectorWidget;
    class ControlService;

    namespace AssetInspectorControlErrors {
        /// `asset_open`: the path is no asset the content lists
        inline constexpr StringView kAssetNotFound = "asset_not_found";
    }  // namespace AssetInspectorControlErrors

    /**
     * @brief Registers `asset_open` and `asset_inspectors` on @p service (`.claude/rules/control-editor-api.md`)
     *
     * @p widget must outlive the registration, which `UnregisterAssetInspectorControl` ends.
     */
    void RegisterAssetInspectorControl(ControlService& service, AssetInspectorWidget& widget);

    /// Takes both methods away from @p service
    void UnregisterAssetInspectorControl(ControlService& service);

}  // namespace BECore
