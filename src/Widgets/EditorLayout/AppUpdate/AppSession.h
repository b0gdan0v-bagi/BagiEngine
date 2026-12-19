#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// Where the session of the person lies: a file of the editor's person folder, never of a project. Empty without that folder. Main thread only
    [[nodiscard]] Path AppSessionFile();

    /// Writes the cookie of @p origin so that only the person can read it, over what the file held
    [[nodiscard]] std::expected<void, String> SaveAppSession(const Path& file, StringView origin, StringView cookie);

    /// The cookie to send to @p origin; none without a file, for a session of another origin, or for a file others can read
    [[nodiscard]] Optional<String> LoadAppSession(const Path& file, StringView origin);

    /// Forgets the session, if there is one
    void RemoveAppSession(const Path& file);

}  // namespace BECore
