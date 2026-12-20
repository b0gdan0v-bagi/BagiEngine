#include "PhysicsRopes3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
// clang-format on
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Below this a vector has no direction to go by
        constexpr float kMinDirection = 1.0e-3f;

        constexpr Array<StringView, 2> kPinFields{"start", "end"};

        /// The node of the model of @p renderer named @p name, from @p cache while it still says so
        Optional<uint32_t> FindJoint(const ModelRendererComponent& renderer, PoolString name, PhysicsRopeJoint3D& cache) {
            if (!renderer.GetModel()) {
                return {};
            }
            const ModelData& model = renderer.GetModel()->GetData();
            if (cache.loadCount != renderer.GetLoadCount() || cache.node >= model.nodes.size() || model.nodes[cache.node].name != name) {
                const Optional<uint32_t> found = FindNode(model, name);
                if (!found) {
                    return {};
                }
                cache = {renderer.GetLoadCount(), *found};
            }
            return cache.node;
        }

        /// The end of a hanging rope starts from where it is towards @p pin
        void SwitchEnd(PhysicsRopeRecord3D& record, size_t index, const RopePin& pin, float switchSeconds) {
            PhysicsRopeEnd3D& end = record.ends[index];
            const Span<const JPH::Vec3> positions = record.solver.GetPositions();
            const size_t first = index == 0 ? 0 : positions.size() - 1;
            const size_t next = index == 0 ? 1 : positions.size() - 2;
            // The turn starts from the way the chain leaves the end now, so that the clamp of the new pin does not snap it over
            const JPH::Vec3 leaving = end.held.rotation * end.leaving;
            const JPH::Vec3 towards = (positions[next] - positions[first]).NormalizedOr(leaving);
            end.from = {end.held.position, (JPH::Quat::sFromTo(leaving, towards) * end.held.rotation).Normalized()};
            end.seconds = end.asked.value_or(switchSeconds);
            end.elapsed = 0.0f;
            end.pin = pin;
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

        /// The length of the chain of @p skin as the model lies at rest, in the units of the model
        [[nodiscard]] float MeasureSkin(const PhysicsRopeSkin3D& skin) {
            float length = 0.0f;
            for (size_t i = 1; i < skin.restPositions.size(); ++i) {
                length += (skin.restPositions[i] - skin.restPositions[i - 1]).Length();
            }
            return length;
        }

        /// Between two pins straight, or bent in the middle to take @p length, else hanging from the pinned end, or from @p origin when both are free
        void ShapeHanging(PhysicsRopeChain3D& chain, uint32_t segments, float length, const Array<Optional<PhysicsRopeHold3D>, 2>& holds, const JPH::Vec3& origin, const JPH::Vec3& down) {
            JPH::Vec3 from = holds[0] ? holds[0]->position : origin;
            JPH::Vec3 to = holds[1] ? holds[1]->position : from + down * length;
            if (!holds[0] && holds[1]) {
                from = to + down * length;
            }
            const float chord = (to - from).Length();
            const float half = 0.5f * length;
            const float depth = holds[0] && holds[1] && chord < length ? std::sqrt(half * half - 0.25f * chord * chord) : 0.0f;
            const JPH::Vec3 middle = (from + to) * 0.5f + SagDirection(from, to, down) * depth;
            chain.points.clear();
            for (uint32_t i = 0; i <= segments; ++i) {
                const float share = static_cast<float>(i) / static_cast<float>(segments);
                if (depth == 0.0f) {
                    chain.points.push_back(from + (to - from) * share);
                } else if (share <= 0.5f) {
                    chain.points.push_back(from + (middle - from) * (2.0f * share));
                } else {
                    chain.points.push_back(middle + (to - middle) * (2.0f * share - 1.0f));
                }
            }
            chain.restLengths.assign(segments, length / static_cast<float>(segments));
        }

        /// The joints of @p skin as they lie at rest under @p frame, moved onto the pins: by the one pin, or by each at its end and by shares of
        /// both between
        void ShapeSkinned(PhysicsRopeChain3D& chain, const PhysicsRopeSkin3D& skin, float length, const Array<Optional<PhysicsRopeHold3D>, 2>& holds, const PhysicsFrame3D& frame,
                          float unitsPerMeter) {
            const size_t count = skin.restPositions.size();
            const float stretch = length / MeasureSkin(skin);
            chain.points.resize(count);
            chain.restLengths.resize(count - 1);
            for (size_t i = 0; i < count; ++i) {
                chain.points[i] = frame.Apply(skin.restPositions[i]) / unitsPerMeter;
            }
            for (size_t i = 0; i + 1 < count; ++i) {
                chain.restLengths[i] = (skin.restPositions[i + 1] - skin.restPositions[i]).Length() * stretch;
            }
            Array<Optional<JPH::Vec3>, 2> shifts;
            if (holds[0]) {
                shifts[0] = holds[0]->position - chain.points.front();
            }
            if (holds[1]) {
                shifts[1] = holds[1]->position - chain.points.back();
            }
            const JPH::Vec3 first = shifts[0].value_or(shifts[1].value_or(JPH::Vec3::sZero()));
            const JPH::Vec3 last = shifts[1].value_or(first);
            for (size_t i = 0; i < count; ++i) {
                const float along = static_cast<float>(i) / static_cast<float>(count - 1);
                chain.points[i] += first * (1.0f - along) + last * along;
            }
        }

        /// The length a laying gives the rope of @p component, in metres, its joints bound into @p skin where it names some; @p own is the frame of
        /// its node
        std::expected<float, PhysicsRopeRefusal> MeasureRope(const RopeComponent& component, const PhysicsRopeValues3D& values, const Array<Optional<PhysicsRopeHold3D>, 2>& holds,
                                                             const Optional<PhysicsFrame3D>& own, float unitsPerMeter, PhysicsRopeSkin3D& skin, PhysicsRopeSkinScratch3D& scratch) {
            const Vector<PoolString>& joints = component.GetJoints();
            float length = values.length;
            if (!joints.empty()) {
                if (!own || !IsInReach(own->position / unitsPerMeter) || !BindRopeSkin3D(component.GetNode(), {joints.data(), joints.size()}, skin, scratch)) {
                    return std::unexpected(PhysicsRopeRefusal::BadJoints);
                }
                if (length == 0.0f) {
                    length = MeasureSkin(skin) * own->scale / unitsPerMeter;
                }
            } else if (length == 0.0f && holds[0] && holds[1]) {
                length = (holds[1]->position - holds[0]->position).Length();
            }
            if (length < PhysicsLimits::kMinRopeMetres) {
                return std::unexpected(PhysicsRopeRefusal::NoLength);
            }
            return length;
        }

        /// The chain a laying of @p component starts as, after MeasureRope() gave @p length and filled @p skin
        void ShapeRope(PhysicsRopeChain3D& chain, const RopeComponent& component, uint32_t segments, float length, const Array<Optional<PhysicsRopeHold3D>, 2>& holds,
                       const Optional<PhysicsFrame3D>& own, const PhysicsRopeSkin3D& skin, float unitsPerMeter, const JPH::Vec3& gravity) {
            if (!component.GetJoints().empty()) {
                ShapeSkinned(chain, skin, length, holds, *own, unitsPerMeter);
                return;
            }
            const JPH::Vec3 place = own ? own->position / unitsPerMeter : JPH::Vec3::sZero();
            ShapeHanging(chain, segments, length, holds, IsInReach(place) ? place : JPH::Vec3::sZero(), gravity.NormalizedOr(-JPH::Vec3::sAxisY()));
        }

        /// Puts the solver of @p record on @p chain, shaped for its component
        void Lay(PhysicsRopeRecord3D& record, const PhysicsRopeChain3D& chain) {
            record.solver.Lay({chain.points.data(), chain.points.size()}, {chain.restLengths.data(), chain.restLengths.size()});
            record.laid = true;
            if (record.component->GetJoints().empty()) {
                record.skin.joints.clear();
                for (PhysicsRopeEnd3D& end : record.ends) {
                    end.leaving = -JPH::Vec3::sAxisY();
                }
                return;
            }
            const PhysicsRopeSkin3D& skin = record.skin;
            const size_t count = skin.restPositions.size();
            record.ends[0].leaving = skin.restRotations.front().Conjugated() * (skin.restPositions[1] - skin.restPositions[0]).Normalized();
            record.ends[1].leaving = skin.restRotations.back().Conjugated() * (skin.restPositions[count - 2] - skin.restPositions[count - 1]).Normalized();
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
                const std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> hold = ResolveRopePin3D(root, *pins[end], end, unitsPerMeter, record.ends[end].joint, state.pathSegment);
                if (hold) {
                    holds[end] = *hold;
                } else {
                    refusal = hold.error();
                }
            }

            const Vector<PoolString>& joints = component.GetJoints();
            if (record.laid) {
                bool anew = record.laidLength != values.length || record.pinned != pinned || record.skin.joints != joints;
                if (joints.empty()) {
                    anew = anew || record.laidSegments != values.segments;
                } else {
                    const IntrusivePtr<ModelRendererComponent> renderer = component.GetNode().GetComponent<ModelRendererComponent>();
                    anew = anew || !renderer || renderer->GetLoadCount() != record.skin.loadCount;
                }
                if (anew) {
                    UnlayPhysicsRope3D(record);
                }
            }
            // Where the ends are held in this step: what the pins name, or on the way there after a switch
            Array<Optional<PhysicsRopeHold3D>, 2> places = holds;
            if (record.laid) {
                bool jumped = false;
                for (size_t end = 0; end < 2; ++end) {
                    if (!pinned[end]) {
                        continue;
                    }
                    PhysicsRopeEnd3D& ropeEnd = record.ends[end];
                    if (ropeEnd.pin != *pins[end]) {
                        SwitchEnd(record, end, *pins[end], values.switchSeconds);
                    }
                    if (holds[end]) {
                        ropeEnd.elapsed = eastl::min(ropeEnd.elapsed + deltaTime, ropeEnd.seconds);
                        places[end] = BlendRopeHold3D(ropeEnd, *holds[end]);
                        // A pin that jumped farther than the rope reaches would whip it across the scene
                        jumped = jumped || (places[end]->position - ropeEnd.held.position).Length() > record.restLength;
                    }
                }
                if (jumped) {
                    UnlayPhysicsRope3D(record);
                    places = holds;
                }
            }

            // Of the node of the rope: needed to lay one, and a skinned one has no shape without it
            Optional<PhysicsFrame3D> own;
            if (!record.laid && refusal == PhysicsRopeRefusal::None) {
                own = ComposeRopeFrame3D(component.GetNode());
                const auto length = MeasureRope(component, values, holds, own, unitsPerMeter, record.skin, state.ropeSkinScratch);
                if (length) {
                    record.restLength = *length;
                } else {
                    refusal = length.error();
                }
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
                PhysicsRopeChain3D chain;
                ShapeRope(chain, component, values.segments, record.restLength, places, own, record.skin, unitsPerMeter, gravity);
                Lay(record, chain);
                record.laidSegments = values.segments;
                record.laidLength = values.length;
                record.pinned = pinned;
                for (size_t end = 0; end < 2; ++end) {
                    record.ends[end].pin = *pins[end];
                    record.ends[end].seconds = 0.0f;
                    record.ends[end].elapsed = 0.0f;
                }
            }

            const uint32_t last = static_cast<uint32_t>(record.solver.GetPositions().size()) - 1;
            for (size_t end = 0; end < 2; ++end) {
                record.ends[end].asked.reset();
                if (!places[end]) {
                    continue;
                }
                record.ends[end].held = *places[end];
                Optional<JPH::Vec3> axis;
                if (pins[end]->clamp) {
                    axis = places[end]->rotation * record.ends[end].leaving;
                }
                record.solver.HoldEnd(end == 0 ? 0 : last, places[end]->position, axis);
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

    Optional<PhysicsFrame3D> ComposeRopeFrame3D(const SceneNode& node) {
        const Optional<PhysicsFrame3D> above = ComposeAbove3D(node);
        const Optional<float> scale = FindEvenScale3D(node);
        if (!above || !scale) {
            return {};
        }
        const TransformComponent* const transform = node.FindTransform();
        const BodyPose3D pose = transform != nullptr ? ComposePose3D(ReadBodyInputs3D(*transform, *above)) : BodyPose3D{above->position, above->rotation};
        return PhysicsFrame3D{pose.position, pose.rotation, above->scale * *scale};
    }

    JPH::Quat FindRopeTurn3D(const Mat4& matrix) {
        const auto column = [&matrix](size_t index) { return JPH::Vec4(matrix(0, index), matrix(1, index), matrix(2, index), 0.0f); };
        const JPH::Mat44 basis(column(0), column(1), column(2), JPH::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
        for (uint32_t axis = 0; axis < 3; ++axis) {
            if (basis.GetColumn3(axis).Length() < kMinDirection) {
                return JPH::Quat::sIdentity();
            }
        }
        JPH::Vec3 scale;
        return basis.Decompose(scale).GetQuaternion().Normalized();
    }

    PhysicsRopeHold3D BlendRopeHold3D(const PhysicsRopeEnd3D& end, const PhysicsRopeHold3D& target) {
        if (!(end.elapsed < end.seconds)) {
            return target;
        }
        const float share = end.elapsed / end.seconds;
        return {end.from.position + (target.position - end.from.position) * share, end.from.rotation.SLERP(target.rotation, share).Normalized()};
    }

    std::expected<PhysicsRopeSpace3D, PhysicsRopeRefusal> ResolveRopeSpace3D(SceneNode& root, const RopePin& pin, size_t end, PhysicsRopeJoint3D& joint, String& segmentBuffer) {
        const auto found = FindSceneNodeByPath(root, pin.node, segmentBuffer);
        if (!found || *found == nullptr) {
            return std::unexpected(end == 0 ? PhysicsRopeRefusal::NoStartNode : PhysicsRopeRefusal::NoEndNode);
        }
        const SceneNode& node = **found;
        const Optional<PhysicsFrame3D> frame = ComposeRopeFrame3D(node);
        if (!frame) {
            return std::unexpected(end == 0 ? PhysicsRopeRefusal::BadStartPin : PhysicsRopeRefusal::BadEndPin);
        }
        PhysicsRopeSpace3D space{*frame};
        if (!pin.joint.Empty()) {
            const IntrusivePtr<ModelRendererComponent> renderer = node.GetComponent<ModelRendererComponent>();
            const Optional<uint32_t> index = renderer ? FindJoint(*renderer, pin.joint, joint) : Optional<uint32_t>{};
            if (!index) {
                return std::unexpected(end == 0 ? PhysicsRopeRefusal::NoStartJoint : PhysicsRopeRefusal::NoEndJoint);
            }
            space.joint = &renderer->GetNodeMatrices()[*index];
        }
        return space;
    }

    std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> ResolveRopePin3D(SceneNode& root, const RopePin& pin, size_t end, float unitsPerMeter, PhysicsRopeJoint3D& joint, String& segmentBuffer) {
        const std::expected<PhysicsRopeSpace3D, PhysicsRopeRefusal> space = ResolveRopeSpace3D(root, pin, end, joint, segmentBuffer);
        if (!space) {
            return std::unexpected(space.error());
        }
        JPH::Vec3 point = ToJolt(pin.offset);
        JPH::Quat rotation = space->frame.rotation;
        if (space->joint != nullptr) {
            point = ToJolt(space->joint->TransformPoint(pin.offset));
            rotation = rotation * FindRopeTurn3D(*space->joint);
        }
        const JPH::Vec3 position = space->frame.Apply(point) / unitsPerMeter;
        if (!IsInReach(position)) {
            return std::unexpected(end == 0 ? PhysicsRopeRefusal::BadStartPin : PhysicsRopeRefusal::BadEndPin);
        }
        return PhysicsRopeHold3D{position, (rotation * ToJoltRotation(pin.rotation)).Normalized()};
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

    bool PreviewPhysicsRope3D(PhysicsWorld3DState& state, SceneNode& root, const RopeComponent& component, const PhysicsWorld3DValues& world, PhysicsRopePreview3D& preview) {
        const float unitsPerMeter = world.unitsPerMeter;
        const Array<const RopePin*, 2> pins{&component.GetStart(), &component.GetEnd()};
        Array<Optional<PhysicsRopeHold3D>, 2> holds;
        for (size_t end = 0; end < 2; ++end) {
            preview.pinned[end] = !pins[end]->node.empty();
            if (!preview.pinned[end]) {
                continue;
            }
            PhysicsRopeJoint3D joint;
            const std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> hold = ResolveRopePin3D(root, *pins[end], end, unitsPerMeter, joint, state.pathSegment);
            if (!hold) {
                return false;
            }
            holds[end] = *hold;
        }
        ComponentProblems ignored;  // content_validate and the step tell of them
        const PhysicsRopeValues3D values = CheckRopeValues3D(component, unitsPerMeter, ignored);
        const Optional<PhysicsFrame3D> own = ComposeRopeFrame3D(component.GetNode());
        const auto length = MeasureRope(component, values, holds, own, unitsPerMeter, preview.skin, state.ropeSkinScratch);
        if (!length) {
            return false;
        }
        ShapeRope(preview.chain, component, values.segments, *length, holds, own, preview.skin, unitsPerMeter, ToJolt(world.gravity));
        preview.particles.resize(preview.chain.points.size());
        for (size_t i = 0; i < preview.particles.size(); ++i) {
            preview.particles[i] = ToVec3(preview.chain.points[i] * unitsPerMeter);
        }
        preview.radius = values.radius * unitsPerMeter;
        return true;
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
            PhysicsRopeJoint3D joint;
            const std::expected<PhysicsRopeHold3D, PhysicsRopeRefusal> hold = ResolveRopePin3D(scene->GetRootNode(), *pins[end], end, unitsPerMeter, joint, segmentBuffer);
            if (hold) {
                holds[end] = *hold;
            } else {
                problems.Add(ContentSeverity::Error, kPinFields[end], DescribeRopeRefusal3D(hold.error()));
            }
        }
        const Vector<PoolString>& joints = component.GetJoints();
        if (!joints.empty()) {
            // A node file has no model loaded to look in
            if (scene != nullptr) {
                PhysicsRopeSkin3D skin;
                PhysicsRopeSkinScratch3D scratch;
                if (!ComposeRopeFrame3D(component.GetNode()) || !BindRopeSkin3D(component.GetNode(), {joints.data(), joints.size()}, skin, scratch)) {
                    problems.Add(ContentSeverity::Error, "joints", DescribeRopeRefusal3D(PhysicsRopeRefusal::BadJoints));
                }
            }
            if (values.length > 0.0f && values.length < PhysicsLimits::kMinRopeMetres) {
                problems.Add(ContentSeverity::Error, "length", DescribeRopeRefusal3D(PhysicsRopeRefusal::NoLength));
            }
            return;
        }
        const bool bothPinned = !pins[0]->node.empty() && !pins[1]->node.empty();
        const bool together = holds[0] && holds[1] && (holds[1]->position - holds[0]->position).Length() < PhysicsLimits::kMinRopeMetres;
        if (values.length < PhysicsLimits::kMinRopeMetres && (values.length > 0.0f || !bothPinned || together)) {
            problems.Add(ContentSeverity::Error, "length", DescribeRopeRefusal3D(PhysicsRopeRefusal::NoLength));
        }
    }

    String DescribeRopeRefusal3D(PhysicsRopeRefusal refusal) {
        const auto noNode = [](StringView field) { return Format("'{}.node' names no node: it is a path from the scene root", field); };
        const auto noJoint = [](StringView field) { return Format("'{}.joint' names no joint: the node of '{}.node' shows no model that has a node of that name", field, field); };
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
            case PhysicsRopeRefusal::NoStartJoint:
                return noJoint(kPinFields[0]);
            case PhysicsRopeRefusal::NoEndJoint:
                return noJoint(kPinFields[1]);
            case PhysicsRopeRefusal::BadStartPin:
                return badPin(kPinFields[0]);
            case PhysicsRopeRefusal::BadEndPin:
                return badPin(kPinFields[1]);
            case PhysicsRopeRefusal::BadJoints:
                return Format(
                    "'joints' names no chain: it takes 2 to {} nodes of the model that the ModelRendererComponent of the rope's node shows, each once, none with a matrix, neighbours apart, and "
                    "an even positive scale of that node",
                    PhysicsLimits::kMaxRopeSegments + 1);
            case PhysicsRopeRefusal::NoLength:
                return Format("there is no length of {} m or more to lay: a 'length' of 0 is the distance between two pins apart, so it needs both ends pinned", PhysicsLimits::kMinRopeMetres);
        }
        return {};
    }

}  // namespace BECore
