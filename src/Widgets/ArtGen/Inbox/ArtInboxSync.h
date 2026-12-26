#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <Widgets/ArtGen/Inbox/ArtInbox.h>

/**
 * How the words of the variants of an inbox order meet those the GPU server holds of their files (Inbox/CLAUDE.md, "What the person did").
 * Pure: nothing is changed or sent here.
 */
namespace BECore {

    /// What one look at a server order makes of the words of one inbox order
    struct ArtInboxSyncPlan {
        Vector<ArtInboxWord> apply;        // to say here
        Vector<ArtInboxWord> agreed;       // what the server holds already, to note as it stands
        Vector<ArtInboxWord> sent;         // what the server holds once it takes `post`, to note only then
        Vector<ArtGenGpuFileChoice> post;  // the files to send; empty: no request
    };

    /**
     * @brief The merge of the variants of @p order that are files of the server order @p serverId, @p files being all of that order's. A word
     * said here since the server was last known wins, else one the server changed is taken. A model counts the pictures of its stem as its files
     */
    [[nodiscard]] ArtInboxSyncPlan PlanArtInboxSync(const ArtInbox& inbox, const ArtInboxOrder& order, StringView serverId, const Vector<ArtGenGpuFile>& files);

    /// Whether a word of those variants was said here that the server is not known to hold
    [[nodiscard]] bool IsArtInboxSyncPending(const ArtInbox& inbox, const ArtInboxOrder& order, StringView serverId);

}  // namespace BECore
