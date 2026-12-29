#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/TextureMips.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>
#include <cstdint>

namespace pugi {
    class xml_node;
}

namespace BECore::ConfigEvents {
    struct ConfigChangedEvent;
}

namespace BECore {

    class IDeserializer;
    class ISerializer;

    /// Where the pixels of a packed sprite came from: a file and the rectangle of it.
    struct SpriteSource {
        BE_CLASS(SpriteSource)

        BE_REFLECT_FIELD PoolString texturePath;
        BE_REFLECT_FIELD Rect rect{};

        [[nodiscard]] bool operator==(const SpriteSource&) const = default;
    };

    /// The settings a group was last packed with, plain data so the library file does not depend on the editor: `sizeMode` is the
    /// name of the editor's `AtlasSizeMode`. A repack that must give the owner's atlas again reads them back.
    struct AtlasPackRecord {
        BE_CLASS(AtlasPackRecord)

        BE_REFLECT_FIELD int padding = 0;
        BE_REFLECT_FIELD PoolString sizeMode;
        BE_REFLECT_FIELD uint32_t maxSide = 0;

        [[nodiscard]] bool operator==(const AtlasPackRecord&) const = default;
    };

    /// The atlas group a sprite belongs to. `source` is engaged exactly when the sprite is packed: the entry's own `texturePath`
    /// and `srcRect` then point into the atlas file and `source` keeps what Unpack restores. `pack` is engaged once the group was
    /// packed and is the same for every member.
    struct SpriteAtlasLink {
        BE_CLASS(SpriteAtlasLink)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD Optional<SpriteSource> source;
        BE_REFLECT_FIELD Optional<AtlasPackRecord> pack;

        [[nodiscard]] bool operator==(const SpriteAtlasLink&) const = default;
    };

    /// One named sprite: a texture and a rectangle of it. Reflected: the fields are the file's attributes (`Resource/CLAUDE.md`,
    /// "TextureLibrary"). `BE_CLASS` adds a vptr, so it is not an aggregate: default-construct and assign the fields. An optional
    /// field is written only when engaged, so a sprite without an atlas writes what it always did.
    struct SpriteEntry {
        BE_CLASS(SpriteEntry)

        BE_REFLECT_FIELD PoolString name;
        BE_REFLECT_FIELD PoolString texturePath;
        BE_REFLECT_FIELD Rect srcRect{};
        BE_REFLECT_FIELD Optional<SpriteAtlasLink> atlas;
        /// False opts the whole file of `texturePath` out of mip chains (TextureLibrary::MipsFor); absent or true asks for nothing
        BE_REFLECT_FIELD Optional<bool> mipmaps;
        /// False keeps the whole file of `texturePath` in RGBA8 (TextureLibrary::CompressFor); absent or true asks for nothing
        BE_REFLECT_FIELD Optional<bool> compress;

        /// The name of the atlas group, empty for a sprite in none
        [[nodiscard]] PoolString GetAtlasGroup() const {
            return atlas.has_value() ? atlas->name : PoolString();
        }

        [[nodiscard]] bool operator==(const SpriteEntry&) const = default;
    };

    /**
     * @brief The reflected root of a cooked `TextureLibrary.bin`: it names the layout of the file for the content stamp and nothing else
     *
     * `TextureLibrary` reads and writes by hand (`<sprite>` elements), so it has no reflected type to stamp. The binary form ignores
     * element names, so `TextureLibrary::Write` and `Serialize` of this type give the same bytes. The engine never fills one.
     */
    struct TextureLibraryFile {
        BE_CLASS(TextureLibraryFile)

        BE_REFLECT_FIELD Vector<SpriteEntry> sprites;
    };

    /** @brief Named sprites from the active game's TextureLibrary.xml; reached through CoreManager::GetTextureLibrary(). */
    class TextureLibrary : private SubscriptionHolder {
    public:
        TextureLibrary() = default;
        ~TextureLibrary() = default;

        TextureLibrary(const TextureLibrary&) = delete;
        TextureLibrary& operator=(const TextureLibrary&) = delete;

        /** @brief Needs ConfigManager::Initialize() first. A missing config file leaves the library empty. */
        void Initialize();

        /**
         * @brief From now on Initialize() runs again whenever ConfigManager reads the file anew (a change on disk, a ReloadConfig), so the file wins
         * over what the library holds; call once. The engine's own library does; one made elsewhere stays as it is until it calls this
         */
        void FollowConfig();

        /// Counts the calls of Initialize: a holder of edits of the entries drops them when it moved
        [[nodiscard]] uint32_t GetReadCount() const {
            return _readCount;
        }

        /// Counts the successful saves, whoever asked for one: a holder of an unsaved mark moves its saved point when it moved
        [[nodiscard]] uint32_t GetSaveCount() const {
            return _saveCount;
        }

