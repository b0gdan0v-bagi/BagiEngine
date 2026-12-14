#pragma once

namespace BECore {

    class ControlService;
    class ResourceManager;

    /**
     * @brief Registers the asset method of the control API on @p manager, so a client sees what was loaded and what it costs.
     *
     * - `asset_stats` answers `{"cache": {"budgetBytes" (0: no budget), "bytes", "count"}, "groups": [{"bytes", "failed", "items", "loaded",
     *   "name", "progress" (0 to 1)}], "pending", "recent": [{"bytes", "decodeMs", "failed", "mainMs", "path"}], "totals": {"bytes", "decodeMs",
     *   "failed", "loads", "mainMs"}}`. `groups` are those that hold something, by name; `recent` is the last LoadStats::kRecentLoads loads,
     *   the oldest first; the times and `failed` are those of LoadRecord.
     *
     * @p manager must outlive the registration (CoreManager registers its own). Registering twice replaces the handler.
     */
    void RegisterAssetControl(ControlService& service, const ResourceManager& manager);

}  // namespace BECore
