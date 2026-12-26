#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Memory/Pooled.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Renderer/BlendMode.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/EnumUtils.h>

namespace BECore {

    /// What a quad fills its node's box with. Ellipse touches the middle of each side: a circle in a square box.
    CORE_ENUM(QuadShape, uint8_t, Rectangle, Ellipse)

    /// A filled shape at the node's transform. It holds the fields; SceneDrawSystem draws it from them at draw time.
    class QuadRendererComponent : public IComponent {
        BE_CLASS(QuadRendererComponent, ICON = square, CATEGORY = render)
    public:
        BE_POOLED_SINGLE_THREAD(QuadRendererComponent)

        QuadRendererComponent() = default;
        ~QuadRendererComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        BE_REFLECT_FIELD Color _color{255, 0, 0, 255};
        BE_REFLECT_FIELD BlendMode _blend = BlendMode::Alpha;      ///< how the quad blends with what is behind it; Alpha is straight alpha
        BE_REFLECT_FIELD QuadShape _shape = QuadShape::Rectangle;  ///< picking and culling use the box whatever the shape
    };

}  // namespace BECore
