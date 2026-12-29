#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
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
     * Values are taken as `SetClientProperty` takes them while authoring. `name` goes through `TextureLibrary::Rename` (an empty one, a taken one and another
     * sprite's in other letters are `out_of_range`) and `atlas.name` through `SetSpriteAtlas` (empty ends the link; a bad name and another group's in
     * other letters are `out_of_range`). `read_only`: the `texturePath`, `srcRect` and `atlas` of a packed sprite, which point into its atlas, and
     * `atlas.source` and `atlas.pack` of any sprite.
     */
    [[nodiscard]] std::expected<Optional<SpriteChange>, ControlError> WriteSpriteValue(TextureLibrary& library, StringView path, const PropertyValue& value);

    /// An entry that went in or came out of the list, where, and how many the library holds after
    struct SpriteListEdit {
        SpriteEntry entry;
        size_t at = 0;
        size_t size = 0;
    };

    /**
     * @brief Replaces what @p path names, `sprites[i]` or its `srcRect`, by @p value, read as the file holds it; a scalar leaf is a write of `WriteSpriteValue`
     *
     * Strict and all or nothing: a value the entry does not read as, or one the rules of `WriteSpriteValue` refuse in the result (a packed sprite's picture, `atlas.source`,
     * `atlas.pack`), is refused and changes nothing. A whole entry is the new one: what it leaves out is the default; `atlas` takes a group `name` alone. The list as a whole
     * and the other parts of `atlas` are `not_editable`. Answers no change for an equal value.
     */
    [[nodiscard]] std::expected<Optional<SpriteChange>, ControlError> PutSprite(TextureLibrary& library, StringView path, JsonView value);

    /**
     * @brief Puts a new entry into the list `sprites` (@p path ends at it) at @p at, the end without it; @p value is the entry as the file holds it
     *
     * An empty or a taken name, another sprite's or group's name in other letters and a position past the size are `out_of_range`; a value that does not read as an entry is `invalid_params`;
     * `atlas.source` and `atlas.pack` are `read_only` (Pack writes them). Nothing changes on an error.
     */
    [[nodiscard]] std::expected<SpriteListEdit, ControlError> InsertSprite(TextureLibrary& library, StringView path, Optional<size_t> at, Optional<JsonView> value);

    /// Takes the entry at @p at out of the list `sprites`; an index past the size is `out_of_range`
    [[nodiscard]] std::expected<SpriteListEdit, ControlError> RemoveSprite(TextureLibrary& library, StringView path, size_t at);

    /**
     * @brief Puts @p entry back at @p at, or at the end when the list is shorter now (another writer moved it)
     * @return where it went, none (and nothing changed) when its name is empty or another entry's
     */
    [[nodiscard]] Optional<size_t> PlaceSprite(TextureLibrary& library, const SpriteEntry& entry, size_t at);

    /**
     * @brief Takes out the entry that is exactly @p entry
     * @return where it stood, none (and nothing changed) when no entry is exactly that
     */
    [[nodiscard]] Optional<size_t> TakeSpriteOut(TextureLibrary& library, const SpriteEntry& entry);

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
