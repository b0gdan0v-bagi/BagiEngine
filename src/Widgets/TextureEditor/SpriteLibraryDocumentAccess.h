#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// An entry on both sides of one change; a rename gives them two names
    struct SpriteChange {
        SpriteEntry before;
        SpriteEntry after;
    };

    /**
     * @brief The sprite library by property path, for a client of the control API
     *
     * A path is `sprites[i]` and a property of that entry, `i` being its position in the list. Another first name and an index outside the list are
     * `not_found`; `sprites` and `sprites[i]` alone are `not_a_value`. `atlas.name` of a sprite with no atlas reads as an empty text, so that a cleared
     * one reads back. The codes are those of the by-name methods (`PropertyErrorCode`).
     */
    [[nodiscard]] std::expected<PropertyValue, ControlError> ReadSpriteValue(const TextureLibrary& library, StringView path);

    /**
     * @brief Writes the leaf at @p path by the rules of the panel, and answers the change: none for the value held already. A refused write changes nothing
     *
     * Values are taken as `SetClientProperty` takes them while authoring. `name` goes through `TextureLibrary::Rename` (an empty or a taken one is
     * `out_of_range`) and `atlas.name` through `SetSpriteAtlas` (empty ends the link; a bad name is `out_of_range`). `read_only`: the `texturePath`,
     * `srcRect` and `atlas` of a packed sprite, which point into its atlas, and `atlas.source` and `atlas.pack` of any sprite.
     */
    [[nodiscard]] std::expected<Optional<SpriteChange>, ControlError> WriteSpriteValue(TextureLibrary& library, StringView path, const PropertyValue& value);

    /**
     * @brief Makes the entry that is @p from into @p to, in its place in the list
     * @return false, and nothing changed, when no entry is exactly @p from or the name of @p to is another entry's
     */
    [[nodiscard]] bool ReplaceSprite(TextureLibrary& library, const SpriteEntry& from, const SpriteEntry& to);

    /**
     * @brief Writes the library, or what @p path names in it, as one JSON value in the shape `TextureLibrary::Write` gives
     *
     * An empty path is `{"sprites": [...]}`, `sprites` the array and `sprites[i]` one entry; a part of an entry is that of `WriteSnapshotPart`. Nothing is
     * written on an error.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteSpriteSnapshot(const TextureLibrary& library, StringView path, JsonWriter& writer);

}  // namespace BECore
