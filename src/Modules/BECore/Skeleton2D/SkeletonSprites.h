#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceHandle.h>
#include <BECore/Skeleton2D/SkeletonData.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>
#include <limits>

namespace BECore {

    /// What `SkeletonSpriteSet::FindSprite` answers for a sprite the data does not use or the resolver could not give
    inline constexpr uint32_t kNoSprite = std::numeric_limits<uint32_t>::max();

    /// A picture as a resolver gives it: the texture and the rectangle of it in texels (empty for the whole texture)
    struct SkeletonSource {
        ResourceHandle<ITexture> texture;  ///< empty when the sprite is unknown
        Rect source;
    };

    /// Called once per sprite name at `Bind`, never per frame
    using SkeletonSpriteResolver = FunctionRef<SkeletonSource(PoolString name)>;

    /// A resolved sprite: the texture and the corners of its rectangle as uvs over the whole texture
    struct SkeletonSprite {
        ResourceHandle<ITexture> texture;  ///< empty for a sprite that did not resolve
        Vec2 uvMin;
        Vec2 uvMax;
    };

    /// The default resolver: `TextureLibrary`'s entry of @p name and its texture through the `ResourceManager`; an empty texture when either is missing
    [[nodiscard]] SkeletonSource ResolveLibrarySprite(PoolString name);

    /**
     * @brief The sprites the attachments of one skeleton name, resolved once at `Bind` and shared by every instance of the skeleton.
     *
     * The data holds names, not paths, so the picture is found here (`Skeleton2D/CLAUDE.md`, "Drawing"). The index of a sprite is its place in
     * the first-occurrence order of the data (skins in order, entries in order) and never changes, so a rebind after the library changed
     * leaves every index right. A sprite that does not resolve is logged once at `Bind`; the attachments that name it draw nothing.
     */
    class SkeletonSpriteSet {
    public:
        explicit SkeletonSpriteSet(const SkeletonData& data);

        /// Looks every name up again; may be called again, e.g. after the `TextureLibrary` changed
        void Bind(SkeletonSpriteResolver resolver);

        /// Lets go of every texture and keeps the indices, for the clean-up of the renderer, which comes before the components die. A builder
        /// over the set draws nothing after it (`GetResolved()` is 0 and `GetBindCount()` moved); logs nothing, as every sprite would warn
        void Release();

        /// Counts the binds: a caller that keeps what `FindSprite` said redoes it when this moved (a sprite that was missing may resolve now)
        [[nodiscard]] uint32_t GetBindCount() const {
            return _bindCount;
        }

        /// The index of the sprite of @p name, or `kNoSprite` for a name the data does not use or one the resolver could not give
        [[nodiscard]] uint32_t FindSprite(PoolString name) const;

        /// @p index is one `FindSprite` gave; an empty `texture` marks a sprite that did not resolve
        [[nodiscard]] const SkeletonSprite& GetSprite(uint32_t index) const {
            return _sprites[index];
        }

        /// How many sprites the last `Bind` resolved
        [[nodiscard]] uint32_t GetResolved() const {
            return _resolved;
        }

        /// How many different sprites the data names, resolved or not; an index below it is one `GetName` and `GetSprite` take
        [[nodiscard]] uint32_t GetSpriteCount() const {
            return static_cast<uint32_t>(_names.size());
        }

        /// The name of the sprite at @p index in the library, for a message about one that did not resolve
        [[nodiscard]] PoolString GetName(uint32_t index) const {
            return _names[index];
        }

    private:
        Vector<PoolString> _names;
        UnorderedPoolMap<uint32_t> _indices;
        Vector<SkeletonSprite> _sprites;
        uint32_t _resolved = 0;
        uint32_t _bindCount = 0;
    };

}  // namespace BECore
