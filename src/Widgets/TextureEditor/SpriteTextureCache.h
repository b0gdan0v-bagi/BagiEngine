#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Resource/ResourceCache.h>
#include <BECore/Resource/ResourceHandle.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief Whether @p handle, kept for @p path, is a picture the cache has dropped: an Accept or a switch of the Generate panel (or Pack and
     * Unpack) rewrote the file and evicted the path, so the handle is the old picture and the path is to be loaded again.
     *
     * @return false for a null handle (nothing was loaded yet, which is not an evict)
     */
    [[nodiscard]] bool IsEvictedHandle(const ResourceCache& cache, PoolString path, const IResource* handle);

    /**
     * @brief Textures of the Sprite Library's list, sprite preview and atlas preview, one handle per virtual path.
     *
     * A texture is loaded once and kept until `Trim` or `Clear` lets it go; when the resource cache no longer holds it (Pack,
     * Unpack and Accept evict the paths they rewrite) the next `Get` loads the path again, so the picture is never stale. A failed
     * load is remembered, so a file that is gone logs once and not on every frame, until `ForgetFailed`.
     */
    class SpriteTextureCache {
    public:
        /// The most that pictures nobody has asked for lately stay held after `Trim`, by their `GetMemoryUsage()`
        static constexpr uint64_t kKeptUnusedBytes = 32ull * 1024 * 1024;

        /// @return The loaded texture of @p path, or null (empty path, a failed load). Valid until the next `Get`, `Trim`, `ForgetFailed` or `Clear`.
        [[nodiscard]] const ITexture* Get(PoolString path);

        /// Which load of @p path the last `Get` answered with: it moves at every load, also one that gets the address of the picture before. 0 for a path
        /// not held
        [[nodiscard]] uint64_t GetLoadStamp(PoolString path) const;

        /// Lets the paths that failed be tried again: after a change that may have made a file appear, and on Rescan
        void ForgetFailed();

        /**
         * @brief Releases the least lately asked for of the pictures not asked for since the `Trim` before, while together they are over
         * `kKeptUnusedBytes`, so the resource cache's budget can act on them. Allocates nothing.
         *
         * The owner calls it once per draw, never twice without the draw's `Get`s in between: what is on screen would count as unused.
         * A failed load stays remembered.
         */
        void Trim();

        void Clear();

    private:
        struct Slot {
            ResourceHandle<ITexture> handle;
            bool failed = false;
            uint64_t lastUse = 0;
            uint64_t loadStamp = 0;
        };

        void Load(PoolString path, Slot& slot);

        UnorderedPoolMap<Slot> _slots;
        uint64_t _uses = 0;       ///< counts the `Get`s, the order of `lastUse`
        uint64_t _loads = 0;      ///< counts the loads, never reset, so a stamp is not given twice
        uint64_t _trimmedAt = 0;  ///< `_uses` at the last `Trim`
    };

}  // namespace BECore
