#include "TutorialOverlayComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Tutorial/TutorialData.h>
#include <BECore/Tutorial/TutorialHub.h>
#include <BECore/Tutorial/TutorialRunner.h>
#include <BECore/Tutorial/TutorialTarget.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/TutorialOverlayComponent.gen.hpp>

namespace BECore {

    namespace {

        constexpr char kOpenBrace = '{';
        constexpr char kCloseBrace = '}';

        bool IsBrace(char character) {
            return character == kOpenBrace || character == kCloseBrace;
        }

        // A label reads `{name}` and `{#key}`, and a doubled brace is one brace; the text of a step is shown as it is

        /// Whether @p shown is @p text with every brace doubled
        bool IsEscapedForm(StringView shown, StringView text) {
            size_t at = 0;
            for (const char character : text) {
                const size_t times = IsBrace(character) ? 2 : 1;
                for (size_t i = 0; i < times; ++i) {
                    if (at == shown.size() || shown[at++] != character) {
                        return false;
                    }
                }
            }
            return at == shown.size();
        }

        void EscapeBraces(StringView text, String& result) {
            result.clear();
            for (const char character : text) {
                if (IsBrace(character)) {
                    result.push_back(character);
                }
                result.push_back(character);
            }
        }

        /// The player can leave the tutorial by this screen: it takes input and its button is on it
        bool OffersSkip(UICanvasComponent& canvas) {
            if (!canvas.TakesInput()) {
                return false;
            }
            const UIElement* skip = canvas.GetRoot().FindByName(TutorialOverlayNames::skip);
            return skip != nullptr && !skip->rect.IsEmpty() && skip->IsInteractive();
        }

        /// The text of the step and the button that only a step with `confirm` has. A canvas whose screen lacks one of the two shows the rest
        void FillScreen(UICanvasComponent& canvas, StringView text, bool confirm) {
            if (const UIElement* element = canvas.GetRoot().FindByName(TutorialOverlayNames::textElement)) {
                if (UITextComponent* label = element->GetComponent<UITextComponent>(); label != nullptr && !IsEscapedForm(label->text, text)) {
                    EscapeBraces(text, label->text);
                }
            }
            // Asked first: showing or hiding an element lays the canvas out again, also to what it was
            if (const UIElement* next = canvas.GetRoot().FindByName(TutorialOverlayNames::next); next != nullptr && next->style.visible != confirm) {
                canvas.SetElementVisible(TutorialOverlayNames::next, confirm);
            }
        }

        /// Does what an action asked of @p runner; a refusal is a line in the log. The runner calls the game, which may destroy the overlay, so this is not a member
        void Apply(TutorialRunner* runner, PoolString action, PoolString tutorial) {
            if (runner == nullptr) {
                LOG_WARNING("TutorialOverlayComponent: '{}' does nothing, no tutorial is attached", action.ToStringView());
                return;
            }
            if (action == TutorialOverlayNames::next) {
                if (!runner->Confirm()) {
                    LOG_WARNING("TutorialOverlayComponent: '{}' does nothing, no active step waits to be confirmed", action.ToStringView());
                }
                return;
            }
            if (action == TutorialOverlayNames::skip) {
                if (!runner->Skip()) {
                    LOG_WARNING("TutorialOverlayComponent: '{}' does nothing, no tutorial is running", action.ToStringView());
                }
                return;
            }
            const auto started = action == TutorialOverlayNames::replay ? runner->Replay(tutorial.ToStringView()) : runner->Start(tutorial.ToStringView());
            if (!started.has_value()) {
                LOG_WARNING("TutorialOverlayComponent: '{}' refused: {}", action.ToStringView(), started.error().message);
            }
        }

    }  // namespace

    TutorialOverlayComponent::~TutorialOverlayComponent() {
        _input.Unregister();
    }

    void TutorialOverlayComponent::OnAttached() {
        // The scene attaches its nodes one by one while it fills its tree, so this rank may be provisional: OnDraw() settles it
        _input.Register(*this, GetScene().GetInputOrder(*this));
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &TutorialOverlayComponent::OnUpdate>(this);
        SubscribeInScene<InputEvents::ActionEvent, &TutorialOverlayComponent::OnAction>(this);
    }

    void TutorialOverlayComponent::OnAction(const InputEvents::ActionEvent& event) {
        // Only noted: a start and the end of a run connect and disconnect event subscriptions, which no handler of an event may do
        if (event.action == TutorialOverlayNames::next || event.action == TutorialOverlayNames::skip || event.action == TutorialOverlayNames::start || event.action == TutorialOverlayNames::replay) {
            _request = Request{event.action, event.value};
        }
    }

