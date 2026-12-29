#pragma once

namespace BECore {

    class ControlService;
    class ResourceManager;

    /**
     * @brief Registers the asset method of the control API on @p manager, so a client sees what was loaded and what it costs.
     *
     * In `asset_stats`, `groups` are those that hold something, by name, their `progress` 0 to 1; `recent` is the last LoadStats::kRecentLoads
     * loads, the oldest first; the times and `failed` are those of LoadRecord.
     *
     * @p manager must outlive the registration (CoreManager registers its own). Registering twice replaces the handler.
     */
    void RegisterAssetControl(ControlService& service, const ResourceManager& manager);

}  // namespace BECore
