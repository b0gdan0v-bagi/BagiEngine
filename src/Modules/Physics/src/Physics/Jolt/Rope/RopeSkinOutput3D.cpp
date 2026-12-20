#include "RopeSkinOutput3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Math/Trigonometry.h>
// clang-format on
#include <BECore/Profiler/Profiler.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/Jolt/PhysicsPose3D.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>

namespace BECore {

    namespace {

        /// Joints of a model closer than this give their segment no direction, in the units of the model
        constexpr float kMinJointDistance = 1.0e-3f;

        /// Where the ends of a rope are in this frame, and the turn a clamped one takes, in metres and in the space of the scene
        struct RopeDrawnEnds {
            Array<JPH::Vec3, 2> shift{JPH::Vec3::sZero(), JPH::Vec3::sZero()};  // from the simulated end to its pin
            Array<Optional<JPH::Quat>, 2> turn;
        };

        RopeDrawnEnds FindDrawnEnds(PhysicsWorld3DState& state, SceneNode& root, PhysicsRopeRecord3D& record) {
            const Span<const JPH::Vec3> positions = record.solver.GetPositions();
            RopeDrawnEnds ends;
            for (size_t index = 0; index < 2; ++index) {
                if (!record.pinned[index]) {
                    continue;
                }
                PhysicsRopeEnd3D& end = record.ends[index];
                // A pin that names nothing now leaves its end where the step held it
                PhysicsRopeHold3D place = end.held;
                if (const auto hold = ResolveRopePin3D(root, end.pin, index, state.built.unitsPerMeter, end.joint, state.pathSegment)) {
                    place = BlendRopeHold3D(end, *hold);
                    ends.shift[index] = place.position - positions[index == 0 ? 0 : positions.size() - 1];
                }
                if (end.pin.clamp) {
                    ends.turn[index] = place.rotation;
                }
            }
            return ends;
        }

        /// The way of the chain at joint @p i: of the segment it starts, for the last one of that which reaches it
        JPH::Vec3 ChainWay(const PhysicsRopeSkinScratch3D& scratch, size_t i) {
            const size_t from = eastl::min(i, scratch.places.size() - 2);
            return (scratch.places[from + 1] - scratch.places[from]).NormalizedOr(JPH::Vec3::sZero());
        }

        /**
         * The twist that turns the chain carried to its last joint into @p target, shared out along the chain: left to the last segment it would
         * pinch the skin there. Each joint turns about its own way, so it keeps the direction the chain gave it.
         */
        void ShareTwist(PhysicsRopeSkinScratch3D& scratch, const JPH::Quat& target) {
            const size_t count = scratch.turns.size();
            JPH::Quat difference = target * scratch.turns.back().Conjugated();
            // The short way round
            if (difference.GetW() < 0.0f) {
                difference = -difference;
            }
            const float twist = 2.0f * JPH::ATan2(difference.GetXYZ().Dot(ChainWay(scratch, count - 1)), difference.GetW());
            for (size_t i = 0; i < count; ++i) {
                const JPH::Vec3 way = ChainWay(scratch, i);
                // Two joints in one place give no way to turn about
                if (!way.IsNearZero()) {
                    const float share = static_cast<float>(i) / static_cast<float>(count - 1);
                    scratch.turns[i] = (JPH::Quat::sRotation(way, twist * share) * scratch.turns[i]).Normalized();
                }
            }
        }

        /// The places and turns of the joints in the space of the model, into the scratch
        void PoseChain(PhysicsWorld3DState& state, const PhysicsRopeRecord3D& record, const PhysicsFrame3D& frame, const RopeDrawnEnds& ends) {
            const PhysicsRopeSkin3D& skin = record.skin;
            const Span<const JPH::Vec3> positions = record.solver.GetPositions();
            PhysicsRopeSkinScratch3D& scratch = state.ropeSkinScratch;
            const size_t count = positions.size();
            scratch.places.resize(count);
            scratch.turns.resize(count);
            for (size_t i = 0; i < count; ++i) {
                const float share = static_cast<float>(i) / static_cast<float>(count - 1);
                const JPH::Vec3 drawn = positions[i] + ends.shift[0] * (1.0f - share) + ends.shift[1] * share;
                scratch.places[i] = frame.Invert(drawn * state.built.unitsPerMeter);
            }

            const JPH::Quat fromScene = frame.rotation.Conjugated();
            // The turn from rest to now, carried from joint to joint by the shortest arcs, so that the chain gets no twist on the way
            JPH::Quat turn = ends.turn[0] ? fromScene * *ends.turn[0] * skin.restRotations.front().Conjugated() : JPH::Quat::sIdentity();
            for (size_t i = 0; i < count; ++i) {
                // The last joint goes the way of the segment that reaches it
                const size_t from = eastl::min(i, count - 2);
                const JPH::Vec3 carried = turn * (skin.restPositions[from + 1] - skin.restPositions[from]).Normalized();
                const JPH::Vec3 now = (scratch.places[from + 1] - scratch.places[from]).NormalizedOr(carried);
                turn = (JPH::Quat::sFromTo(carried, now) * turn).Normalized();
                scratch.turns[i] = (turn * skin.restRotations[i]).Normalized();
            }
            if (ends.turn[0]) {
                scratch.turns.front() = (fromScene * *ends.turn[0]).Normalized();
            }
            if (ends.turn[1]) {
                const JPH::Quat target = (fromScene * *ends.turn[1]).Normalized();
                ShareTwist(scratch, target);
                scratch.turns.back() = target;
            }
        }