    void TutorialOverlayComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        TutorialRunner* runner = CoreManager::GetTutorials().GetRunner();
        if (_request.has_value()) {
            const Request request = *_request;
            _request.reset();
            CoreManager::GetFrameDemand().Request();
            // Last: the runner calls the game, which may switch scenes or destroy this component
            Apply(runner, request.action, request.tutorial);
            return;
        }
        if (runner == nullptr) {
            return;
        }
        const uint64_t version = runner->GetVersion();
        runner->Update();
        // The game may have put another runner in its place, or none. An update makes one change of phase, so the next one may have more to do
        const TutorialRunner* after = CoreManager::GetTutorials().GetRunner();
        if (after != runner || after->GetVersion() != version) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    TutorialOverlayLayout TutorialOverlayComponent::LayOut(const UICanvasResolved& canvas, const Vec2& outputSize, const Optional<Rect>& target, bool targetWritten, bool dim,
                                                           TutorialPlateSide plateSide, const Optional<Rect>& keepClear) const {
        const float scale = canvas.transform.scale;
        const Rect& safe = canvas.safeBounds;
        return LayOutTutorialOverlay({.output = {0.0f, 0.0f, outputSize.x, outputSize.y},
                                      .safe = canvas.transform.ToOutput(safe.x, safe.y, safe.w, safe.h),
                                      .target = target,
                                      .targetWritten = targetWritten,
                                      .keepClear = keepClear,
                                      .dim = dim,
                                      .plateSize = {_plateWidth * scale, _plateHeight * scale},
                                      .plateSide = plateSide,
                                      .framePadding = _framePadding * scale,
                                      .gap = _gap * scale,
                                      .arrowSize = _arrowSize * scale});
    }

    Rect TutorialOverlayComponent::GetPlateRegion(const UICanvasResolved& canvas, const TutorialOverlayLayout& layout) {
        const ViewTransform& transform = canvas.transform;
        const Rect& plate = layout.plate;
        return {transform.ToViewX(plate.x), transform.ToViewY(plate.y), plate.w / transform.scale, plate.h / transform.scale};
    }

    void TutorialOverlayComponent::DrawMarks(IRenderer& renderer, const TutorialOverlayLayout& layout, float frameWidth) const {
        const ViewTransform view = renderer.GetViewTransform();
        renderer.SetViewTransform({});
        for (const Rect& dim : layout.dim) {
            renderer.DrawFilledRect(dim.x, dim.y, dim.w, dim.h, _dimColor);
        }
        if (layout.frame.has_value()) {
            const Rect& frame = *layout.frame;
            const float width = std::clamp(frameWidth, 0.0f, std::min(frame.w, frame.h) * 0.5f);
            if (width > 0.0f) {
                const float inner = frame.h - 2.0f * width;
                renderer.DrawFilledRect(frame.x, frame.y, frame.w, width, _frameColor);
                renderer.DrawFilledRect(frame.x, frame.y + frame.h - width, frame.w, width, _frameColor);
                renderer.DrawFilledRect(frame.x, frame.y + width, width, inner, _frameColor);
                renderer.DrawFilledRect(frame.x + frame.w - width, frame.y + width, width, inner, _frameColor);
            }
        }
        if (layout.arrow.has_value()) {
            Array<GeometryVertex, 3> corners{};
            for (size_t i = 0; i < corners.size(); ++i) {
                corners[i] = {.x = (*layout.arrow)[i].x, .y = (*layout.arrow)[i].y, .color = _frameColor};
            }
            static constexpr Array<int, 3> kTriangle{0, 1, 2};
            renderer.DrawGeometry(nullptr, corners, kTriangle, 0.0f, 0.0f);
        }
        renderer.SetViewTransform(view);
    }

