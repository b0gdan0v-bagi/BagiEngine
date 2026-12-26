#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// What the person did with one order
    struct ArtInboxMark {
        bool seen = false;
        Optional<int64_t> chosen;
        Vector<int64_t> rejected;
        String accepted;  // the name a variant was last accepted as; empty: none

        [[nodiscard]] bool IsRejected(int64_t seed) const;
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
