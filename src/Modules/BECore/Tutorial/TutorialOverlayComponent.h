#pragma once

#include <BECore/Input/UIInput.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Tutorial/TutorialOverlayLayout.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UICanvasSeam.h>
#include <cstdint>

namespace BECore {

    class IRenderer;
    class TutorialRunner;
    class UICanvasComponent;
    struct UICanvasResolved;

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    /// What the overlay and its screen (`assets/ui/tutorial.ui.xml`) call the same things
    struct TutorialOverlayNames {
        /// The region the overlay publishes for the plate
        static constexpr auto plateRegion = "tutorial.plate"_intern;
        static constexpr auto textElement = "TutorialText"_intern;
        /// The button, an element, and the action it emits
        static constexpr auto next = "TutorialNext"_intern;
        static constexpr auto skip = "TutorialSkip"_intern;
        /// The value of these two actions is the id of a tutorial
        static constexpr auto start = "TutorialStart"_intern;
        static constexpr auto replay = "TutorialReplay"_intern;
    };

    /**
     * @brief Drives the tutorial attached to `CoreManager::GetTutorials()` and shows its step over the scene (`Tutorial/CLAUDE.md`, "The screen")
     *
     * It goes on a node of a top layer, before a `UICanvasComponent` that shows the screen: the overlay draws the dim, the frame around the target and the arrow itself, and places the plate of
     * the canvas. The runner is asked of the hub at each use and not kept, and the game does not call its `Update`.
     *
     * It is also the gate of a step that takes its target only (`Tutorial/CLAUDE.md`, "Input"): a `UIInput` handler that takes presses, motion and the wheel outside the target, so
     * neither what lies below nor the game gets them. A release it only meets on the walk belongs to a press it did not take, so it declines every one.
     */
    class TutorialOverlayComponent : public IComponent, public IUIInputHandler {
        BE_CLASS(TutorialOverlayComponent, ICON = info, CATEGORY = ui)
    public:
        static constexpr Color kDimColor{0, 0, 0, 150};
        static constexpr Color kFrameColor{255, 204, 64, 255};
        // In units of the canvas of the node, as the fields they start
        static constexpr float kFrameWidth = 4.0f;
        static constexpr float kFramePadding = 8.0f;
        static constexpr float kArrowSize = 24.0f;
        static constexpr float kGap = 32.0f;
        static constexpr float kPlateWidth = 560.0f;
        static constexpr float kPlateHeight = 220.0f;

        BE_REFLECT_FIELD Color _dimColor = kDimColor;
        BE_REFLECT_FIELD Color _frameColor = kFrameColor;  ///< the frame and the arrow
        BE_REFLECT_FIELD float _frameWidth = kFrameWidth;
        BE_REFLECT_FIELD float _framePadding = kFramePadding;  ///< between the target and the frame
        BE_REFLECT_FIELD float _arrowSize = kArrowSize;
        BE_REFLECT_FIELD float _gap = kGap;  ///< between the frame and the plate; a gap shorter than the arrow leaves no arrow
        BE_REFLECT_FIELD float _plateWidth = kPlateWidth;
        BE_REFLECT_FIELD float _plateHeight = kPlateHeight;

        ~TutorialOverlayComponent() override;

        void OnAttached() override;
        void OnDraw() override;

        /// True where the gate takes the input: outside the target of the step the last draw showed, off the buttons and the plate of the screen
        [[nodiscard]] bool ContainsPoint(float outputX, float outputY) const override;
        bool OnMouseButtonDown(const SDL_MouseButtonEvent& event) override;
        bool OnMouseMotion(const SDL_MouseMotionEvent& event) override;
        bool OnMouseWheel(const SDL_MouseWheelEvent& event) override;

        /// Where the parts go over a canvas resolved as @p canvas on an output of @p outputSize pixels, with the sizes of the fields; the answer is in output pixels
        BE_CPP_ONLY("a call carries no TutorialOverlayLayout")
        [[nodiscard]] TutorialOverlayLayout LayOut(const UICanvasResolved& canvas, const Vec2& outputSize, const Optional<Rect>& target, bool targetWritten, bool dim, TutorialPlateSide plateSide,
                                                   const Optional<Rect>& keepClear = {}) const;

        /// The plate of @p layout in the units of the canvas: the rect of the region `TutorialOverlayNames::plateRegion`
        [[nodiscard]] static Rect GetPlateRegion(const UICanvasResolved& canvas, const TutorialOverlayLayout& layout);

    protected:
        /// A disabled overlay draws nothing, so the screen it showed goes with it
        void OnEnabledChanged() override;

    private:
        /// What an action asked for, applied at the next update
        struct Request {
            PoolString action;
            PoolString tutorial;  ///< the value of the action
        };

        /// A step that takes its target only, as the last draw showed it
        struct Gate {
            const TutorialRunner* runner = nullptr;  // compared with the attached one, never called
            uint64_t version = 0;                    // of that runner: a run that moved on since is not gated until it is drawn
            uint32_t drawPass = 0;                   // Scene::GetDrawPass() of the draw
            Rect target;                             // in output pixels
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
        void OnAction(const InputEvents::ActionEvent& event);

        /// Shows the active step of the attached runner over the canvas; false when there is none to show
        [[nodiscard]] bool ShowActiveStep(UICanvasComponent& canvas, IRenderer& renderer);
        void DrawMarks(IRenderer& renderer, const TutorialOverlayLayout& layout, float frameWidth) const;
        void HideScreen(UICanvasComponent& canvas);
        void WarnWrongOrder(const UICanvasComponent& canvas);

        Optional<Request> _request;
        Optional<Gate> _gate;
        UICanvasInput _input;
        String _pathScratch;  // for the node path of a target, kept so that a frame allocates nothing
        bool _shows = false;  // the canvas is visible because this overlay showed a step on it
        bool _canvasWarned = false;
        bool _orderWarned = false;
        mutable bool _skipWarned = false;  // the gate stayed open for want of a button to skip with
    };

}  // namespace BECore
