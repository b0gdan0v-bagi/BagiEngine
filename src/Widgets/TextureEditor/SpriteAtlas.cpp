#include "SpriteAtlas.h"

#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kAtlasExtension = ".png";
        constexpr float kRectTolerance = 0.001f;
        constexpr float kHalfPixel = 0.5f;
        /// A narrower gap has no room for an edge pixel of each neighbour, and buys no mip level
        constexpr int kMinExtrudedPadding = 2;

        /// Where a member's pixels come from
        struct MemberSource {
            PoolString texturePath;
            Rect rect;
        };

        bool IsInGroup(const SpriteEntry& entry, StringView atlasName) {
            return !atlasName.empty() && entry.atlas.has_value() && entry.atlas->name.ToStringView() == atlasName;
        }

        MemberSource SourceOf(const SpriteEntry& entry) {
            if (IsPackedSprite(entry)) {
                return {entry.atlas->source->texturePath, entry.atlas->source->rect};
            }
            return {entry.texturePath, entry.srcRect};
        }

        std::expected<void, String> CheckAtlasName(StringView atlasName) {
            if (!IsValidSpriteName(atlasName)) {
                return std::unexpected(Format("'{}' is not an atlas name: use 1 to {} letters, digits, _ or -", atlasName, kMaxSpriteNameLength));
            }
            return {};
        }

        /// Whether a pack of @p atlasName reads the source of @p entry: now for a member, at its own repack for a packed sprite of another group
        bool IsReadByAPack(const SpriteEntry& entry, StringView atlasName) {
            return IsInGroup(entry, atlasName) || IsPackedSprite(entry);
        }

        String SourceIsOutputError(PoolString spriteName, PoolString atlasPath) {
            return Format("'{}' takes its picture from {}: use another atlas name or move the picture", spriteName.ToStringView(), atlasPath.ToStringView());
        }

        bool IsPackedOn(const TextureLibrary& library, PoolString atlasPath) {
            const Vector<SpriteEntry>& all = library.GetAll();
            return eastl::any_of(all.begin(), all.end(), [atlasPath](const SpriteEntry& entry) { return IsPackedSprite(entry) && entry.texturePath == atlasPath; });
        }

        /// The check of the file system, before @p built replaces a picture: `WriteAtlas` calls it while the library is still unchanged
        std::expected<void, String> CheckReplacedPicture(const TextureLibrary& library, StringView atlasName, const RgbaImage& built, const Path& target, const AtlasIo& io) {
            const PoolString atlasPath = AtlasTexturePath(atlasName);
            // Exact, unlike the sources: a group whose name differs only in case does not make a file this one's
            const bool packedOnIt = IsPackedOn(library, atlasPath);
            if (const Optional<String> other = FindFileOfOtherCase(target); other && !packedOnIt) {
                return std::unexpected(Format("assets/{}/{} differs from {} only in case, one file on Windows and macOS: rename or remove it, or use another atlas name", kAtlasAssetsFolder, *other,
                                              atlasPath.ToStringView()));
            }
            // A lower layer's picture counts too: the new file would shadow it
            const Path picture = GetFileInfo(target) ? target : io.resolve(atlasPath.ToStringView());
            if (!GetFileInfo(picture)) {
                return {};
            }

            bool drawnUnpacked = false;
            for (const SpriteEntry& entry : library.GetAll()) {
                // Another spelling or a link of a source; an error says one of the two files is missing, so they are not the same
                if (IsReadByAPack(entry, atlasName) && IsSameFile(io.resolve(SourceOf(entry).texturePath.ToStringView()), picture).value_or(false)) {
                    return std::unexpected(SourceIsOutputError(entry.name, atlasPath));
                }
                drawnUnpacked = drawnUnpacked || (!IsPackedSprite(entry) && IsSameFile(io.resolve(entry.texturePath.ToStringView()), picture).value_or(false));
            }
            // A pack record outlives Unpack, and by then the file may hold a picture somebody else put there and draws
            if (packedOnIt || (HasPackRecord(library, atlasName) && !drawnUnpacked)) {
                return {};
            }

            const auto old = LoadRgbaImage(picture);
            if (old && old->width == built.width && old->height == built.height && old->pixels == built.pixels) {
                return {};
            }
            return std::unexpected(Format("{} is a picture no sprite is packed on: rename or remove it, or use another atlas name", atlasPath.ToStringView()));
        }

        int64_t RoundEdge(float value) {
            return static_cast<int64_t>(std::floor(value + kHalfPixel));
        }

        std::expected<AtlasCrop, String> CropOf(PoolString spriteName, const Rect& rect, const ImageSize& image) {
            const float imageWidth = static_cast<float>(image.width);
            const float imageHeight = static_cast<float>(image.height);
            if (rect.x < -kRectTolerance || rect.y < -kRectTolerance || rect.x + rect.w > imageWidth + kRectTolerance || rect.y + rect.h > imageHeight + kRectTolerance) {
                return std::unexpected(Format("'{}': the rect {}, {}, {}, {} is not inside its {}x{} image", spriteName.ToStringView(), rect.x, rect.y, rect.w, rect.h, image.width, image.height));
            }

            const int64_t maxX = static_cast<int64_t>(image.width);
            const int64_t maxY = static_cast<int64_t>(image.height);
            // A side that rounds to nothing still takes one pixel, moved inside the image when the rect sits on its edge
            const int64_t left = std::clamp<int64_t>(RoundEdge(rect.x), 0, maxX - 1);
            const int64_t top = std::clamp<int64_t>(RoundEdge(rect.y), 0, maxY - 1);
            const int64_t right = std::clamp<int64_t>(RoundEdge(rect.x + rect.w), left + 1, maxX);
            const int64_t bottom = std::clamp<int64_t>(RoundEdge(rect.y + rect.h), top + 1, maxY);
            return AtlasCrop{static_cast<uint32_t>(left), static_cast<uint32_t>(top), static_cast<uint32_t>(right - left), static_cast<uint32_t>(bottom - top)};
        }

        AtlasPackRecord RecordOf(const PackSettings& settings) {
            AtlasPackRecord record;
            record.padding = settings.padding;
            record.sizeMode = EnumUtils<AtlasSizeMode>::ToPoolString(settings.sizeMode);
            record.maxSide = settings.maxSide;
            return record;
        }

        /// The record of the first member by name that has one
        const AtlasPackRecord* FindPackRecord(const TextureLibrary& library, StringView atlasName) {
            for (const PoolString name : AtlasMembers(library, atlasName)) {
                const SpriteEntry& entry = *library.GetSprite(name);
                if (entry.atlas->pack.has_value()) {
                    return &*entry.atlas->pack;
                }
            }
            return nullptr;
        }

        void CopyCrop(const RgbaImage& source, const AtlasCrop& crop, RgbaImage& atlas, const PackedRect& at) {
            const size_t rowBytes = static_cast<size_t>(crop.width) * kBytesPerPixel;
            for (uint32_t row = 0; row < crop.height; ++row) {
                const size_t from = (static_cast<size_t>(crop.y + row) * source.width + crop.x) * kBytesPerPixel;
                const size_t to = (static_cast<size_t>(at.y + row) * atlas.width + at.x) * kBytesPerPixel;
                std::copy_n(source.pixels.data() + from, rowBytes, atlas.pixels.data() + to);
            }
        }

        uint8_t* AtlasPixel(RgbaImage& atlas, uint32_t x, uint32_t y) {
            return atlas.pixels.data() + (static_cast<size_t>(y) * atlas.width + x) * kBytesPerPixel;
        }

        /// Repeats the edge pixels of the sprite of @p crop's size already at @p at into its share of the gaps around it (`BuildAtlas`).
        /// The share is the sprite grown by @p padding, shifted back by half of it, so it meets no other as long as the grown sprites do
        /// not overlap (`PackSizes`)
        void ExtrudeEdges(RgbaImage& atlas, const AtlasCrop& crop, const PackedRect& at, uint32_t padding) {
            const uint32_t before = padding / 2;
            const uint32_t after = padding - before;
            const uint32_t left = at.x - std::min(before, at.x);
            const uint32_t top = at.y - std::min(before, at.y);
            const uint32_t right = std::min(at.x + crop.width + after, atlas.width);
            const uint32_t bottom = std::min(at.y + crop.height + after, atlas.height);
            const uint32_t lastColumn = at.x + crop.width - 1;
            const uint32_t lastRow = at.y + crop.height - 1;

            for (uint32_t y = at.y; y <= lastRow; ++y) {
                for (uint32_t x = left; x < at.x; ++x) {
                    std::copy_n(AtlasPixel(atlas, at.x, y), kBytesPerPixel, AtlasPixel(atlas, x, y));
                }
                for (uint32_t x = lastColumn + 1; x < right; ++x) {
                    std::copy_n(AtlasPixel(atlas, lastColumn, y), kBytesPerPixel, AtlasPixel(atlas, x, y));
                }
            }
            // Whole rows, already widened above, so the corners come with them
            const size_t rowBytes = static_cast<size_t>(right - left) * kBytesPerPixel;
            for (uint32_t y = top; y < at.y; ++y) {
                std::copy_n(AtlasPixel(atlas, left, at.y), rowBytes, AtlasPixel(atlas, left, y));
            }
            for (uint32_t y = lastRow + 1; y < bottom; ++y) {
                std::copy_n(AtlasPixel(atlas, left, lastRow), rowBytes, AtlasPixel(atlas, left, y));
            }
        }

    }  // namespace

    PoolString AtlasTexturePath(StringView atlasName) {
        return PoolString::Intern(Format("assets/{}/{}{}", kAtlasAssetsFolder, atlasName, kAtlasExtension));
    }

    String OtherCaseError(StringView name, StringView held) {
        return Format("'{}' differs only in case from '{}': one file on Windows and macOS", name, held);
    }

    std::expected<void, String> CheckAtlasCase(const TextureLibrary& library, StringView atlasName, PoolString except) {
        const SpriteEntry* other = nullptr;
        for (const SpriteEntry& entry : library.GetAll()) {
            if (entry.name == except || !entry.atlas.has_value()) {
                continue;
            }
            const StringView group = entry.atlas->name.ToStringView();
            if (group == atlasName) {
                return {};
            }
            if (other == nullptr && AsciiText::EqualsIgnoreCase(group, atlasName)) {
                other = &entry;
            }
        }
        if (other != nullptr) {
            return std::unexpected(OtherCaseError(atlasName, other->atlas->name.ToStringView()));
        }
        return {};
    }

    std::expected<void, String> CheckNewSpritePicture(const TextureLibrary& library, StringView sprite, StringView texturePath) {
        if (const SpriteEntry* const other = library.FindOtherCase(sprite)) {
            return std::unexpected(OtherCaseError(sprite, other->name.ToStringView()));
        }
        for (const SpriteEntry& entry : library.GetAll()) {
            const PoolString source = entry.atlas && entry.atlas->source ? entry.atlas->source->texturePath : PoolString{};
            for (const PoolString held : {entry.texturePath, source}) {
                const StringView path = held.ToStringView();
                if (path != texturePath && AsciiText::EqualsIgnoreCase(path, texturePath)) {
                    return std::unexpected(Format("'{}' draws {}, which differs from {} only in case: one file on Windows and macOS", entry.name.ToStringView(), path, texturePath));
                }
            }
        }
        return {};
    }

    Optional<String> FindFileOfOtherCase(const Path& file) {
        const StringView name = PathFilename(file.View());
        Optional<String> other;
        bool exact = false;
        // A folder that cannot be listed has nothing to refuse: the write itself says what is wrong with it
        static_cast<void>(WalkDirectory(file.Parent().View(), WalkMode::Folder, [&](StringView entry, FileKind) {
            exact = entry == name;
            if (!exact && !other && AsciiText::EqualsIgnoreCase(entry, name)) {
                other = String(entry);
            }
            return !exact;
        }));
        return exact ? Optional<String>() : other;
    }

    void KeepSpriteChoices(const SpriteEntry& from, SpriteEntry& to) {
        to.mipmaps = from.mipmaps;
        to.compress = from.compress;
        to.atlas = from.atlas;
    }

    std::expected<bool, String> SetSpriteAtlas(TextureLibrary& library, PoolString spriteName, StringView atlasName) {
        const SpriteEntry* found = library.GetSprite(spriteName);
        if (found == nullptr) {
            return std::unexpected(Format("there is no sprite '{}'", spriteName.ToStringView()));
        }
        if (IsPackedSprite(*found)) {
            return std::unexpected(Format("'{}' is packed on '{}': unpack first", spriteName.ToStringView(), found->atlas->name.ToStringView()));
        }
        if (!atlasName.empty()) {
            if (auto valid = CheckAtlasName(atlasName); !valid) {
                return std::unexpected(valid.error());
            }
        }

        const bool inGroup = found->atlas.has_value();
        if (atlasName.empty() ? !inGroup : IsInGroup(*found, atlasName)) {
            return false;
        }
        if (!atlasName.empty()) {
            if (auto spelled = CheckAtlasCase(library, atlasName, spriteName); !spelled) {
                return std::unexpected(spelled.error());
            }
        }

        SpriteEntry changed = *found;
        if (atlasName.empty()) {
            changed.atlas.reset();
        } else {
            SpriteAtlasLink link;
            link.name = PoolString::Intern(atlasName);
            changed.atlas = link;
        }
        library.AddOrUpdate(eastl::move(changed));
        return true;
    }

    Vector<PoolString> AtlasMembers(const TextureLibrary& library, StringView atlasName) {
        Vector<PoolString> members;
        for (const SpriteEntry& entry : library.GetAll()) {
            if (IsInGroup(entry, atlasName)) {
                members.push_back(entry.name);
            }
        }
        eastl::sort(members.begin(), members.end(), [](const PoolString& a, const PoolString& b) { return a.ToStringView() < b.ToStringView(); });
        return members;
    }

    bool HasPackRecord(const TextureLibrary& library, StringView atlasName) {
        return FindPackRecord(library, atlasName) != nullptr;
    }

    PackSettings PackSettingsOf(const TextureLibrary& library, StringView atlasName) {
        PackSettings settings;
        const AtlasPackRecord* record = FindPackRecord(library, atlasName);
        if (record == nullptr) {
            return settings;
        }
        if (record->padding >= 0 && record->padding <= kMaxAtlasPadding) {
            settings.padding = record->padding;
        }
        if (const Optional<AtlasSizeMode> mode = EnumUtils<AtlasSizeMode>::Cast(record->sizeMode.ToStringView())) {
            settings.sizeMode = *mode;
        }
        if (record->maxSide >= 1 && record->maxSide <= kMaxSpriteImageSide) {
            settings.maxSide = record->maxSide;
        }
        return settings;
    }

    AtlasCounts AtlasSummary(const TextureLibrary& library, StringView atlasName) {
        AtlasCounts counts;
        for (const SpriteEntry& entry : library.GetAll()) {
            if (IsInGroup(entry, atlasName)) {
                ++counts.members;
                if (IsPackedSprite(entry)) {
                    ++counts.packed;
                }
            }
        }
        return counts;
    }

    std::expected<PlannedAtlas, String> PlanAtlas(const TextureLibrary& library, StringView atlasName, const PackSettings& settings, AtlasSizeLookup sizeOf) {
        if (auto valid = CheckAtlasName(atlasName); !valid) {
            return std::unexpected(valid.error());
        }
        const Vector<PoolString> names = AtlasMembers(library, atlasName);
        if (names.empty()) {
            return std::unexpected(Format("no sprite belongs to the atlas '{}'", atlasName));
        }

        for (const SpriteEntry& entry : library.GetAll()) {
            if (!entry.atlas.has_value() || (!entry.atlas->source.has_value() && !entry.atlas->pack.has_value())) {
                continue;
            }
            const StringView group = entry.atlas->name.ToStringView();
            if (group != atlasName && AsciiText::EqualsIgnoreCase(group, atlasName)) {
                return std::unexpected(
                    Format("atlas '{}' differs only in case and has a pack of its own, one file on Windows and macOS: give one of them another name (Unpack first if packed)", group));
            }
        }

        // Ignoring case: the file systems of Windows and macOS do
        const PoolString atlasPath = AtlasTexturePath(atlasName);
        for (const SpriteEntry& entry : library.GetAll()) {
            if (IsReadByAPack(entry, atlasName) && AsciiText::EqualsIgnoreCase(SourceOf(entry).texturePath.ToStringView(), atlasPath.ToStringView())) {
                return std::unexpected(SourceIsOutputError(entry.name, atlasPath));
            }
        }

        // Each source file is asked for its size once, however many members cut from it
        UnorderedPoolMap<ImageSize> sizeOfPath;
        PlannedAtlas plan;
        plan.members.reserve(names.size());
        Vector<PackSize> sizes;
        sizes.reserve(names.size());

        for (const PoolString name : names) {
            const MemberSource source = SourceOf(*library.GetSprite(name));
            if (source.texturePath.Empty()) {
                return std::unexpected(Format("'{}' has no texture", name.ToStringView()));
            }
            if (source.rect.IsEmpty()) {
                return std::unexpected(Format("'{}' has an empty rect", name.ToStringView()));
            }

            auto known = sizeOfPath.find(source.texturePath);
            if (known == sizeOfPath.end()) {
                auto looked = sizeOf(source.texturePath);
                if (!looked) {
                    return std::unexpected(Format("'{}': cannot read {}: {}", name.ToStringView(), source.texturePath.ToStringView(), looked.error()));
                }
                known = sizeOfPath.emplace(source.texturePath, *looked).first;
            }

            auto crop = CropOf(name, source.rect, known->second);
            if (!crop) {
                return std::unexpected(crop.error());
            }
            sizes.push_back(PackSize{crop->width, crop->height});
            PlannedMember member;
            member.name = name;
            member.sourcePath = source.texturePath;
            member.sourceRect = source.rect;
            member.crop = *crop;
            plan.members.push_back(member);
        }

        auto layout = PackSizes(sizes, settings);
        if (!layout) {
            return std::unexpected(String(AtlasPackErrorText(layout.error())));
        }
        plan.width = layout->width;
        plan.height = layout->height;
        for (size_t i = 0; i < plan.members.size(); ++i) {
            plan.members[i].at = layout->placements[i];
        }
        return plan;
    }

    std::expected<BuiltAtlas, String> BuildAtlas(const TextureLibrary& library, StringView atlasName, const PackSettings& settings, AtlasImageLoader loader) {
        // The plan asks for each distinct file once; the lookup keeps the image for the pixel copy
        Vector<RgbaImage> images;
        UnorderedPoolMap<size_t> imageOf;
        auto sizeOf = [&](PoolString path) -> std::expected<ImageSize, String> {
            auto loaded = loader(path);
            if (!loaded) {
                return std::unexpected(loaded.error());
            }
            const ImageSize size{loaded->width, loaded->height};
            imageOf[path] = images.size();
            images.push_back(eastl::move(*loaded));
            return size;
        };
        auto plan = PlanAtlas(library, atlasName, settings, sizeOf);
        if (!plan) {
            return std::unexpected(plan.error());
        }

        BuiltAtlas built;
        built.image.width = plan->width;
        built.image.height = plan->height;
        built.image.pixels.assign(static_cast<size_t>(plan->width) * plan->height * kBytesPerPixel, 0);
        built.entries.reserve(plan->members.size());

        const PoolString atlasPath = AtlasTexturePath(atlasName);
        for (const PlannedMember& member : plan->members) {
            CopyCrop(images[imageOf[member.sourcePath]], member.crop, built.image, member.at);
            if (settings.padding >= kMinExtrudedPadding) {
                ExtrudeEdges(built.image, member.crop, member.at, static_cast<uint32_t>(settings.padding));
            }

            SpriteEntry entry = *library.GetSprite(member.name);
            SpriteSource kept;
            kept.texturePath = member.sourcePath;
            kept.rect = member.sourceRect;
            entry.atlas->source = kept;
            entry.atlas->pack = RecordOf(settings);
            entry.texturePath = atlasPath;
            entry.srcRect = Rect(static_cast<float>(member.at.x), static_cast<float>(member.at.y), static_cast<float>(member.crop.width), static_cast<float>(member.crop.height));
            built.entries.push_back(eastl::move(entry));
        }
        return built;
    }

    std::expected<AtlasWritten, String> WriteAtlas(TextureLibrary& library, StringView atlasName, const PackSettings& settings, const AtlasIo& io) {
        auto built = BuildAtlas(library, atlasName, settings, [&io](PoolString path) { return LoadRgbaImage(io.resolve(path.ToStringView())); });
        if (!built) {
            return std::unexpected(built.error());
        }

        const Path folder = io.assetsDir / kAtlasAssetsFolder;
        const Path target = folder / Format("{}{}", atlasName, kAtlasExtension);
        if (auto allowed = CheckReplacedPicture(library, atlasName, built->image, target, io); !allowed) {
            return std::unexpected(allowed.error());
        }
        if (const auto made = CreateDirectories(folder); !made) {
            return std::unexpected(Format("cannot create the folder {}: {}", folder.View(), made.error()));
        }
        if (auto written = ReplaceRgbaPng(target, built->image); !written) {
            return std::unexpected(written.error());
        }

        // The file is on disk: from here the library follows it
        AtlasWritten result;
        result.name = PoolString::Intern(atlasName);
        result.texturePath = AtlasTexturePath(atlasName);
        result.width = built->image.width;
        result.height = built->image.height;
        for (SpriteEntry& entry : built->entries) {
            result.changed.push_back(entry.name);
            library.AddOrUpdate(eastl::move(entry));
        }
        return result;
    }

    std::expected<AtlasUnpacked, String> UnpackAtlas(TextureLibrary& library, StringView atlasName, FunctionRef<bool(PoolString path)> fileExists) {
        const Vector<PoolString> members = AtlasMembers(library, atlasName);
        Vector<SpriteEntry> restored;
        AtlasUnpacked result;
        for (const PoolString name : members) {
            SpriteEntry entry = *library.GetSprite(name);
            if (!IsPackedSprite(entry)) {
                continue;
            }
            const SpriteSource source = *entry.atlas->source;
            if (!fileExists(source.texturePath)) {
                return std::unexpected(Format("'{}': the source {} is gone", name.ToStringView(), source.texturePath.ToStringView()));
            }
            if (std::find(result.oldTextures.begin(), result.oldTextures.end(), entry.texturePath) == result.oldTextures.end()) {
                result.oldTextures.push_back(entry.texturePath);
            }
            entry.texturePath = source.texturePath;
            entry.srcRect = source.rect;
            entry.atlas->source.reset();
            result.changed.push_back(name);
            restored.push_back(eastl::move(entry));
        }
        if (restored.empty()) {
            return std::unexpected(Format("no sprite of the atlas '{}' is packed", atlasName));
        }

        for (SpriteEntry& entry : restored) {
            library.AddOrUpdate(eastl::move(entry));
        }
        return result;
    }

}  // namespace BECore
