#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    class IRenderer;
    class Scene;

    /// `Hover` and `Leave` are a mouse with no button held over the image; `Press`, `Drag`, `Release` and `Cancel` are one press
    CORE_ENUM(AppDocumentPointerPhase, uint8_t, Hover, Leave, Press, Drag, Release, Cancel)

    CORE_ENUM(AppDocumentPointerButton, uint8_t, Left, Right)

    /// The pointer of the editor's Viewport as a document's tool is told it: a mouse and one finger alike
    struct AppDocumentPointerEvent {
        AppDocumentPointerPhase phase = AppDocumentPointerPhase::Hover;
        /// Of the press; `Left` in `Hover` and `Leave`
        AppDocumentPointerButton button = AppDocumentPointerButton::Left;
        /// The click count of the press (2: a double click); 0 in `Hover` and `Leave`
        uint8_t clicks = 0;
        bool ctrl = false;
        bool shift = false;
        /// Viewport target pixels, the image's top-left corner is (0, 0); it may lie outside the image while a press is held
        Vec2 target;
        Vec2 targetSize;
        /// The same point in the units of the active scene; equal to `target` without a scene
        Vec2 scene;
    };

    /// A turn of the mouse wheel, or a scroll of a touchpad, with the pointer over the image
    struct AppDocumentWheelEvent {
        /// Where the pointer is, as in AppDocumentPointerEvent
        Vec2 target;
        Vec2 targetSize;
        Vec2 scene;
        /// Wheel steps, fractions from a touchpad: `y` is positive away from the person, `x` positive to the left
        Vec2 notches;
        bool ctrl = false;
        bool shift = false;
    };

    /**
     * @brief What a document does in the editor's Viewport: it gets the pointer and draws over the scene
     *
     * `IAppDocument::GetViewportTool` hands it out. The contract: `CLAUDE.md` of this folder, "The viewport tool". Main thread only.
     */
    class IAppDocumentTool {
    public:
        IAppDocumentTool() = default;
        IAppDocumentTool(const IAppDocumentTool&) = delete;
        IAppDocumentTool& operator=(const IAppDocumentTool&) = delete;
        virtual ~IAppDocumentTool() = default;

        virtual void OnPointer(const AppDocumentPointerEvent& event) = 0;

        /// True: the tool took the turn, so the editor's camera does not zoom by it
        [[nodiscard]] virtual bool OnWheel(const AppDocumentWheelEvent& /*event*/) {
            return false;
        }

        /// Draws in target pixels, inside the pass of the Viewport and over what the scene drew; @p scene is the active one, or null
        virtual void Draw(IRenderer& renderer, const Scene* scene) = 0;

        /// True while the drawing changes with no input, so an editor that sleeps between inputs keeps making frames
        [[nodiscard]] virtual bool NeedsFrames() const {
            return false;
        }
    };

}  // namespace BECore
