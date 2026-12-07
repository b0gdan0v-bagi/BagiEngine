#include "InspectorNumbers.h"

#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <numbers>

namespace BECore {

    namespace {

        constexpr float kRadiansPerDegree = std::numbers::pi_v<float> / 180.0f;

        /// The angles written last. One for all transforms: one number is edited at a time
        struct WrittenAngles {
            const IComponent* component = nullptr;
            Quat made;
            Vec3 degrees;
        };

        WrittenAngles& GetWrittenAngles() {
            static WrittenAngles written;
            return written;
        }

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

        Vec3 DegreesOf(const IComponent& component) {
            const Quat& rotation = TransformOf(component).GetRotation();
            const WrittenAngles& written = GetWrittenAngles();
            if (written.component == &component && written.made == rotation) {
                return written.degrees;
            }
            // The sum turns the -0 of an axis without a turn into 0, which a field would show without a sign
            return rotation.Normalized().ToEuler() * (1.0f / kRadiansPerDegree) + Vec3{};
        }

        template <float Vec3::* TAxis>
        float GetPositionAxis(const IComponent& component) {
            return TransformOf(component).GetPosition().*TAxis;
        }

        template <float Vec3::* TAxis>
        void SetPositionAxis(IComponent& component, float value) {
            Vec3 position = TransformOf(component).GetPosition();
            position.*TAxis = value;
            TransformOf(component).SetPosition(position);
        }

        template <float Vec3::* TAxis>
        float GetAngle(const IComponent& component) {
            return DegreesOf(component).*TAxis;
        }

        template <float Vec3::* TAxis>
        void SetAngle(IComponent& component, float value) {
            Vec3 degrees = DegreesOf(component);
            // The angles do not give the stored quaternion back to the bit, so the same value again writes nothing
            if (degrees.*TAxis == value) {
                return;
            }
            degrees.*TAxis = value;
            TransformComponent& transform = TransformOf(component);
            transform.SetRotation(Quat::FromEuler(degrees * kRadiansPerDegree));
            GetWrittenAngles() = {&component, transform.GetRotation(), degrees};
        }

        template <float Vec3::* TAxis>
        float GetScaleAxis(const IComponent& component) {
            return TransformOf(component).GetScale().*TAxis;
        }

        template <float Vec3::* TAxis>
        void SetScaleAxis(IComponent& component, float value) {
            Vec3 scale = TransformOf(component).GetScale();
            scale.*TAxis = value;
            TransformOf(component).SetScale(scale);
        }

        constexpr Array<InspectorNumber, 9> kSpatialTransformNumbers{{
            InspectorNumber{"x", GetPositionAxis<&Vec3::x>, SetPositionAxis<&Vec3::x>},
            InspectorNumber{"y", GetPositionAxis<&Vec3::y>, SetPositionAxis<&Vec3::y>},
            InspectorNumber{"z", GetPositionAxis<&Vec3::z>, SetPositionAxis<&Vec3::z>},
            InspectorNumber{"rotation", GetAngle<&Vec3::x>, SetAngle<&Vec3::x>, "rotationX"},
            InspectorNumber{"rotation", GetAngle<&Vec3::y>, SetAngle<&Vec3::y>, "rotationY"},
            InspectorNumber{"rotation", GetAngle<&Vec3::z>, SetAngle<&Vec3::z>, "rotationZ"},
            InspectorNumber{"scaleX", GetScaleAxis<&Vec3::x>, SetScaleAxis<&Vec3::x>},
            InspectorNumber{"scaleY", GetScaleAxis<&Vec3::y>, SetScaleAxis<&Vec3::y>},
            InspectorNumber{"scaleZ", GetScaleAxis<&Vec3::z>, SetScaleAxis<&Vec3::z>},
        }};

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

    bool HasSpatialComponent(const SceneNode& node) {
        const SceneNode::ComponentList& components = node.GetComponents();
        return eastl::any_of(components.begin(), components.end(), [](const IntrusivePtr<IComponent>& component) { return component->IsSpatial(); });
    }

    bool IsSpatialTransform(const TransformComponent& transform) {
        const SceneNode* const node = transform.TryGetNode();
        return !IsPlanarTransform(transform) || (node != nullptr && HasSpatialComponent(*node));
    }

    Span<const InspectorNumber> InspectorNumbersOf(const IComponent& component, bool keepSpatial) {
        const uint64_t type = component.GetTypeMeta().typeHash;
        if (type == RectComponent::GetStaticTypeMeta().typeHash) {
            return {kRectNumbers.data(), kRectNumbers.size()};
        }
        if (type != TransformComponent::GetStaticTypeMeta().typeHash) {
            return {};
        }
        if (keepSpatial || IsSpatialTransform(TransformOf(component))) {
            return {kSpatialTransformNumbers.data(), kSpatialTransformNumbers.size()};
        }
        return {kPlanarTransformNumbers.data(), kPlanarTransformNumbers.size()};
    }

}  // namespace BECore
