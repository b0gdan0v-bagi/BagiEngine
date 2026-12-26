#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/TextureSampling.h>

namespace BECore {

    class MaterialResource;

    /// What a mesh instance looks like: the texture multiplied by the tint. No texture means a white one (Renderer3D supplies it), so the tint alone colors the mesh.
    /// A normal map, a metallic-roughness, occlusion or emissive map, an alpha cutoff, a translucency above 0 or `doubleSided` makes it a surface
    /// material, drawn by the surface shaders.
    struct Material {
        IntrusivePtr<ITexture> texture;
        Color tint{255, 255, 255, 255};       ///< sRGB bytes like every Color of the engine; the renderer converts to linear
        Rect uvRect{0.0f, 0.0f, 1.0f, 1.0f};  ///< the part of the texture the mesh shows, in UV units: the mesh's 0 to 1 maps onto it
        /// In the tangent space of the mesh's UVs, as glTF stores it; a data texture (IRenderer::CreateDataTexture), mapped by uvRect like `texture`
        IntrusivePtr<ITexture> normalMap;
        float normalScale = 1.0f;  ///< how far the normal map leans the surface; not read without one
        /// Above 0: a pixel whose texel alpha times tint alpha is below this is not drawn and the rest is opaque, whatever the tint's alpha
        float alphaCutoff = 0.0f;
        bool doubleSided = false;  ///< both sides are drawn, each lit from its own, and cast a shadow
        float metallic = 0.0f;     ///< 0 a dielectric, 1 a metal: a metal has no diffuse and reflects in its base colour
        float roughness = 1.0f;    ///< 0 a mirror, 1 fully rough: the width of the highlight
        /// Data textures, mapped by uvRect like `texture` and sampled at the mesh's first UVs. Green times `roughness` and blue times `metallic`
        /// give the surface's values; red is not read
        IntrusivePtr<ITexture> metallicRoughnessMap;
        /// Red is how much ambient light reaches the surface, 1 all of it; it dims the ambient term alone, never a light or the emission
        IntrusivePtr<ITexture> occlusionMap;
        float occlusionStrength = 1.0f;  ///< 0 ignores the occlusion map, 1 takes it whole; not read without one
        /// A colour texture (sRGB decoded on sampling) times `emissive`, alpha not read; with a black `emissive` it shows nothing
        IntrusivePtr<ITexture> emissiveMap;
        Vec3 emissive;  ///< linear light the surface gives off by itself; may exceed 1, so the bloom takes it
        /// 0 to 1: the share of the sun that passes through the surface, so that the side turned from it shows it lit from behind (a leaf); not
        /// the local lights. Above 1 is 1, not a number is 0
        float translucency = 0.0f;
        /// How each map is read past UV 0 to 1. A repeat tiles the whole texture, not the part uvRect takes of it
        SurfaceWraps wraps;
        /// The material content the renderer takes the shader, state and parameter block from, null for the fields above alone. Set by
        /// MaterialResource::Apply(); not owned, alive during Renderer3D::Render()
        const MaterialResource* asset = nullptr;
    };

}  // namespace BECore
