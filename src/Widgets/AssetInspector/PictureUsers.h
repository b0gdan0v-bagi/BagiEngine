#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class SceneNode;
    class TextureLibrary;

    /**
     * @brief Calls @p visit for each node of the tree of @p root (itself included, a parent before its children) that draws the picture @p picture
     *
     * A sprite renderer, a mesh renderer or a particle emitter draws it when its sprite id names a sprite of @p library that uses the picture
     * (`IsSpriteOfTexture`), or, without a sprite the library knows, its texture path is the picture. A disabled component draws nothing, and what a
     * material file or a UI canvas names is not looked at. Allocates nothing.
     */
    void ForEachNodeDrawingPicture(SceneNode& root, const TextureLibrary& library, PoolString picture, FunctionRef<void(SceneNode& node)> visit);

}  // namespace BECore
