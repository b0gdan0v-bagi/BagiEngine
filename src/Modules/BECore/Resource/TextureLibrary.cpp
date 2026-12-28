#include "TextureLibrary.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Utils/AsciiText.h>
#include <Events/ConfigEvents.h>
#include <Generated/TextureLibrary.gen.hpp>
#include <bit>

namespace BECore {

    namespace {

        struct Ids {
            static constexpr const char* sprites = "sprites";
        };

        constexpr StringView kEmptyLibraryFile = "<?xml version=\"1.0\"?>\n<root />\n";

        /// The levels whose texels are no wider than the gap of @p padding pixels between two sprites of an atlas: past them one texel
        /// of a level covers both
        TextureMips MipsKeptApartBy(int padding) {
            return TextureMips::Limited(static_cast<uint32_t>(std::bit_width(static_cast<uint32_t>(eastl::max(padding, 1)))));
        }

    }  // namespace

    void TextureLibrary::Load(IDeserializer& deserializer) {
        Clear();

        size_t count = 0;
        if (!deserializer.BeginArray("sprites", "sprite", count)) {
            return;
        }
        // `count` is an upper bound (a nameless entry is skipped, a repeated name overwrites): the capacity is never short
        _entries.reserve(_entries.size() + count);
        ReserveIndex(_entries.size() + count);
        for (size_t i = 0; i < count; ++i) {
            if (!deserializer.BeginArrayElement()) {
                break;
            }
            SpriteEntry entry;
            entry.Deserialize(deserializer);
            deserializer.EndArrayElement();
            if (!entry.name.Empty()) {
                AddOrUpdate(eastl::move(entry));
            }
        }
        deserializer.EndArray();
    }

    void TextureLibrary::Write(ISerializer& serializer) const {
        size_t count = _entries.size();
        if (!serializer.BeginArray("sprites", "sprite", count)) {
            return;
        }
        for (const auto& entry : _entries) {
            if (serializer.BeginArrayElement()) {
                entry.Serialize(serializer);
                serializer.EndArrayElement();
            }
        }
        serializer.EndArray();
    }

    void TextureLibrary::Initialize() {
        BE_PROFILE_SCOPE("TextureLibrary::Initialize");
        BE_MEM_TAG(Resource);
        Clear();
        ++_readCount;

        auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(ConfigNames::textureLibrary);
        if (!deserializer) {
            return;
        }

        Load(*deserializer);
        deserializer->FinishLoad();
        LogDeserializeErrors("TextureLibrary", *deserializer);
    }

    void TextureLibrary::FollowConfig() {
        Subscribe<ConfigEvents::ConfigChangedEvent, &TextureLibrary::OnConfigChanged>(this);
    }