        /**
         * @brief Replaces the library with the `<sprites>` of @p deserializer, positioned at the config root.
         *
         * A missing `sprites` leaves it empty; a missing field is the default. The skip and overwrite rules and the lenient reading
         * are in `Resource/CLAUDE.md`, "TextureLibrary".
         */
        void Load(IDeserializer& deserializer);

        /** @brief Writes every entry in insertion order, in the shape Load reads; `sprites` is written even when empty. */
        void Write(ISerializer& serializer) const;

        /** @return The entry, or nullptr; valid until the library changes. */
        [[nodiscard]] const SpriteEntry* GetSprite(PoolString name) const;

        /// The file a picture that a sprite id or a path names is read from: the sprite's when the library has the id, else @p texturePath
        [[nodiscard]] PoolString FindTexturePath(PoolString spriteId, PoolString texturePath) const;

        [[nodiscard]] const Vector<SpriteEntry>& GetAll() const {
            return _entries;
        }

        /// Counts every change of the library (a load, `AddOrUpdate`, `Insert`, `Remove` of an entry, a `Rename` that renamed): a holder of resolved sprites
        /// binds again when it moved. A plain counter, no event; it wraps after 2^32 changes
        [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        /**
         * @brief The mip levels the texture file at @p texturePath is loaded with, as the sprites cut from it say: none when one opts
         * out, as many as the padding of its atlas keeps apart when sprites are packed into it, else the whole chain. The path is
         * compared as written.
         */
        [[nodiscard]] TextureMips MipsFor(PoolString texturePath) const;

        /// Whether the texture file at @p texturePath may be cooked into GPU blocks: false when a sprite cut from it says
        /// `compress="false"`. The path is compared as written
        [[nodiscard]] bool CompressFor(PoolString texturePath) const;

        void AddOrUpdate(SpriteEntry entry);

        void Remove(PoolString name);

        /**
         * @brief Puts @p entry at position @p at, the others moving up (`at` equal to the size appends)
         * @return false, and nothing changed, when the name is empty or names another entry, or @p at is past the size.
         */
        bool Insert(SpriteEntry entry, size_t at);

        /**
         * @brief Renames the entry @p from to @p to; it keeps its position and data.
         * @return false, and nothing changed, when @p from is missing, @p to is empty or @p to names another entry; `from == to` is true.
         */
        bool Rename(PoolString from, PoolString to);

        /**
         * @return The entry whose name is @p name in other letters (ASCII case), or nullptr; nullptr too when an entry is named exactly @p name, so
         * a library that already holds both spellings takes writes to either. @p except is not looked at: a sprite may change the case of its own
         * name. A sprite names its files, and two such names are one file on Windows and macOS, so a writer asks before it lets a new name in.
         */
        [[nodiscard]] const SpriteEntry* FindOtherCase(StringView name, PoolString except = {}) const;

        /** @return @p base when no entry has that name in any case, else `base_2`, `base_3`, ... the first free one. */
        [[nodiscard]] PoolString MakeUniqueName(StringView base) const;

        /**
         * @brief Puts the library into @p root, the root element of a config document: `sprites` is replaced where it stands (the
         * other children and the comments are not touched), or appended when the document has none. The pure half of Save.
         * @return false when @p root is not a valid node.
         */
        bool WriteInto(pugi::xml_node root) const;

        /**
         * @brief Writes the library back into the config file, leaving the rest of the file as it is; a product with no file gets one.
         * @return false when the file cannot be written, is a cooked `.bin`, or is there and did not load: it is never overwritten. Also false, with
         * the cached document untouched, when ConfigManager::CheckSave refuses: the file changed or vanished on disk since it was read.
         */
        bool Save();

        /// Save that writes over whatever the file holds now: for a user who chose to drop the change on disk
        bool SaveOverDisk();

    private:
        static constexpr uint32_t kFreeSlot = 0;
        static constexpr size_t kMinSlots = 16;
        /// The index is never more than half full, so a probe always ends at a free slot
        static constexpr size_t kSlotsPerEntry = 2;

        void Clear();
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        /// Save and SaveOverDisk; with @p overDisk the file is not compared first
        bool SaveFile(bool overDisk);
        /// Moves the save count when @p saved
        /// @return @p saved
        bool CountSave(bool saved);
        /// The slot that holds @p name, or the free slot where it would go. `_slots` is not empty and at most half full.
        [[nodiscard]] size_t FindSlot(PoolString name) const;
        /// Makes room for @p count entries, rebuilding the index only when it would pass half full
        void ReserveIndex(size_t count);
        /// Fills the index anew from `_entries`, with room for @p count
        void RebuildIndex(size_t count);

        Vector<SpriteEntry> _entries;
        /// Open addressing over `_entries`: a slot holds an entry's position + 1, `kFreeSlot` is free. One block for the whole
        /// library, so a load does not allocate per sprite.
        Vector<uint32_t> _slots;
        uint32_t _revision = 0;
        uint32_t _readCount = 0;
        uint32_t _saveCount = 0;
    };

}  // namespace BECore