        /// The chain of the scratch into the local transforms of the pose of @p renderer; the other nodes keep what it held
        void WritePose(PhysicsRopeSkinScratch3D& scratch, const PhysicsRopeSkin3D& skin, ModelRendererComponent& renderer) {
            const ModelData& model = renderer.GetModel()->GetData();
            scratch.pose = renderer.GetPose();
            scratch.matrices.resize(model.nodes.size());
            // A parent comes before its children (ModelData::nodes), so a driven joint is placed below what the chain made of its ancestors
            for (size_t i = 0; i < model.nodes.size(); ++i) {
                const ModelNode& node = model.nodes[i];
                const Mat4 parent = node.parent ? scratch.matrices[*node.parent] : Mat4::Identity();
                ModelTransform& local = scratch.pose.locals[i];
                if (const int32_t particle = skin.particleOf[i]; particle >= 0) {
                    if (const Optional<Mat4> inverse = parent.Inverse()) {
                        local.translation = inverse->TransformPoint(ToVec3(scratch.places[particle]));
                        const JPH::Quat turn = (FindRopeTurn3D(parent).Conjugated() * scratch.turns[particle]).Normalized();
                        local.rotation = {turn.GetX(), turn.GetY(), turn.GetZ(), turn.GetW()};
                    }
                }
                scratch.matrices[i] = parent * (node.matrix ? *node.matrix : local.ToMat4());
            }
            renderer.SetPose(scratch.pose);
        }

    }  // namespace

    bool BindRopeSkin3D(const SceneNode& node, Span<const PoolString> joints, PhysicsRopeSkin3D& skin, PhysicsRopeSkinScratch3D& scratch) {
        const IntrusivePtr<ModelRendererComponent> renderer = node.GetComponent<ModelRendererComponent>();
        if (!renderer || !renderer->GetModel() || joints.size() < 2 || joints.size() > static_cast<size_t>(PhysicsLimits::kMaxRopeSegments) + 1) {
            return false;
        }
        const ModelData& model = renderer->GetModel()->GetData();
        skin.particleOf.assign(model.nodes.size(), -1);
        for (size_t i = 0; i < joints.size(); ++i) {
            const Optional<uint32_t> found = FindNode(model, joints[i]);
            // A node with a matrix is moved by no pose
            if (!found || model.nodes[*found].matrix || skin.particleOf[*found] >= 0) {
                return false;
            }
            skin.particleOf[*found] = static_cast<int32_t>(i);
        }

        ResetToRest(model, scratch.pose);
        ComputeWorldMatrices(model, scratch.pose, scratch.matrices);
        skin.restPositions.resize(joints.size());
        skin.restRotations.resize(joints.size());
        for (size_t i = 0; i < model.nodes.size(); ++i) {
            if (const int32_t particle = skin.particleOf[i]; particle >= 0) {
                skin.restPositions[particle] = ToJolt(scratch.matrices[i].Column(3).XYZ());
                skin.restRotations[particle] = FindRopeTurn3D(scratch.matrices[i]);
            }
        }
        for (size_t i = 1; i < joints.size(); ++i) {
            if (!((skin.restPositions[i] - skin.restPositions[i - 1]).Length() > kMinJointDistance)) {
                return false;
            }
        }
        skin.joints.assign(joints.begin(), joints.end());
        skin.loadCount = renderer->GetLoadCount();
        return true;
    }

    void WritePhysicsRopeSkins3D(PhysicsWorld3DState& state, Scene& scene) {
        for (PhysicsRopeRecord3D& record : state.ropes.GetAll()) {
            if (record.component == nullptr || !record.component->IsEnabled() || !record.laid || record.skin.joints.empty()) {
                continue;
            }
            BE_PROFILE_SCOPE("WritePhysicsRopeSkin3D");
            const SceneNode& node = record.component->GetNode();
            const IntrusivePtr<ModelRendererComponent> renderer = node.GetComponent<ModelRendererComponent>();
            const Optional<PhysicsFrame3D> frame = ComposeRopeFrame3D(node);
            // A model taken since the rope was laid is bound by the next step
            if (!renderer || renderer->GetLoadCount() != record.skin.loadCount || !frame) {
                continue;
            }
            PoseChain(state, record, *frame, FindDrawnEnds(state, scene.GetRootNode(), record));
            WritePose(state.ropeSkinScratch, record.skin, *renderer);
        }
    }

}  // namespace BECore