    void TextureLibrary::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        // `Saved` is a write of this program, whose library already holds it or takes it itself
        if (event.name == ConfigNames::textureLibrary && (event.cause == ConfigEvents::ConfigChangeCause::Reloaded || event.cause == ConfigEvents::ConfigChangeCause::Added)) {
            Initialize();
        }
    }

    const SpriteEntry* TextureLibrary::GetSprite(PoolString name) const {
        if (_slots.empty()) {
            return nullptr;
        }
        const uint32_t value = _slots[FindSlot(name)];
        return value == kFreeSlot ? nullptr : &_entries[value - 1];
    }

    PoolString TextureLibrary::FindTexturePath(PoolString spriteId, PoolString texturePath) const {
        const SpriteEntry* const sprite = spriteId.Empty() ? nullptr : GetSprite(spriteId);
        return sprite != nullptr ? sprite->texturePath : texturePath;
    }

    TextureMips TextureLibrary::MipsFor(PoolString texturePath) const {
        TextureMips mips = TextureMips::Full();
        for (const SpriteEntry& entry : _entries) {
            if (entry.texturePath != texturePath) {
                continue;
            }
            if (entry.mipmaps.has_value() && !*entry.mipmaps) {
                return TextureMips::None();
            }
            if (!entry.atlas.has_value() || !entry.atlas->source.has_value()) {
                continue;
            }
            // A packed atlas without a record has gaps nobody knows
            const TextureMips limit = MipsKeptApartBy(entry.atlas->pack.has_value() ? entry.atlas->pack->padding : 0);
            if (limit.GetMaxLevels() < mips.GetMaxLevels()) {
                mips = limit;
            }
        }
        return mips;
    }

    bool TextureLibrary::CompressFor(PoolString texturePath) const {
        for (const SpriteEntry& entry : _entries) {
            if (entry.texturePath == texturePath && entry.compress.has_value() && !*entry.compress) {
                return false;
            }
        }
        return true;
    }

    void TextureLibrary::AddOrUpdate(SpriteEntry entry) {
        ++_revision;
        ReserveIndex(_entries.size() + 1);
        const size_t slot = FindSlot(entry.name);
        if (_slots[slot] != kFreeSlot) {
            _entries[_slots[slot] - 1] = eastl::move(entry);
        } else {
            _entries.push_back(eastl::move(entry));
            _slots[slot] = static_cast<uint32_t>(_entries.size());
        }
    }

    void TextureLibrary::Remove(PoolString name) {
        const SpriteEntry* entry = GetSprite(name);
        if (entry == nullptr) {
            return;
        }
        ++_revision;
        _entries.erase(_entries.begin() + (entry - _entries.data()));
        RebuildIndex(_entries.size());
    }

    bool TextureLibrary::Insert(SpriteEntry entry, size_t at) {
        if (entry.name.Empty() || at > _entries.size() || GetSprite(entry.name) != nullptr) {
            return false;
        }
        ++_revision;
        _entries.insert(_entries.begin() + at, eastl::move(entry));
        RebuildIndex(_entries.size());
        return true;
    }

    bool TextureLibrary::Rename(PoolString from, PoolString to) {
        const SpriteEntry* entry = GetSprite(from);
        if (entry == nullptr || to.Empty()) {
            return false;
        }
        if (from == to) {
            return true;
        }
        if (GetSprite(to) != nullptr) {
            return false;
        }
        ++_revision;
        _entries[static_cast<size_t>(entry - _entries.data())].name = to;
        RebuildIndex(_entries.size());
        return true;
    }

    const SpriteEntry* TextureLibrary::FindOtherCase(StringView name, PoolString except) const {
        const SpriteEntry* other = nullptr;
        for (const SpriteEntry& entry : _entries) {
            if (entry.name == except) {
                continue;
            }
            if (entry.name.ToStringView() == name) {
                return nullptr;
            }
            if (other == nullptr && AsciiText::EqualsIgnoreCase(entry.name.ToStringView(), name)) {
                other = &entry;
            }
        }
        return other;
    }

    PoolString TextureLibrary::MakeUniqueName(StringView base) const {
        PoolString candidate = PoolString::Intern(base);
        for (int suffix = 2; GetSprite(candidate) != nullptr || FindOtherCase(candidate.ToStringView()) != nullptr; ++suffix) {
            candidate = PoolString::Intern(Format("{}_{}", base, suffix));
        }
        return candidate;
    }

    bool TextureLibrary::WriteInto(pugi::xml_node root) const {
        if (!root) {
            return false;
        }

        XmlSerializer serializer;
        Write(serializer);
        const pugi::xml_node written = serializer.GetRootNode().child(Ids::sprites);

        // Replaced where it stands: other children of the root may follow it
        const pugi::xml_node previous = root.child(Ids::sprites);
        if (previous) {
            root.insert_copy_before(written, previous);
            root.remove_child(previous);
        } else {
            root.append_copy(written);
        }
        return true;
    }

    bool TextureLibrary::Save() {
        return CountSave(SaveFile(false));
    }

    bool TextureLibrary::SaveOverDisk() {
        return CountSave(SaveFile(true));
    }

    bool TextureLibrary::CountSave(bool saved) {
        if (saved) {
            ++_saveCount;
        }
        return saved;
    }

    bool TextureLibrary::SaveFile(bool overDisk) {
        auto& configManager = CoreManager::GetConfigManager();
        if (!configManager.HasConfig(ConfigNames::textureLibrary)) {
            XmlDocument fresh;
            return fresh.LoadFromString(kEmptyLibraryFile) && WriteInto(fresh.GetRoot().GetPugiNode()) && configManager.CreateConfig(ConfigNames::textureLibrary, fresh.ToText());
        }

        auto xmlRoot = configManager.GetConfig(ConfigNames::textureLibrary);
        if (!xmlRoot) {
            LOG_ERROR("TextureLibrary::Save: the library is a cooked file, which is read-only");
            return false;
        }

        // Before the document is changed, which a refused save leaves as it is
        if (!overDisk && configManager.CheckSave(ConfigNames::textureLibrary)) {
            return false;
        }

        if (!WriteInto(xmlRoot.GetPugiNode())) {
            return false;
        }

        return overDisk ? configManager.SaveConfigOverDisk(ConfigNames::textureLibrary) : configManager.SaveConfig(ConfigNames::textureLibrary);
    }

    void TextureLibrary::Clear() {
        ++_revision;
        _entries.clear();
        _slots.clear();
    }

    size_t TextureLibrary::FindSlot(PoolString name) const {
        const size_t mask = _slots.size() - 1;
        // Linear probing ends: the table is never more than half full, so a free slot is always ahead
        for (size_t slot = static_cast<size_t>(name.HashValue()) & mask;; slot = (slot + 1) & mask) {
            const uint32_t value = _slots[slot];
            if (value == kFreeSlot || _entries[value - 1].name == name) {
                return slot;
            }
        }
    }

    void TextureLibrary::ReserveIndex(size_t count) {
        if (_slots.size() < kMinSlots || _slots.size() < count * kSlotsPerEntry) {
            RebuildIndex(count);
        }
    }

    void TextureLibrary::RebuildIndex(size_t count) {
        size_t size = eastl::max(kMinSlots, _slots.size());
        while (size < count * kSlotsPerEntry) {
            size *= 2;
        }
        // The size is a power of two, so FindSlot masks instead of dividing; assign keeps the block when the size fits
        _slots.assign(size, kFreeSlot);
        for (size_t i = 0; i < _entries.size(); ++i) {
            _slots[FindSlot(_entries[i].name)] = static_cast<uint32_t>(i + 1);
        }
    }

}  // namespace BECore
