#pragma once

#include <BECore/Scene/SceneSystem.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <Events/SubscriptionHolder.h>

namespace BECore {

    class BoneAttachmentComponent;
    class Scene;

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief The BoneAttachmentComponents of a scene, moved to their joints by the global SceneUpdateEvent, so after every animator
     *
     * One subscriber for all of them, which follow in the order they were attached: at a load that of the file, so a model carried by one
     * attachment is in place before an attachment to its joint further down reads it.
     */
    class BoneAttachmentSystem final : public SceneSystem, public SubscriptionHolder {
    public:
        explicit BoneAttachmentSystem(Scene& scene);

        /// Keeps no positions: the next Follow() reads the moved joints
        void OnOriginShift(const OriginShift& /*shift*/) override {}

        void Add(BoneAttachmentComponent& component, PassKey<BoneAttachmentComponent>);
        void Remove(BoneAttachmentComponent& component, PassKey<BoneAttachmentComponent>);

        /// Moves every enabled one. For what writes a pose or reads a followed node after the animators too; a call that finds nothing moved
        /// writes nothing
        void Follow();

    private:
        void OnSceneUpdate(const SceneEvents::SceneUpdateEvent& event);

        Scene& _scene;
        Vector<BoneAttachmentComponent*> _components;
        String _pathSegment;  // kept, so that a frame does not allocate one
    };

}  // namespace BECore
