#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <Physics/RopeHandles.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore {

    namespace SceneEvents {
        struct SceneNodeRemovingEvent;
        struct SceneStructureEditedEvent;
    }  // namespace SceneEvents

    class RopeComponent;
    class Scene;
    class SceneNode;

    /**
     * @brief One drag of the handle of a rope's pin: the writes into the pin's `offset` and RopeEditEvent. No ImGui.
     *
     * The contract of ColliderEditSession, the `offset` of one pin being what is edited.
     */
    class RopeEditSession : public SubscriptionHolder {
    public:
        RopeEditSession();
        ~RopeEditSession() override;

        /**
         * @brief Starts a drag of the pin of @p end of @p rope, pressed at @p point (scene units), and tells @c Begin
         *
         * What the press missed the handle by stays between the pointer and the handle. False, and nothing started, while a drag is going and where
         * the end has no handle.
         */
        bool Begin(Scene& scene, RopeComponent& rope, RopeEnd end, Vec2 point);

        /// True while the drag can go on in @p activeScene: it is the scene of the drag, and the node is in its tree and holds the rope
        [[nodiscard]] bool CanContinue(Scene* activeScene) const;

        /// The pointer is at @p point. Writes the pin and tells @c Change when the offset differs from the last. Back at the point of the press the
        /// offset is that of the press
        void Update(Scene& scene, Vec2 point);

        /// The release
        void Finish(Scene& scene);

        /// Gives back the offset of the press, when the rope is still in the scene of the drag (FindDragScene(): also after a switch of the active scene), and tells @c Cancel. Nothing for no drag
        void Abort(Scene* activeScene);

        [[nodiscard]] bool IsActive() const {
            return _rope != nullptr;
        }
        /// Of the drag that is going
        [[nodiscard]] RopeEnd GetEnd() const {
            return _end;
        }
        /// The rope of the drag, null for none; to compare with, not to read
        [[nodiscard]] const RopeComponent* GetRope() const;

    private:
        void Write(const Vec3& offset);
        void Emit(RopeEditPhase phase, bool found);
        void OnSceneStructureEdited(const SceneEvents::SceneStructureEditedEvent& event);
        void OnSceneNodeRemoving(const SceneEvents::SceneNodeRemovingEvent& event);
        void OnScenesWillRestore();
        void OnScenesWillCapture();
        void End();

        const Scene* _scene = nullptr;  // compared with the active scene, never dereferenced
        SceneNode* _node = nullptr;     // dereferenced only once found in the tree
        // Held, so that no new component takes its address while the drag looks for it
        IntrusivePtr<RopeComponent> _rope;
        RopeEnd _end = RopeEnd::Start;
        Vec3 _before;
        Vec3 _after;
        Vec2 _press;
        Vec2 _grip;  // from the pointer to the handle
        String _pathBuffer;
    };

}  // namespace BECore
