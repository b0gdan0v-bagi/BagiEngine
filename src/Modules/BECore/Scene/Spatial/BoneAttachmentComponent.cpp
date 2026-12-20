#include "BoneAttachmentComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/Spatial/BoneAttachmentSystem.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>
#include <BECore/Time/FrameDemand.h>
#include <Generated/BoneAttachmentComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        /// The turn of the axes of @p matrix with their scale and shear taken out: X keeps its direction and Y its side of X
        Quat FindTurn(const Mat4& matrix) {
            const Vec3 x = matrix.Column(0).XYZ().Normalized();
            const Vec3 side = matrix.Column(1).XYZ();
            const Vec3 y = (side - x * Dot(x, side)).Normalized();
            if (x == Vec3{} || y == Vec3{}) {
                return {};
            }
            // Not the third column: a mirrored matrix would give no rotation
            const Vec3 z = Cross(x, y);
            // The largest of the four components is taken from the diagonal, the others from the sums and differences across it
            const float trace = x.x + y.y + z.z;
            if (trace > 0.0f) {
                const float four = 2.0f * std::sqrt(1.0f + trace);
                return {(y.z - z.y) / four, (z.x - x.z) / four, (x.y - y.x) / four, 0.25f * four};
            }
            if (x.x > y.y && x.x > z.z) {
                const float four = 2.0f * std::sqrt(1.0f + x.x - y.y - z.z);
                return {0.25f * four, (y.x + x.y) / four, (z.x + x.z) / four, (y.z - z.y) / four};
            }
            if (y.y > z.z) {
                const float four = 2.0f * std::sqrt(1.0f + y.y - x.x - z.z);
                return {(y.x + x.y) / four, 0.25f * four, (z.y + y.z) / four, (z.x - x.z) / four};
            }
            const float four = 2.0f * std::sqrt(1.0f + z.z - x.x - y.y);
            return {(z.x + x.z) / four, (z.y + y.z) / four, 0.25f * four, (x.y - y.x) / four};
        }

        StringView FindRefusedField(BoneAttachmentRefusal refusal) {
            switch (refusal) {
                case BoneAttachmentRefusal::NoNode:
                case BoneAttachmentRefusal::OwnModel:
                    return "node";
                case BoneAttachmentRefusal::NoJoint:
                    return "joint";
                case BoneAttachmentRefusal::None:
                case BoneAttachmentRefusal::NoTransform:
                    break;
            }
            return {};
        }

        StringView DescribeRefusal(BoneAttachmentRefusal refusal) {
            switch (refusal) {
                case BoneAttachmentRefusal::NoTransform:
                    return "the node has no TransformComponent to move";
                case BoneAttachmentRefusal::NoNode:
                    return "'node' names no node: it is a path from the scene root";
                case BoneAttachmentRefusal::OwnModel:
                    return "'node' is the node itself or one below it, whose model the node would move along";
                case BoneAttachmentRefusal::NoJoint:
                    return "'joint' names no joint: the node of 'node' shows no model that has a node of that name";
                case BoneAttachmentRefusal::None:
                    break;
            }
            return {};
        }

    }  // namespace

    void BoneAttachmentComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<BoneAttachmentSystem>();
            _system->Add(*this, {});
        }
        CoreManager::GetFrameDemand().Request();
    }

    void BoneAttachmentComponent::OnDetached() {
        if (_system != nullptr) {
            _system->Remove(*this, {});
            _system = nullptr;
        }
    }

    void BoneAttachmentComponent::OnPropertyWritten(StringView /*field*/) {
        CoreManager::GetFrameDemand().Request();
    }

    void BoneAttachmentComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    void BoneAttachmentComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        Scene* const scene = node.TryGetScene();
        if (_node.empty()) {
            return;
        }
        BoneAttachmentRefusal refusal = node.FindTransform() == nullptr ? BoneAttachmentRefusal::NoTransform : BoneAttachmentRefusal::None;
        // A node file is in no scene and cannot say what the scene of an instance holds
        if (refusal == BoneAttachmentRefusal::None && scene != nullptr) {
            String segmentBuffer;
            const std::expected<Mat4, BoneAttachmentRefusal> joint = FindJointWorld(node, scene->GetRootNode(), segmentBuffer);
            refusal = joint ? BoneAttachmentRefusal::None : joint.error();
        }
        if (refusal != BoneAttachmentRefusal::None) {
            problems.Add(ContentSeverity::Error, FindRefusedField(refusal), DescribeRefusal(refusal));
        }
    }

    std::expected<Mat4, BoneAttachmentRefusal> BoneAttachmentComponent::FindJointWorld(const SceneNode& node, SceneNode& root, String& segmentBuffer) const {
        const auto found = FindSceneNodeByPath(root, _node, segmentBuffer);
        if (!found || *found == nullptr) {
            return std::unexpected(BoneAttachmentRefusal::NoNode);
        }
        for (const SceneNode* at = *found; at != nullptr; at = at->GetParent()) {
            if (at == &node) {
                return std::unexpected(BoneAttachmentRefusal::OwnModel);
            }
        }
        const IntrusivePtr<ModelRendererComponent> renderer = (*found)->GetComponent<ModelRendererComponent>();
        if (!renderer || !renderer->GetModel()) {
            return std::unexpected(BoneAttachmentRefusal::NoJoint);
        }
        const Optional<uint32_t> joint = FindNode(renderer->GetModel()->GetData(), _joint);
        if (!joint) {
            return std::unexpected(BoneAttachmentRefusal::NoJoint);
        }
        return GetSpatialWorld(**found) * renderer->GetNodeMatrices()[*joint];
    }

    void BoneAttachmentComponent::Follow(SceneNode& root, String& segmentBuffer, PassKey<BoneAttachmentSystem>) {
        if (_node.empty()) {
            _refused = BoneAttachmentRefusal::None;
            return;
        }
        const SceneNode& node = GetNode();
        TransformComponent* const transform = node.FindTransform();
        std::expected<Mat4, BoneAttachmentRefusal> joint = std::unexpected(BoneAttachmentRefusal::NoTransform);
        if (transform != nullptr) {
            joint = FindJointWorld(node, root, segmentBuffer);
        }
        const BoneAttachmentRefusal refusal = joint ? BoneAttachmentRefusal::None : joint.error();
        if (refusal != _refused && refusal != BoneAttachmentRefusal::None) {
            LOG_ERROR("[BoneAttachmentComponent] Node '{}': {}", node.GetName().ToStringView(), DescribeRefusal(refusal));
        }
        _refused = refusal;
        if (!joint) {
            return;
        }

        const SceneNode* const parent = node.GetParent();
        const Mat4 above = parent != nullptr ? GetSpatialWorld(*parent) : Mat4::Identity();
        const Optional<Mat4> intoParent = above.Inverse();
        if (!intoParent) {
            return;  // a scale of 0 above leaves no value that would hold the node on the joint
        }
        // The setters keep a value that is written again, so a frame in which nothing moved invalidates nothing
        transform->SetPosition(intoParent->TransformPoint(joint->TransformPoint(_offset)));
        transform->SetRotation((Conjugate(FindTurn(above)) * FindTurn(*joint) * _rotation.Normalized()).Normalized());
    }

}  // namespace BECore
