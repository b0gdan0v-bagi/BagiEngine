#include "PhysicsRopes3D.h"

#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Below this a vector has no direction to go by
        constexpr float kMinDirection = 1.0e-3f;

        constexpr Array<StringView, 2> kPinFields{"start", "end"};

        /// Where a point @p offset of @p node, in its space and in scene units, stands in the scene, and the turn of the node; empty where a scale of
        /// the node or above it is not even and positive
        Optional<BodyPose3D> ComposePoint(const SceneNode& node, const JPH::Vec3& offset) {
            const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
            const Optional<float> scale = FindEvenScale3D(node);
            if (!above || !scale) {
                return {};
            }
            const TransformComponent* const transform = node.FindTransform();
            BodyPose3D pose = transform != nullptr ? ComposePose3D(ReadBodyInputs3D(*transform, *above)) : BodyPose3D{above->position, above->rotation};
            pose.position += pose.rotation * offset * (above->scale * *scale);
            return pose;
        }

        [[nodiscard]] bool IsInReach(const JPH::Vec3& metres) {
            // Written so that a number that is not one fails the test
            return std::abs(metres.GetX()) <= PhysicsLimits::kMaxMetres && std::abs(metres.GetY()) <= PhysicsLimits::kMaxMetres && std::abs(metres.GetZ()) <= PhysicsLimits::kMaxMetres;
        }

        /// The direction a chain goes from @p from to @p to when its length is more than the straight line: sideways, the way it sags
        JPH::Vec3 SagDirection(const JPH::Vec3& from, const JPH::Vec3& to, const JPH::Vec3& down) {
            const JPH::Vec3 chord = to - from;
            const float length = chord.Length();
            if (length < kMinDirection) {
                return down;
            }
            const JPH::Vec3 along = chord / length;
            for (const JPH::Vec3& towards : {down, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisZ()}) {
                const JPH::Vec3 side = towards - along * towards.Dot(along);
                const float sideLength = side.Length();
                if (sideLength > kMinDirection) {
                    return side / sideLength;
                }
            }
            return down;
        }

        /// Lays the solver of @p record: between two pins straight, or bent in the middle to take its length, else hanging from the pinned end, or
        /// from @p origin when both are free
        void Lay(PhysicsRopeRecord3D& record, const Array<Optional<PhysicsRopeHold3D>, 2>& holds, const JPH::Vec3& origin, const JPH::Vec3& down) {
            const uint32_t segments = record.values.segments;
            const float length = record.restLength;
            Vector<JPH::Vec3> points;
            points.reserve(segments + 1);
            JPH::Vec3 from = holds[0] ? holds[0]->position : origin;
            JPH::Vec3 to = holds[1] ? holds[1]->position : from + down * length;
            if (!holds[0] && holds[1]) {
                from = to + down * length;
            }
            const float chord = (to - from).Length();
            const float half = 0.5f * length;
            const float depth = holds[0] && holds[1] && chord < length ? std::sqrt(half * half - 0.25f * chord * chord) : 0.0f;
            const JPH::Vec3 middle = (from + to) * 0.5f + SagDirection(from, to, down) * depth;
            for (uint32_t i = 0; i <= segments; ++i) {
                const float share = static_cast<float>(i) / static_cast<float>(segments);
                if (depth == 0.0f) {
                    points.push_back(from + (to - from) * share);
                } else if (share <= 0.5f) {
                    points.push_back(from + (middle - from) * (2.0f * share));
                } else {
                    points.push_back(middle + (to - middle) * (2.0f * share - 1.0f));
                }
            }
            const Vector<float> restLengths(segments, length / static_cast<float>(segments));
            record.solver.Lay({points.data(), points.size()}, {restLengths.data(), restLengths.size()});
            record.laid = true;
        }

        void StepRope(PhysicsWorld3DState& state, SceneNode& root, PhysicsRopeRecord3D& record, float deltaTime) {
            const RopeComponent& component = *record.component;
            const float unitsPerMeter = state.built.unitsPerMeter;
            if (record.stale) {
                record.stale = false;
                ComponentProblems problems;
                record.values = CheckRopeValues3D(component, unitsPerMeter, problems);
                LogPhysicsProblems(component, problems);
            }
            const PhysicsRopeValues3D& values = record.values;

            const Array<const RopePin*, 2> pins{&component.GetStart(), &component.GetEnd()};
            const Array<bool, 2> pinned{!pins[0]->node.empty(), !pins[1]->node.empty()};
            Array<Optional<PhysicsRopeHold3D>, 2> holds;
            PhysicsRopeRefusal refusal = PhysicsRopeRefusal::None;
            for (size_t end = 0; end < 2; ++end) {
                if (!pinned[end]) {
                    continue;
                }
                const std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> hold = ResolveRopePin3D(root, *pins[end], end, unitsPerMeter, state.pathSegment);
                if (hold) {
                    holds[end] = *hold;
                } else {
                    refusal = hold.error();
                }
            }

            if (record.laid) {
                bool anew = record.laidSegments != values.segments || record.laidLength != values.length || record.pinned != pinned;
                for (size_t end = 0; end < 2; ++end) {
                    // A pin that jumped farther than the rope reaches would whip it across the scene
                    anew = anew || (holds[end] && (holds[end]->position - record.held[end]).Length() > record.restLength);
                }
                if (anew) {
                    UnlayPhysicsRope3D(record);
                }
            }

            if (!record.laid && refusal == PhysicsRopeRefusal::None) {
                float length = values.length;
                if (length == 0.0f && holds[0] && holds[1]) {
                    length = (holds[1]->position - holds[0]->position).Length();
                }
                if (length < PhysicsLimits::kMinRopeMetres) {
                    refusal = PhysicsRopeRefusal::NoLength;
                }
                record.restLength = length;
            }

            if (refusal != record.refused && refusal != PhysicsRopeRefusal::None) {
                LOG_ERROR("Physics: the rope of the node '{}': {}", PhysicsNodePath(component.GetNode()), DescribeRopeRefusal3D(refusal));
            }
            record.refused = refusal;

            const JPH::Vec3 gravity = ToJolt(state.built.gravity);
            if (!record.laid) {
                if (refusal != PhysicsRopeRefusal::None) {
                    return;
                }
                const Optional<BodyPose3D> origin = ComposePoint(component.GetNode(), JPH::Vec3::sZero());
                const JPH::Vec3 place = origin ? origin->position / unitsPerMeter : JPH::Vec3::sZero();
                Lay(record, holds, IsInReach(place) ? place : JPH::Vec3::sZero(), gravity.NormalizedOr(-JPH::Vec3::sAxisY()));
                record.laidSegments = values.segments;
                record.laidLength = values.length;
                record.pinned = pinned;
            }

            const uint32_t last = values.segments;
            for (size_t end = 0; end < 2; ++end) {
                if (!holds[end]) {
                    continue;
                }
                record.held[end] = holds[end]->position;
                Optional<JPH::Vec3> axis;
                if (pins[end]->clamp) {
                    axis = holds[end]->axis;
                }
                record.solver.HoldEnd(end == 0 ? 0 : last, holds[end]->position, axis);
            }

            const RopeStep3D step{gravity, deltaTime, values.stiffness, values.damping, values.friction};
            // A sphere of no size would meet nothing
            const float radius = eastl::max(values.radius, PhysicsLimits::kMinShapeMetres);
            const Vector<PoolString>& layers = component.GetCollidesWith();
            state.ropeObstacles.Gather(state, record.solver.GetReach(step, radius), {layers.data(), layers.size()});
            record.solver.Step(step, [&state, radius](const JPH::Vec3& point) { return state.ropeObstacles.PushOut(point, radius); });
            state.ropeObstacles.Clear();

            const Span<const JPH::Vec3> positions = record.solver.GetPositions();
            record.particles.resize(positions.size());
            for (size_t i = 0; i < positions.size(); ++i) {
                record.particles[i] = ToVec3(positions[i] * unitsPerMeter);
            }
        }

    }  // namespace

    std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> ResolveRopePin3D(SceneNode& root, const RopePin& pin, size_t end, float unitsPerMeter, String& segmentBuffer) {
        const auto found = FindSceneNodeByPath(root, pin.node, segmentBuffer);
        if (!found || *found == nullptr) {
            return std::unexpected(end == 0 ? PhysicsRopeRefusal::NoStartNode : PhysicsRopeRefusal::NoEndNode);
        }
        const Optional<BodyPose3D> pose = ComposePoint(**found, ToJolt(pin.offset));
        const PhysicsRopeRefusal bad = end == 0 ? PhysicsRopeRefusal::BadStartPin : PhysicsRopeRefusal::BadEndPin;
        if (!pose || !IsInReach(pose->position / unitsPerMeter)) {
            return std::unexpected(bad);
        }
        const JPH::Quat rotation = (pose->rotation * ToJoltRotation(pin.rotation)).Normalized();
        return PhysicsRopeHold3D{pose->position / unitsPerMeter, rotation * -JPH::Vec3::sAxisY()};
    }

    void StepPhysicsRopes3D(PhysicsWorld3DState& state, Scene& scene, float deltaTime) {
        if (state.ropes.GetAll().empty()) {
            return;
        }
        BE_PROFILE_SCOPE("StepPhysicsRopes3D");
        for (PhysicsRopeRecord3D& record : state.ropes.GetAll()) {
            if (record.component != nullptr && record.component->IsEnabled()) {
                StepRope(state, scene.GetRootNode(), record, deltaTime);
            }
        }
    }

    void UnlayPhysicsRope3D(PhysicsRopeRecord3D& record) {
        record.laid = false;
        record.particles.clear();
    }

    void CheckRopePins3D(const RopeComponent& component, Scene* scene, const PhysicsRopeValues3D& values, float unitsPerMeter, ComponentProblems& problems) {
        const Array<const RopePin*, 2> pins{&component.GetStart(), &component.GetEnd()};
        Array<Optional<PhysicsRopeHold3D>, 2> holds;
        String segmentBuffer;
        for (size_t end = 0; end < 2; ++end) {
            if (pins[end]->node.empty() || scene == nullptr) {
                continue;
            }
            const std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> hold = ResolveRopePin3D(scene->GetRootNode(), *pins[end], end, unitsPerMeter, segmentBuffer);
            if (hold) {
                holds[end] = *hold;
            } else {
                problems.Add(ContentSeverity::Error, kPinFields[end], DescribeRopeRefusal3D(hold.error()));
            }
        }
        const bool bothPinned = !pins[0]->node.empty() && !pins[1]->node.empty();
        const bool together = holds[0] && holds[1] && (holds[1]->position - holds[0]->position).Length() < PhysicsLimits::kMinRopeMetres;
        if (values.length < PhysicsLimits::kMinRopeMetres && (values.length > 0.0f || !bothPinned || together)) {
            problems.Add(ContentSeverity::Error, "length", DescribeRopeRefusal3D(PhysicsRopeRefusal::NoLength));
        }
    }

    String DescribeRopeRefusal3D(PhysicsRopeRefusal refusal) {
        const auto noNode = [](StringView field) { return Format("'{}.node' names no node: it is a path from the scene root", field); };
        const auto badPin = [](StringView field) {
            return Format("'{}' is no place: a scale of its node or above it is not even and positive, or it is farther than {} m from the origin or not a number", field, PhysicsLimits::kMaxMetres);
        };
        switch (refusal) {
            case PhysicsRopeRefusal::None:
                break;
            case PhysicsRopeRefusal::TwoDimensional:
                return "the scene is simulated in 2D, which has no rope";
            case PhysicsRopeRefusal::NoStartNode:
                return noNode(kPinFields[0]);
            case PhysicsRopeRefusal::NoEndNode:
                return noNode(kPinFields[1]);
            case PhysicsRopeRefusal::BadStartPin:
                return badPin(kPinFields[0]);
            case PhysicsRopeRefusal::BadEndPin:
                return badPin(kPinFields[1]);
            case PhysicsRopeRefusal::NoLength:
                return Format("there is no length of {} m or more to lay: a 'length' of 0 is the distance between two pins apart, so it needs both ends pinned", PhysicsLimits::kMinRopeMetres);
        }
        return {};
    }

}  // namespace BECore
