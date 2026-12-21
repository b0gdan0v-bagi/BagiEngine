#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/AppDocuments/IAppDocumentTool.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The buttons a tool gets, by the ImGui index
    inline constexpr size_t kViewportToolButtonCount = EnumUtils<AppDocumentPointerButton>::Count();

    /// One frame of the pointer over the Viewport's image, for ViewportToolSession
    struct ViewportToolInput {
        Vec2 target;  ///< viewport target pixels
        Vec2 targetSize;
        Vec2 scene;                  ///< `target` in the units of the scene
        bool positionValid = false;  ///< False when there is no pointer to place: the last position stands
        bool hovered = false;        ///< The pointer is over the image and nothing covers it
        bool active = false;         ///< The image's hit area is held
        bool allowPress = false;     ///< A press and a hover may begin: the Edit target owns the pointer and no camera pan has it
        bool touch = false;          ///< The pointer is a finger, which has no hover
        size_t fingerCount = 0;      ///< Fingers that are down (ViewportFingers::Count)
        bool down[kViewportToolButtonCount] = {};
        bool clicked[kViewportToolButtonCount] = {};  ///< pressed in this frame
        uint8_t clicks[kViewportToolButtonCount] = {};
        bool ctrl = false;
        bool shift = false;
    };

    /**
     * @brief Turns the frames of the Viewport's pointer into the events of a document's tool. Pure: no ImGui, no window.
     *
     * A press begins with a click on the image while one is allowed, and its button holds it to the release, wherever the pointer goes. Two
     * fingers cancel it, and nothing presses again until all are up. The session does not own the tool: the caller keeps it alive until the
     * session has another one or is cancelled.
     */
    class ViewportToolSession {
    public:
        /// One frame. A @p tool other than the one of the frame before ends the old one's press with `Cancel` and its hover with `Leave`; null: none.
        /// @return true when a press began
        bool Step(IAppDocumentTool* tool, const ViewportToolInput& input);

        /// Ends the press with `Cancel` and the hover with `Leave`, and forgets the tool
        void Cancel();

        [[nodiscard]] bool IsDragging() const {
            return _held.has_value();
        }

    private:
        /// The press's `Cancel` and the hover's `Leave`
        void End();
        void Release(bool touch);
        void Leave();
        void Send(AppDocumentPointerPhase phase);

        IAppDocumentTool* _tool = nullptr;
        AppDocumentPointerEvent _event;  // what the tool was told last
        Optional<AppDocumentPointerButton> _held;
        bool _hovering = false;  // the tool knows of a pointer it was not told has gone
        bool _blocked = false;   // two fingers were down: until all are up
    };

}  // namespace BECore
