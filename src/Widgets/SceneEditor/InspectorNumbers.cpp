#include "InspectorNumbers.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>

namespace BECore {

    namespace {

        const TransformComponent& TransformOf(const IComponent& component) {
            return static_cast<const TransformComponent&>(component);
        }

        TransformComponent& TransformOf(IComponent& component) {
            return static_cast<TransformComponent&>(component);
        }

        const RectComponent& RectOf(const IComponent& component) {
            return static_cast<const RectComponent&>(component);
        }

        RectComponent& RectOf(IComponent& component) {
            return static_cast<RectComponent&>(component);
        }

        void SetPositionX(IComponent& component, float value) {
            TransformComponent& transform = TransformOf(component);
            transform.SetPosition2D({value, transform.GetPosition2D().y});
        }

        void SetPositionY(IComponent& component, float value) {
            TransformComponent& transform = TransformOf(component);
            transform.SetPosition2D({transform.GetPosition2D().x, value});
        }

        void SetScaleX(IComponent& component, float value) {
            TransformComponent& transform = TransformOf(component);
            transform.SetScale2D({value, transform.GetScale2D().y});
        }

        void SetScaleY(IComponent& component, float value) {
            TransformComponent& transform = TransformOf(component);
            transform.SetScale2D({transform.GetScale2D().x, value});
        }

        constexpr Array<InspectorNumber, 5> kPlanarTransformNumbers{{
            InspectorNumber{"x", [](const IComponent& component) { return TransformOf(component).GetPosition2D().x; }, SetPositionX},
            InspectorNumber{"y", [](const IComponent& component) { return TransformOf(component).GetPosition2D().y; }, SetPositionY},
            InspectorNumber{"rotation", [](const IComponent& component) { return TransformOf(component).GetRotationDegrees(); },
                            [](IComponent& component, float value) { TransformOf(component).SetRotationDegrees(value); }},
            InspectorNumber{"scaleX", [](const IComponent& component) { return TransformOf(component).GetScale2D().x; }, SetScaleX},
            InspectorNumber{"scaleY", [](const IComponent& component) { return TransformOf(component).GetScale2D().y; }, SetScaleY},
        }};

        constexpr Array<InspectorNumber, 4> kRectNumbers{{
            InspectorNumber{"width", [](const IComponent& component) { return RectOf(component).GetSize().x; },
                            [](IComponent& component, float value) { RectOf(component).SetSize({value, RectOf(component).GetSize().y}); }},
            InspectorNumber{"height", [](const IComponent& component) { return RectOf(component).GetSize().y; },
                            [](IComponent& component, float value) { RectOf(component).SetSize({RectOf(component).GetSize().x, value}); }},
            InspectorNumber{"pivotX", [](const IComponent& component) { return RectOf(component).GetPivot().x; },
                            [](IComponent& component, float value) { RectOf(component).SetPivot({value, RectOf(component).GetPivot().y}); }},
            InspectorNumber{"pivotY", [](const IComponent& component) { return RectOf(component).GetPivot().y; },
                            [](IComponent& component, float value) { RectOf(component).SetPivot({RectOf(component).GetPivot().x, value}); }},
        }};

    }  // namespace

    bool IsPlanarTransform(const TransformComponent& transform) {
        const Quat& rotation = transform.GetRotation();
        return transform.GetPosition().z == 0.0f && transform.GetScale().z == 1.0f && rotation.x == 0.0f && rotation.y == 0.0f;
    }

    Span<const InspectorNumber> InspectorNumbersOf(const IComponent& component) {
        const uint64_t type = component.GetTypeMeta().typeHash;
        if (type == RectComponent::GetStaticTypeMeta().typeHash) {
            return {kRectNumbers.data(), kRectNumbers.size()};
        }
        if (type == TransformComponent::GetStaticTypeMeta().typeHash && IsPlanarTransform(TransformOf(component))) {
            return {kPlanarTransformNumbers.data(), kPlanarTransformNumbers.size()};
        }
        return {};
    }

}  // namespace BECore
