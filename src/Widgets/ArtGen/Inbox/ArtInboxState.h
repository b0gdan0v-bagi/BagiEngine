#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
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
        /// The variants there were when the order was seen; none in a mark of an editor that kept no seeds
        Vector<int64_t> seenSeeds;
        /// The chosen seeds, possibly none; absent: nothing was said, so a row of a set follows the manifest's pick
        Optional<Vector<int64_t>> chosen;
        Vector<int64_t> rejected;
        /// Per seed the word the server was last known to hold; a seed with no row holds None
        Vector<ArtInboxWord> server;
        String accepted;  // the name a variant was last accepted as; empty: none

        [[nodiscard]] bool HasSeen(int64_t seed) const;
        [[nodiscard]] bool IsRejected(int64_t seed) const;
        [[nodiscard]] ArtInboxChoice ServerWordOf(int64_t seed) const;
        void SetServerWord(int64_t seed, ArtInboxChoice word);
    };

    /**
     * @brief `<app root>/artgen/out/inbox.json`: the marks by order id and the ids of server orders already fetched.
     * Unknown keys are ignored. The file is read by the contract of `EditorLayout/UserFile.h`.
     */
    class ArtInboxState {
    public:
        static constexpr StringView kFileName = "inbox.json";

        /// No file and a broken one are no marks; the broken one is moved aside first, which @p notice says. The error: the file is there and
        /// cannot be used now (not readable, or broken and not moved), so it must not be written
        [[nodiscard]] static std::expected<ArtInboxState, String> Load(const Path& appRoot, String& notice);
        [[nodiscard]] std::expected<void, String> Save(const Path& appRoot) const;
        [[nodiscard]] static Path FileOf(const Path& appRoot);
        /// The lock under which running editors read the file and write it again
        [[nodiscard]] static Path LockFileOf(const Path& appRoot);
        /// What Save() writes
        [[nodiscard]] String ToText() const;

        [[nodiscard]] const ArtInboxMark* Find(StringView id) const;
        [[nodiscard]] ArtInboxMark& At(StringView id);

        [[nodiscard]] bool IsFetched(StringView serverId) const;
        void NoteFetched(StringView serverId);

    private:
        HashMap<String, ArtInboxMark> _marks;
        Vector<String> _fetched;
    };

    /// One change of the marks, which can be made again on the file as another editor left it
    using ArtInboxStateChange = MoveOnlyFunction<void(ArtInboxState&)>;

}  // namespace BECore
