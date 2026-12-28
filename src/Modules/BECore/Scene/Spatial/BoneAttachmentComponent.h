#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/PassKey.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class BoneAttachmentSystem;
    struct ModelData;

    CORE_ENUM(BoneAttachmentRefusal, uint8_t, None, NoTransform, NoNode, OwnModel, NoJoint)

    /**
     * @brief Keeps its node on a joint of a model (`Scene/Spatial/CLAUDE.md`, "Following a joint")
     *
     * Each frame the node's TransformComponent takes the place and the turn of `joint`, a node of the model that the ModelRendererComponent of the
     * node at `node` (a path from the scene root) shows, in its pose, moved by `offset` and turned by `rotation` in the space of the joint. The
     * scale of the transform stays. An empty `node` follows nothing.
     */
    class BoneAttachmentComponent : public IComponent {
        BE_CLASS(BoneAttachmentComponent, ICON = bone, CATEGORY = animation)
    public:
        BoneAttachmentComponent() = default;
        ~BoneAttachmentComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }
        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        void ReportProblems(const SceneNode& node, ComponentProblems& problems) const override;

        /// Moves the node to the joint as it is now; @p root is that of the node's scene. A joint that is not found leaves the node where it is
        void Follow(SceneNode& root, String& segmentBuffer, PassKey<BoneAttachmentSystem>);

        BE_REFLECT_FIELD String _node;
        BE_REFLECT_FIELD PoolString _joint;
        BE_REFLECT_FIELD Vec3 _offset;
        BE_REFLECT_FIELD Quat _rotation;

    protected:
        void OnEnabledChanged() override;

    private:
        /// A parent the walk of `_node` passed, and its children revision then
        struct PathStep {
            const SceneNode* parent = nullptr;
            uint64_t revision = 0;
        };

        /// The place of `joint` among the nodes of a model, so that they are searched once
        struct JointSlot {
            const ModelData* data = nullptr;  // compared only
            uint32_t index = 0;
        };

        /// The node at `_node`, null when there is none; walks the path only when what the last walk found no longer holds
        [[nodiscard]] SceneNode* FindTarget(SceneNode& root, String& segmentBuffer);
        [[nodiscard]] bool IsTargetCurrent(const SceneNode& root) const;
        void ForgetTarget();

        /// From the space of the joint to the 3D world, for the attachment of @p node to the node @p target of its path
        [[nodiscard]] std::expected<Mat4, BoneAttachmentRefusal> FindJointWorld(const SceneNode& node, const SceneNode* target, JointSlot& slot) const;

        BoneAttachmentSystem* _system = nullptr;                       // set while registered
        BoneAttachmentRefusal _refused = BoneAttachmentRefusal::None;  // said once, until the cause went
        Vector<PathStep> _steps;                                       // from the scene root down; empty while no target is kept
        String _resolvedPath;                                          // `_node` as `_steps` were walked
        SceneNode* _target = nullptr;                                  // borrowed: a reference to an ancestor of this node would be a cycle
        JointSlot _jointSlot;
    };

}  // namespace BECore