    bool TutorialOverlayComponent::ShowActiveStep(UICanvasComponent& canvas, IRenderer& renderer) {
        const TutorialRunner* runner = CoreManager::GetTutorials().GetRunner();
        if (runner == nullptr || runner->GetPhase() != TutorialPhase::Active || !canvas.IsEnabled()) {
            return false;
        }
        const Vec2 output{renderer.GetOutputWidth(), renderer.GetOutputHeight()};
        // For its scale and safe area; the canvas lays out again in its own draw, with the region published below
        canvas.UpdateLayout(output.x, output.y);
        if (!canvas.GetLayout().HasLayout()) {
            return false;
        }
        WarnWrongOrder(canvas);

        const TutorialStep& step = *runner->GetStep();
        const Optional<Rect> target = FindTutorialTargetRect(GetScene(), step.target, runner->GetHost(), _pathScratch);
        const Optional<Rect> keepClear = FindTutorialTargetRect(GetScene(), step.keepClear, runner->GetHost(), _pathScratch);
        const UICanvasResolved& resolved = canvas.GetLayout().GetResolved();
        const TutorialOverlayLayout layout = LayOut(resolved, output, target, !step.target.IsEmpty(), step.dim, step.plate, keepClear);
        DrawMarks(renderer, layout, _frameWidth * resolved.transform.scale);

        canvas.SetRegion(TutorialOverlayNames::plateRegion, GetPlateRegion(resolved, layout));
        FillScreen(canvas, runner->GetText(), step.confirm);
        // Only a target the player can see is gated: with the frame gone, there is nothing to be sent to
        if (step.input == TutorialInput::Target && target.has_value() && layout.frame.has_value()) {
            _gate = Gate{runner, runner->GetVersion(), GetScene().GetDrawPass(), *target};
        } else {
            _gate.reset();
        }
        return true;
    }

    void TutorialOverlayComponent::OnDraw() {
        _input.Reorder(GetScene().GetInputOrder(*this));
        const auto canvas = GetNode().GetComponent<UICanvasComponent>();
        if (!canvas) {
            if (!_canvasWarned) {
                LOG_WARNING("TutorialOverlayComponent: the node '{}' has no UICanvasComponent, so no step is shown", GetNode().GetName().ToStringView());
                _canvasWarned = true;
            }
            return;
        }
        const auto renderer = CoreManager::GetRenderer();
        if (!renderer || !ShowActiveStep(*canvas, *renderer)) {
            HideScreen(*canvas);
            return;
        }
        // Written only on a change: the field is saved with the scene, and the overlay of the editor changes nothing
        if (!canvas->_visible) {
            canvas->_visible = true;
        }
        _shows = true;
    }

    void TutorialOverlayComponent::HideScreen(UICanvasComponent& canvas) {
        if (canvas._visible) {
            canvas._visible = false;
        }
        _shows = false;
        _gate.reset();
    }

    void TutorialOverlayComponent::OnEnabledChanged() {
        if (IsEnabled() || !_shows || TryGetNode() == nullptr) {
            return;
        }
        if (const auto canvas = GetNode().GetComponent<UICanvasComponent>()) {
            HideScreen(*canvas);
        }
    }

    bool TutorialOverlayComponent::ContainsPoint(float outputX, float outputY) const {
        // Every doubt leaves the input open: a gate that is wrong must not lock the player out
        if (!_gate.has_value() || !IsEnabled() || !IsSceneActive() || _gate->drawPass != GetScene().GetDrawPass()) {
            return false;
        }
        const TutorialRunner* runner = CoreManager::GetTutorials().GetRunner();
        if (runner != _gate->runner || runner->GetVersion() != _gate->version) {
            return false;
        }
        const auto canvas = GetNode().GetComponent<UICanvasComponent>();
        if (!canvas || !OffersSkip(*canvas)) {
            if (!_skipWarned) {
                const PoolString skip = TutorialOverlayNames::skip;
                LOG_WARNING("TutorialOverlayComponent: the screen on the node '{}' offers no '{}' button, so no input is held back", GetNode().GetName().ToStringView(), skip.ToStringView());
                _skipWarned = true;
            }
            return false;
        }
        if (_gate->target.Contains({outputX, outputY})) {
            return false;
        }
        const UICanvasLayout& layout = canvas->GetLayout();
        const auto [x, y] = layout.OutputToCanvas(outputX, outputY);
        return layout.HitTest(x, y) == nullptr;
    }

    bool TutorialOverlayComponent::OnMouseButtonDown(const SDL_MouseButtonEvent& /*event*/) {
        return true;
    }

    bool TutorialOverlayComponent::OnMouseMotion(const SDL_MouseMotionEvent& /*event*/) {
        return true;
    }

    bool TutorialOverlayComponent::OnMouseWheel(const SDL_MouseWheelEvent& /*event*/) {
        return true;
    }

    void TutorialOverlayComponent::WarnWrongOrder(const UICanvasComponent& canvas) {
        if (!_orderWarned && GetScene().GetInputOrder(*this) > GetScene().GetInputOrder(canvas)) {
            LOG_WARNING("TutorialOverlayComponent: the node '{}' lists the canvas before the overlay, which dims the plate it should lie under", GetNode().GetName().ToStringView());
            _orderWarned = true;
        }
    }

}  // namespace BECore
