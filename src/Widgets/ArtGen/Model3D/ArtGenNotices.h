#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The notices file of a game, beside its `assets/`: the release build adds its rows to the engine's (NEW_GAME.md)
    inline constexpr StringView kArtGenNoticesFile = "THIRD_PARTY_NOTICES.md";

    /// What the `attribution` of a stock file's provenance says of who made it and on what terms
    struct ArtGenAttribution {
        String title;
        String author;
        String source;
        String licence;

        /// A CC-BY licence asks that the author is named; CC0 asks nothing
        [[nodiscard]] bool NeedsRow() const {
            return licence != "CC0-1.0";
        }
    };

    /// The attribution of the provenance member @p value: an error for one that is no object, lacks a field, names a licence that is not taken
    /// (CC0-1.0, CC-BY-3.0, CC-BY-4.0 are) or holds a `|`, a backtick or a line break, which would break the table
    [[nodiscard]] std::expected<ArtGenAttribution, String> ReadArtGenAttribution(JsonView value);

    /**
     * @brief The notices file @p text with the row of the file @p path (relative to the game root) written or removed: written for an
     * @p attribution that needs one, replacing the row of that path, else removed. All other text stays as it is.
     *
     * A new row goes to the end of the table under `## Models`, which is added when the file has none; an empty @p text becomes a new file.
     * Without a row to write or remove the answer is @p text itself.
     */
    [[nodiscard]] String EditArtGenNotices(StringView text, StringView path, const Optional<ArtGenAttribution>& attribution);

}  // namespace BECore
