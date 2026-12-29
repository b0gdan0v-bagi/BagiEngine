#pragma once

#include <BECore/Math/Vec2.h>
#include <Physics/ColliderHandles.h>
#include <Physics/Components/ColliderComponent.h>
#include <Widgets/Viewport/ComponentDragSession.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore {

    /**
     * @brief One drag of a collider handle: the writes into the collider's sizes and ColliderEditEvent. No ImGui.
     *
     * The life of the drag is ComponentDragSession's, the sizes of the collider being what is edited.
     */
    class ColliderEditSession : public ComponentDragSession<ColliderEditSession, ColliderComponent, ColliderDimensions, ColliderEditPhase> {
    public:
        ColliderEditSession();
        ~ColliderEditSession() override;

        /**
         * @brief Starts a drag of @p handle of @p collider, pressed at @p point (scene units), and tells @c Begin
         *
         * What the press missed the handle by stays between the pointer and the handle. @p snapStep as ColliderDragOptions. False, and nothing started, while a drag is going
         * and where the collider has no such handle.
         */
        bool Begin(Scene& scene, ColliderComponent& collider, ColliderHandleId handle, Vec2 point, float snapStep);

        /// The pointer is at @p point; @p keepAspect as ColliderDragOptions. Writes the collider and tells @c Change when the sizes differ from the last. Back at the point of
        /// the press the sizes are those of the press
        void Update(Scene& scene, Vec2 point, bool keepAspect);

        /// Of the drag that is going
        [[nodiscard]] ColliderHandleId GetHandle() const {
            return _handle;
        }
        /// The collider of the drag, null for none; to compare with, not to read
        [[nodiscard]] const ColliderComponent* GetCollider() const;

    private:
        friend class ComponentDragSession<ColliderEditSession, ColliderComponent, ColliderDimensions, ColliderEditPhase>;

        void Write(const ColliderDimensions& dimensions);
        void EmitEdit(ColliderEditPhase phase, const Scene* scene, SceneNode* node, ColliderComponent* component, const ColliderDimensions& before, const ColliderDimensions& after);

        ColliderHandleId _handle;
        float _snapStep = 0.0f;
    };

}  // namespace BECore
