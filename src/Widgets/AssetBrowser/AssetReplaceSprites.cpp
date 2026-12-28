#include "AssetReplaceSprites.h"

#include <BECore/Resource/TextureLibrary.h>
#include <EASTL/algorithm.h>
#include <Widgets/ArtGen/ArtGenAccept.h>

namespace BECore {

    namespace {

        Rect WholeOf(const ImageSize& size) {
            return Rect(0.0f, 0.0f, static_cast<float>(size.width), static_cast<float>(size.height));
        }

        /// The atlas picture the packed members of @p group are drawn from
        PoolString AtlasPictureOf(const TextureLibrary& library, PoolString group) {
            for (const PoolString member : AtlasMembers(library, group.ToStringView())) {
                if (const SpriteEntry* entry = library.GetSprite(member); IsPackedSprite(*entry)) {
                    return entry->texturePath;
                }
            }
            return {};
        }

        void RepackGroup(TextureLibrary& library, PoolString group, const AtlasIo& io, FunctionRef<bool()> save, ReplacedSprites& result) {
            const PoolString atlas = AtlasPictureOf(library, group);
            const auto stored = RepackGroupAndSave(library, group.ToStringView(), io, save);
            if (stored) {
                result.savedLibrary = result.savedLibrary || stored->saved;
                if (stored->repacked) {
                    result.atlases.push_back(stored->repacked->texturePath);
                }
                return;
            }
            if (stored.error().atlasWritten && !atlas.Empty()) {
                result.atlases.push_back(atlas);
            }
            const StringView why = stored.error().atlasWritten ? StringView("the sprite library was not saved") : StringView(stored.error().reason);
            result.warnings.push_back(Format("The atlas '{}' was not packed again: {}; Pack under TextureLibrary.xml in Files finishes it", group.ToStringView(), why));
        }

    }  // namespace

    ReplacedSprites UpdateSpritesOfReplaced(TextureLibrary& library, const ReplacedPicture& picture, const AtlasIo& io, FunctionRef<bool()> save) {
        const Rect whole = WholeOf(picture.size);
        const Optional<Rect> oldWhole = picture.oldSize ? Optional<Rect>(WholeOf(*picture.oldSize)) : std::nullopt;

        ReplacedSprites result;
        Vector<SpriteEntry> before;
        Vector<SpriteEntry> resized;
        Vector<PoolString> groups;
        Vector<PoolString> partly;
        for (const SpriteEntry& entry : library.GetAll()) {
            const bool packed = IsPackedSprite(entry);
            const PoolString source = packed ? entry.atlas->source->texturePath : entry.texturePath;
            if (source != picture.path) {
                if (packed && entry.texturePath == picture.path) {
                    result.warnings.push_back(Format("The sprite '{}' is packed into the replaced picture: Pack under TextureLibrary.xml in Files writes over it", entry.name.ToStringView()));
                }
                continue;
            }
            if (packed && eastl::find(groups.begin(), groups.end(), entry.atlas->name) == groups.end()) {
                groups.push_back(entry.atlas->name);
            }
            const Rect& rect = packed ? entry.atlas->source->rect : entry.srcRect;
            if (oldWhole == whole || rect == whole || rect.IsEmpty()) {
                continue;
            }
            if (rect != oldWhole) {
                partly.push_back(entry.name);
                continue;
            }
            before.push_back(entry);
            SpriteEntry updated = entry;
            (packed ? updated.atlas->source->rect : updated.srcRect) = whole;
            resized.push_back(eastl::move(updated));
        }
        if (!partly.empty()) {
            const String names = StringUtils::Join(partly, ", ", [](PoolString name) { return Format("'{}'", name.ToStringView()); });
            result.warnings.push_back(
                Format("The sprites {} show a part of the old picture and keep their rects: check them against the new one of {}x{}", names, picture.size.width, picture.size.height));
        }

        if (!resized.empty()) {
            for (const SpriteEntry& entry : resized) {
                library.AddOrUpdate(entry);
            }
            if (!save()) {
                for (const SpriteEntry& entry : before) {
                    library.AddOrUpdate(entry);
                }
                result.warnings.push_back(String("The sprite library was not saved: its sprites keep the old size"));
                return result;
            }
            result.savedLibrary = true;
        }
        for (const PoolString group : groups) {
            RepackGroup(library, group, io, save, result);
        }
        return result;
    }

}  // namespace BECore
