#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <Physics/Components/RopeComponent.h>
#include <Physics/RopeHandles.h>
#include <Widgets/Viewport/ComponentDragSession.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore {

    /**
     * @brief One drag of the handle of a rope's pin: the writes into the pin's `offset` and RopeEditEvent. No ImGui.
     *
     * The life of the drag is ComponentDragSession's, the `offset` of one pin being what is edited.
     */
    class RopeEditSession : public ComponentDragSession<RopeEditSession, RopeComponent, Vec3, RopeEditPhase> {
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

        /// The pointer is at @p point. Writes the pin and tells @c Change when the offset differs from the last. Back at the point of the press the
        /// offset is that of the press
        void Update(Scene& scene, Vec2 point);

        /// Of the drag that is going
        [[nodiscard]] RopeEnd GetEnd() const {
            return _end;
        }
        /// The rope of the drag, null for none; to compare with, not to read
        [[nodiscard]] const RopeComponent* GetRope() const;

    private:
        friend class ComponentDragSession<RopeEditSession, RopeComponent, Vec3, RopeEditPhase>;

        void Write(const Vec3& offset);
        void EmitEdit(RopeEditPhase phase, const Scene* scene, SceneNode* node, RopeComponent* component, const Vec3& before, const Vec3& after);

        RopeEnd _end = RopeEnd::Start;
        String _pathBuffer;
    };

}  // namespace BECore
