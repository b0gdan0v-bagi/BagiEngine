#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What is said of a variant, here or on the server; None takes a choice or a rejection back
    using ArtInboxChoice = ArtGenGpuChoice;

    /// The word of one variant of an order
    struct ArtInboxWord {
        int64_t seed = 0;
        ArtInboxChoice choice = ArtInboxChoice::None;
    };

    /// What the person did with one order
    struct ArtInboxMark {
        bool seen = false;
        /// The chosen seeds, possibly none; absent: nothing was said, so a row of a set follows the manifest's pick
        Optional<Vector<int64_t>> chosen;
        Vector<int64_t> rejected;
        /// Per seed the word the server was last known to hold; a seed with no row holds None
        Vector<ArtInboxWord> server;
        String accepted;  // the name a variant was last accepted as; empty: none

        [[nodiscard]] bool IsRejected(int64_t seed) const;
        [[nodiscard]] ArtInboxChoice ServerWordOf(int64_t seed) const;
        void SetServerWord(int64_t seed, ArtInboxChoice word);
    };

    /**
     * @brief `<app root>/artgen/out/inbox.json`: the marks by order id and the ids of server orders already fetched.
     * Unknown keys are ignored; a file that does not read as an object is moved to `.bad`, so the next save does not destroy it.
     */
    class ArtInboxState {
    public:
        [[nodiscard]] static ArtInboxState Load(const Path& appRoot);
        [[nodiscard]] std::expected<void, String> Save(const Path& appRoot) const;

        [[nodiscard]] const ArtInboxMark* Find(StringView id) const;
        [[nodiscard]] ArtInboxMark& At(StringView id);

        [[nodiscard]] bool IsFetched(StringView serverId) const;
        void NoteFetched(StringView serverId);

    private:
        HashMap<String, ArtInboxMark> _marks;
        Vector<String> _fetched;
    };

}  // namespace BECore
