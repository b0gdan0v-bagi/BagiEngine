#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>

namespace BECore {

    /// What a mesh instance looks like: the texture multiplied by the tint. No texture means a white one (Renderer3D supplies it), so the tint alone colors the mesh.
    struct Material {
        IntrusivePtr<ITexture> texture;
        Color tint{255, 255, 255, 255};       ///< sRGB bytes like every Color of the engine; the renderer converts to linear
        Rect uvRect{0.0f, 0.0f, 1.0f, 1.0f};  ///< the part of the texture the mesh shows, in UV units: the mesh's 0 to 1 maps onto it
    };

}  // namespace BECore
