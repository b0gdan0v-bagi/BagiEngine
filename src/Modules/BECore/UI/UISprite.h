#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The texture of a sprite that a UI element draws: found by the sprite's name in the TextureLibrary, or given directly by code.
     *
     * Not reflected: the element keeps the name in a reflected field and asks Resolve() with it on every draw, so a name edited in the inspector
     * is noticed. A texture given with SetTexture() (code, tests) wins over any name.
     */
    class UISprite {
    public:
        /**
         * @brief The texture to draw, or null when there is none.
         *
         * Loads the sprite of @p name on the first call and again whenever the name changes, when the library's entry of the name names another file or
         * rect (a replaced picture, an atlas packed again, a restored library), or when the resource cache no longer holds the texture (an Accept or a
         * switch of the Generate panel rewrote the file and evicted the path). A name the library does not know, or a texture that does not load, is
         * logged once and gives null until the name or its entry changes.
         *
         * Noticing an evict costs a shared lock and a lookup per call of a loaded sprite, no allocation; a changed library costs a lookup more, once.
         * A texture given with SetTexture() is never checked.
         */
        [[nodiscard]] ITexture* Resolve(PoolString name);

        /// Gives the texture directly. @p source is the part to draw; an empty one is the whole texture
        void SetTexture(IntrusivePtr<ITexture> texture, const Rect& source = {});

        /// The part of the texture to draw: the rect of the library entry or of SetTexture(), else the whole texture. Valid after Resolve()
        [[nodiscard]] Rect GetSource() const;

        /// Where a sprite whose part of the texture is @p source draws in @p area: the largest rect of the proportions of @p source that fits, centred, so a sprite is never squashed.
        /// @p area itself for an empty @p source (the whole texture, whatever its shape)
        [[nodiscard]] static Rect FitInto(const Rect& area, const Rect& source);

    private:
        /// Whether the library changed since the last look and the entry of `_loadedName` now names another file or rect
        [[nodiscard]] bool TakeEntryMove();

        IntrusivePtr<ITexture> _texture;
        Rect _source;
        PoolString _loadedName;
        PoolString _loadedPath;         ///< the path `_texture` was loaded from; empty for none or a direct texture
        uint32_t _libraryRevision = 0;  ///< `TextureLibrary::GetRevision` at the last look at the entry
        bool _direct = false;
    };

}  // namespace BECore
