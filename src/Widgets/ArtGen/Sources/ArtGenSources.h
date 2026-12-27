#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <expected>

/// Where art can be made (CLAUDE.md here): the answers are the session's `BuildSources()`, this is what is kept of the person's choice
namespace BECore {

    /// In the editor's user folder: the choice is of this computer, not of a project
    inline constexpr StringView kArtGenTargetFile = "artgen-target.json";

    // The ids of the sources beside kArtGenDefaultProvider and kArtGenGpuProvider
    inline constexpr StringView kArtGenCiSource = "ci";
    inline constexpr StringView kArtGenGeminiSource = "gemini";

    /// The kept choice; none when there is no file. An error is a sentence about a file that says none
    [[nodiscard]] std::expected<Optional<ArtGenTarget>, String> ReadArtGenTarget(const Path& userDirectory);

    [[nodiscard]] std::expected<void, String> WriteArtGenTarget(const Path& userDirectory, ArtGenTarget target);

}  // namespace BECore
