#include "ArtInboxSync.h"

#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuFiles.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>

namespace BECore {

    namespace {

        bool IsFileOf(const ArtGenGpuFile& file, const ArtInboxVariant& variant) {
            if (AsciiText::EqualsIgnoreCase(StringView(file.name), StringView(variant.serverFile))) {
                return true;
            }
            // The pictures of a model only show it, so the inbox lists none, while a web page may mark one
            return StringView(variant.kind) == kKindModel && ArtGenGpuKindOfFile(StringView(file.name)) == kKindImage &&
                   AsciiText::EqualsIgnoreCase(PathStem(StringView(file.name)), PathStem(StringView(variant.serverFile)));
        }

    }  // namespace

    ArtInboxSyncPlan PlanArtInboxSync(const ArtInbox& inbox, const ArtInboxOrder& order, StringView serverId, const Vector<ArtGenGpuFile>& files) {
        ArtInboxSyncPlan plan;
        for (const ArtInboxVariant& variant : order.variants) {
            if (StringView(variant.serverId) != serverId) {
                continue;
            }
            const ArtInboxChoice local = inbox.WordOf(order, variant.seed);
            const ArtInboxChoice base = inbox.ServerWordOf(StringView(order.id), variant.seed);
            ArtInboxChoice target = local;
            if (local == base) {
                const auto changed = std::find_if(files.begin(), files.end(), [&](const ArtGenGpuFile& file) { return IsFileOf(file, variant) && file.choice != base; });
                if (changed != files.end()) {
                    target = changed->choice;
                }
            }
            if (target != local) {
                plan.apply.push_back(ArtInboxWord{variant.seed, target});
            }
            bool sends = false;
            for (const ArtGenGpuFile& file : files) {
                if (IsFileOf(file, variant) && file.choice != target) {
                    plan.post.push_back(ArtGenGpuFileChoice{file.n, target});
                    sends = true;
                }
            }
            if (sends) {
                plan.sent.push_back(ArtInboxWord{variant.seed, target});
            } else if (target != base) {
                plan.agreed.push_back(ArtInboxWord{variant.seed, target});
            }
        }
        return plan;
    }

    bool IsArtInboxSyncPending(const ArtInbox& inbox, const ArtInboxOrder& order, StringView serverId) {
        return std::any_of(order.variants.begin(), order.variants.end(), [&](const ArtInboxVariant& variant) {
            return StringView(variant.serverId) == serverId && inbox.WordOf(order, variant.seed) != inbox.ServerWordOf(StringView(order.id), variant.seed);
        });
    }

}  // namespace BECore
