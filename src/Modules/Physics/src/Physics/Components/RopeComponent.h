#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Physics/PhysicsVec3.h>
#include <cstdint>

namespace BECore {

    class PhysicsWorld3D;

    CORE_ENUM(RopeEnd, uint8_t, Start, End)

    /**
     * @brief What holds one end of a rope
     *
     * `node` is a node path from the scene root (`Scene/SceneNodePath.h`); an empty one leaves the end free. With `joint`, a node of the model that
     * the ModelRendererComponent of `node` shows, the end is held by that node of the model's pose in place of the node itself. `offset` is a point
     * of what holds, in its space and scaled as the `offset` of a collider. A clamped end leaves its pin along the -Y of what holds, turned by
     * `rotation`.
     */
    struct RopePin {
        BE_CLASS(RopePin)

        BE_REFLECT_FIELD String node;
        BE_REFLECT_FIELD PoolString joint;
        BE_REFLECT_FIELD PhysicsVec3 offset;
        BE_REFLECT_FIELD Quat rotation;
        BE_REFLECT_FIELD bool clamp = false;

        [[nodiscard]] bool operator==(const RopePin&) const = default;
    };

    /**
     * @brief A rope of the 3D physics world of the scene: a chain of particles between two pins (`Physics/Jolt/Rope/CLAUDE.md`)
     *
     * It is laid at the first step of the world and after a change of `segments`, `length` or which ends are pinned; other writes reach the rope as
     * it hangs, and an end whose pin was written goes to the new place in `switchSeconds` of the world's steps. `length` and `radius` are in scene units, a `length` of 0 being the distance between
     * the two pins when the rope is laid. `stiffness` goes from 0 (limp) to 1, `damping` is the share of its speed a particle loses in a second and `friction` that against what the rope lies on,
     * which `collidesWith` names by the collision layers, all of them when it is empty. The flag of IComponent::IsEnabled() takes the rope away, and it is laid anew when switched on.
     *
     * `joints` names nodes of the model on the component's own node, from `start` to `end`, for a rope that is seen: it has a particle per joint in
     * place of `segments`, its segments are as long as at the rest pose (shared out to make up `length` when that is not 0), and each frame the
     * joints take the rope. A clamped end then turns its joint as the pin is turned, and leaves it the way the chain does at rest.
     */
    class RopeComponent : public IComponent {
        BE_CLASS(RopeComponent, ICON = spline, CATEGORY = physics)
    public:
        RopeComponent() = default;
        ~RopeComponent() override = default;

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        /// In a 3D scene: the rope is in the world, so an origin shift moves its node whatever box is on it
        bool IsSpatial() const override;
        bool HasOnDraw() const override {
            return false;
        }

        BE_CPP_ONLY("a script reads the field start") [[nodiscard]] const RopePin& GetStart() const {
            return _start;
        }
        BE_CPP_ONLY("a script writes the field start") void SetStart(const RopePin& pin);
        BE_CPP_ONLY("a script reads the field end") [[nodiscard]] const RopePin& GetEnd() const {
            return _end;
        }
        BE_CPP_ONLY("a script writes the field end") void SetEnd(const RopePin& pin);
        /**
         * @brief Writes the pin of @p end and hands the end over in @p blendSeconds in place of `switchSeconds`: it goes from where it is to where
         * @p pin holds, 0 being at once
         *
         * Freeing an end or pinning a free one is no handover: the rope is laid anew.
         */
        BE_FUNCTION void SetPin(RopeEnd end, const RopePin& pin, float blendSeconds);
        BE_CPP_ONLY("a script reads the field switchSeconds") [[nodiscard]] float GetSwitchSeconds() const {
            return _switchSeconds;
        }
        BE_CPP_ONLY("a script writes the field switchSeconds") void SetSwitchSeconds(float seconds);

        BE_CPP_ONLY("a script reads the field segments") [[nodiscard]] int32_t GetSegments() const {
            return _segments;
        }
        BE_CPP_ONLY("a script writes the field segments") void SetSegments(int32_t segments);
        BE_CPP_ONLY("a script reads the field length") [[nodiscard]] float GetLength() const {
            return _length;
        }
        BE_CPP_ONLY("a script writes the field length") void SetLength(float length);
        BE_CPP_ONLY("a script reads the field radius") [[nodiscard]] float GetRadius() const {
            return _radius;
        }
        BE_CPP_ONLY("a script writes the field radius") void SetRadius(float radius);
        BE_CPP_ONLY("a script reads the field stiffness") [[nodiscard]] float GetStiffness() const {
            return _stiffness;
        }
        BE_CPP_ONLY("a script writes the field stiffness") void SetStiffness(float stiffness);
        BE_CPP_ONLY("a script reads the field damping") [[nodiscard]] float GetDamping() const {
            return _damping;
        }
        BE_CPP_ONLY("a script writes the field damping") void SetDamping(float damping);
        BE_CPP_ONLY("a script reads the field friction") [[nodiscard]] float GetFriction() const {
            return _friction;
        }
        BE_CPP_ONLY("a script writes the field friction") void SetFriction(float friction);
        BE_CPP_ONLY("engine: the rope step reads the layers") [[nodiscard]] const Vector<PoolString>& GetCollidesWith() const {
            return _collidesWith;
        }
        BE_CPP_ONLY("tools and tests: code that sets the layers of a rope") void SetCollidesWith(const Vector<PoolString>& layers);

        BE_CPP_ONLY("engine: the rope step reads the joints") [[nodiscard]] const Vector<PoolString>& GetJoints() const {
            return _joints;
        }
        BE_CPP_ONLY("tools and tests: code that sets the joints of a rope") void SetJoints(const Vector<PoolString>& joints);

        /// The places of the particles from the start to the end, in scene units; empty while there is no rope. Valid until the next step
        BE_CPP_ONLY("a call carries no Span") [[nodiscard]] Span<const Vec3> GetParticles() const;

    protected:
        void OnEnabledChanged() override;

    private:
        template <typename Record, bool kIn3D>
        friend class PhysicsRecords;

        BE_REFLECT_FIELD RopePin _start;
        BE_REFLECT_FIELD RopePin _end;
        BE_REFLECT_FIELD float _switchSeconds = 0.25f;
        BE_REFLECT_FIELD int32_t _segments = 16;
        BE_REFLECT_FIELD float _length = 0.0f;
        BE_REFLECT_FIELD float _radius = 0.02f;
        BE_REFLECT_FIELD float _stiffness = 0.0f;
        BE_REFLECT_FIELD float _damping = 1.0f;
        BE_REFLECT_FIELD float _friction = 0.5f;
        BE_REFLECT_FIELD Vector<PoolString> _collidesWith;
        BE_REFLECT_FIELD Vector<PoolString> _joints;
        PhysicsWorld3D* _world3D = nullptr;
        uint32_t _physicsRecord3D = 0;  // its record in _world3D
    };

}  // namespace BECore
