#include "AssetControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Resource/AssetControlAnswers.h>
#include <BECore/Resource/ResourceManager.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        void HandleStats(ControlCall& call, const ResourceManager& manager) {
            AssetStatsAnswer answer;
            answer.cache.budgetBytes = manager.GetBudgetBytes();
            answer.cache.bytes = manager.GetCache().GetTotalMemoryUsage();
            answer.cache.count = manager.GetCache().GetCount();
            answer.pending = manager.GetPendingCount();

            manager.ForEachGroup([&answer](const AssetGroup& group) {
                AssetGroupAnswer item;
                item.bytes = group.GetMemoryUsage();
                item.failed = group.GetFailedCount();
                item.items = group.GetTotalCount();
                item.loaded = group.GetLoadedCount();
                item.name = group.GetName();
                item.progress = static_cast<double>(group.GetProgress());
                answer.groups.push_back(item);
            });
            eastl::sort(answer.groups.begin(), answer.groups.end(), [](const AssetGroupAnswer& a, const AssetGroupAnswer& b) { return a.name.ToStringView() < b.name.ToStringView(); });

            answer.recent.reserve(LoadStats::kRecentLoads);
            manager.GetLoadStats().ForEachRecent([&answer](const LoadRecord& record) {
                AssetLoadAnswer item;
                item.bytes = record.bytes;
                item.decodeMs = record.decodeMs;
                item.failed = record.failed;
                item.mainMs = record.mainMs;
                item.path = record.path;
                answer.recent.push_back(item);
            });

            const LoadTotals totals = manager.GetLoadStats().GetTotals();
            answer.totals.bytes = totals.bytes;
            answer.totals.decodeMs = totals.decodeMs;
            answer.totals.failed = totals.failed;
            answer.totals.loads = totals.loads;
            answer.totals.mainMs = totals.mainMs;
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterAssetControl(ControlService& service, const ResourceManager& manager) {
        service.RegisterHandler("asset_stats", [&manager](ControlCall& call) { HandleStats(call, manager); });
        service.DescribeMethod("asset_stats", {"The resource cache against its budget, the asset groups and the last loads with their times", {}, /*quiet=*/true});
    }

}  // namespace BECore
