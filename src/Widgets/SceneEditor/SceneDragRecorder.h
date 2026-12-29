#pragma once

#include <BECore/Edit/SceneEditCapture.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIElement.h>
#include <Widgets/Viewport/ViewportEvents.h>

namespace BECore {

    class Scene;

    /**
     * @brief Turns the drags of the viewport into steps of the edit history, one per drag
     *
     * A drag is captured at Begin, ahead of the first write; a Commit records it and a Cancel records nothing. The captures hold components, so the owner
     * releases them before the nodes go.
     */
    class SceneDragRecorder {
    public:
        /// The serialized field of a canvas that an edit of an element's rect writes
        static constexpr StringView kCanvasElementsField = "elements";

        /// A gizmo drag
        void OnTransformEdit(const NodeTransformEditEvent& event);
        /// A drag of a collider handle
        void OnColliderEdit(const ColliderEditEvent& event);
        /// A drag of the handle of a rope's pin
        void OnRopeEdit(const RopeEditEvent& event);
        /// A drag of a canvas element. Returns the element a Commit recorded that Save has to write into its node file, else null. In remote mode only a Cancel is taken
        [[nodiscard]] IntrusivePtr<UIElement> OnUIRectDrag(const UIRectDragEvent& event);

        /// A drag goes on: its capture is open
        [[nodiscard]] bool IsOpen() const;
        /// Takes back what the open drags have written, ahead of an undo or a redo (SceneEditHistory::SuspendEdit)
        void Suspend(Scene& scene);
        /// Lets the steps of the open drags start from what an undo or a redo left (SceneEditHistory::RebaseEdit)
        void Rebase(Scene& scene);
        /**
         * @brief Suspend() of the open drags of @p scene for the time of a control client's call, until PutBack()
         *
         * Meanwhile Suspend() and Rebase() of an undo inside the call do nothing: the drag's values would be back ahead of the rest of the call.
         */
        void HoldBack(Scene& scene);
        /// Rebase() after the call, when @p active is still the scene of HoldBack() and the history is still bound to it: a rebase binds, which would
        /// drop the steps of another scene
        void PutBack(Scene* active);
        /// Ends the captures with no step
        void Release();

    private:
        SceneEditCapture _gizmoCapture;     // open between the Begin and the end of a gizmo drag
        SceneEditCapture _rectCapture;      // the same for a drag of a canvas element
        SceneEditCapture _colliderCapture;  // the same for a drag of a collider handle
        SceneEditCapture _ropeCapture;      // the same for a drag of the handle of a rope's pin
        const Scene* _heldBack = nullptr;   // the scene of HoldBack() until PutBack(), only compared
    };

}  // namespace BECore
