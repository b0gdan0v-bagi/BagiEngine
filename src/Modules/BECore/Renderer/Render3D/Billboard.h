#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ITexture;

    /// A quad of a Scene3D that faces the camera: its picture is flat in the screen's plane wherever the camera stands
    struct Billboard {
        Vec3 position;                    ///< of the centre, world space
        Vec2 size{1.0f, 1.0f};            ///< width and height in world units
        float rotation = 0.0f;            ///< about the centre, degrees, clockwise on the screen
        Color color{255, 255, 255, 255};  ///< sRGB, straight alpha; multiplies the texel
        Vec2 uvOffset{0.0f, 0.0f};        ///< the part of the texture shown, in UV: where it starts
        Vec2 uvSize{1.0f, 1.0f};          ///< and its size
    };

    /// Billboards that share a texture, a blend mode and whether the scene's light falls on them. The order of groups and of billboards is not
    /// the draw order (BillboardBatches). They are drawn in the lit pass, depth-tested but not written; every group fades into the scene's fog,
    /// and none casts or receives a shadow
    struct BillboardGroup {
        Span<const Billboard> billboards{};  ///< not owned; alive and unchanged during Renderer3D::Render()
        ITexture* texture = nullptr;         ///< not owned, as `billboards`; null: white
        BlendMode blend = BlendMode::Alpha;
        bool lit = false;  ///< the scene's light falls on them (`rendering-module.md`, "Billboards"); else each shows its colour as it is
    };

}  // namespace BECore
