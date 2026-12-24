#include "AssetListing.h"

#include <BECore/File/Path.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/sort.h>
#include <Generated/AssetListing.gen.hpp>
#include <Widgets/AssetBrowser/AssetCatalog.h>

namespace BECore {

    namespace {

        using AssetKinds = EnumUtils<AssetKind>;

        String KindNames() {
            String names;
            for (const StringView name : AssetKinds::Names()) {
                if (name == AssetKinds::ToString(AssetKind::None)) {
                    continue;
                }
                if (!names.empty()) {
                    names.append(", ");
                }
                names.append(name.data(), name.size());
            }
            return names;
        }

        /// The kind the query names, none when it names none; the sentence of what is allowed for a name that is no kind
        std::expected<Optional<AssetKind>, String> ReadKind(StringView text) {
            if (text.empty()) {
                return Optional<AssetKind>{};
            }
            for (const AssetKind kind : AssetKinds::Values()) {
                if (kind != AssetKind::None && AsciiText::EqualsIgnoreCase(AssetKinds::ToString(kind), text)) {
                    return Optional<AssetKind>{kind};
                }
            }
            return std::unexpected(Format("unknown kind '{}': one of {}", text, KindNames()));
        }

        std::expected<uint32_t, String> ReadLimit(const Optional<int64_t>& limit) {
            if (!limit) {
                return kDefaultListedAssets;
            }
            if (*limit < 1 || *limit > kMaxListedAssets) {
                return std::unexpected(Format("limit must be 1 to {}, got {}", kMaxListedAssets, *limit));
            }
            return static_cast<uint32_t>(*limit);
        }

        /// The folder as the catalog spells it: no trailing slash
        StringView WithoutTrailingSlash(StringView folder) {
            while (!folder.empty() && folder.back() == '/') {
                folder.remove_suffix(1);
            }
            return folder;
        }

    }  // namespace

    std::expected<AssetListAnswer, String> ListAssets(const FileSystem& fileSystem, const TextureLibrary* library, const AssetListQuery& query) {
        const std::expected<Optional<AssetKind>, String> kind = ReadKind(query.kind);
        if (!kind) {
            return std::unexpected(kind.error());
        }
        const std::expected<uint32_t, String> limit = ReadLimit(query.limit);
        if (!limit) {
            return std::unexpected(limit.error());
        }

        AssetCatalog catalog;
        catalog.Rebuild(fileSystem);
        const StringView folder = WithoutTrailingSlash(query.folder);

        Vector<const AssetFile*> matches;
        for (const AssetFile& file : catalog.GetFiles()) {
            const StringView path = file.path.ToStringView();
            if (*kind && file.kind != **kind) {
                continue;
            }
            if (!folder.empty() && !PathIsUnder(path, folder)) {
                continue;
            }
            if (!AsciiText::ContainsIgnoreCase(PathFilename(path), query.name)) {
                continue;
            }
            matches.push_back(&file);
        }
        eastl::sort(matches.begin(), matches.end(), [](const AssetFile* left, const AssetFile* right) { return left->path.ToStringView() < right->path.ToStringView(); });

        AssetListAnswer answer;
        answer.total = static_cast<uint32_t>(matches.size());
        answer.truncated = matches.size() > *limit;
        const size_t rows = eastl::min<size_t>(matches.size(), *limit);
        answer.assets.reserve(rows);
        for (size_t i = 0; i < rows; ++i) {
            const AssetFile& file = *matches[i];
            AssetListItem item;
            item.kind = file.kind;
            item.path = TextView(file.path.ToStringView());
            if (library != nullptr && file.kind == AssetKind::Texture) {
                ArenaVector<TextView> sprites;
                for (const SpriteEntry& sprite : library->GetAll()) {
                    if (sprite.texturePath == file.path) {
                        sprites.push_back(TextView(sprite.name.ToStringView()));
                    }
                }
                item.sprites = eastl::move(sprites);
            }
            answer.assets.push_back(eastl::move(item));
        }
        return answer;
    }

}  // namespace BECore
