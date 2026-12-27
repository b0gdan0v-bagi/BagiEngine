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
        ForgetTarget();
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<BoneAttachmentSystem>();
            _system->Add(*this, {});
        }
        CoreManager::GetFrameDemand().Request();
    }

    void BoneAttachmentComponent::OnDetached() {
        ForgetTarget();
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
            const auto found = FindSceneNodeByPath(scene->GetRootNode(), _node, segmentBuffer);
            JointSlot slot;
            const std::expected<Mat4, BoneAttachmentRefusal> joint = FindJointWorld(node, found ? *found : nullptr, slot);
            refusal = joint ? BoneAttachmentRefusal::None : joint.error();
        }
        if (refusal != BoneAttachmentRefusal::None) {
            problems.Add(ContentSeverity::Error, FindRefusedField(refusal), DescribeRefusal(refusal));
        }
    }

    bool BoneAttachmentComponent::IsTargetCurrent(const SceneNode& root) const {
        if (_steps.empty() || _steps.front().parent != &root || _resolvedPath != _node) {
            return false;
        }
        // Strictly from the root down: only a parent whose number stands proves that the next one is still its child, and so alive
        for (const PathStep& step : _steps) {
            if (step.parent->GetChildrenRevision() != step.revision) {
                return false;
            }
        }
        return true;
    }

    void BoneAttachmentComponent::ForgetTarget() {
        _steps.clear();
        _target = nullptr;
    }

    SceneNode* BoneAttachmentComponent::FindTarget(SceneNode& root, String& segmentBuffer) {
        if (IsTargetCurrent(root)) {
            return _target;
        }
        ForgetTarget();
        const auto found = FindSceneNodeByPath(root, _node, segmentBuffer);
        if (!found || *found == nullptr) {
            return nullptr;
        }
        for (const SceneNode* at = (*found)->GetParent(); at != nullptr; at = at->GetParent()) {
            _steps.push_back({at, at->GetChildrenRevision()});
        }
        eastl::reverse(_steps.begin(), _steps.end());
        _resolvedPath = _node;
        _target = *found;
        return _target;
    }

    std::expected<Mat4, BoneAttachmentRefusal> BoneAttachmentComponent::FindJointWorld(const SceneNode& node, const SceneNode* target, JointSlot& slot) const {
        if (target == nullptr) {
            return std::unexpected(BoneAttachmentRefusal::NoNode);
        }
        for (const SceneNode* at = target; at != nullptr; at = at->GetParent()) {
            if (at == &node) {
                return std::unexpected(BoneAttachmentRefusal::OwnModel);
            }
        }
        const IntrusivePtr<ModelRendererComponent> renderer = target->GetComponent<ModelRendererComponent>();
        if (!renderer || !renderer->GetModel()) {
            return std::unexpected(BoneAttachmentRefusal::NoJoint);
        }
        const ModelData& data = renderer->GetModel()->GetData();
        if (slot.data != &data || slot.index >= data.nodes.size() || data.nodes[slot.index].name != _joint) {
            const Optional<uint32_t> found = FindNode(data, _joint);
            if (!found) {
                return std::unexpected(BoneAttachmentRefusal::NoJoint);
            }
            slot = {&data, *found};
        }
        return GetSpatialWorld(*target) * renderer->GetNodeMatrices()[slot.index];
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
            joint = FindJointWorld(node, FindTarget(root, segmentBuffer), _jointSlot);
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
        transform->SetRotation((Conjugate(Quat::FromMatrix(above)) * Quat::FromMatrix(*joint) * _rotation.Normalized()).Normalized());
    }

}  // namespace BECore
