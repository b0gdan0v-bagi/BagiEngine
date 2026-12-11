#include "StressUiComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIVars.h>
#include <Events/SceneEvents.h>
#include <Generated/StressUiComponent.gen.hpp>
#include <Stress/StressContext.h>

namespace BECore::Stress {

    namespace {

        struct Ids {
            /// The one name of every label: a name is a PoolString, so a million labels share it
            static constexpr auto label = "Label"_intern;
            static constexpr auto count = "count"_intern;
            static constexpr auto last = "last"_intern;
        };

    }  // namespace

    void StressUiComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &StressUiComponent::OnUpdate>(this);
    }

    void StressUiComponent::OnUpdate(const SceneEvents::SceneUpdateEvent&) {
        const StressContext* const context = FindStressContext(GetScene());
        if (context == nullptr) {
            return;
        }
        const StressState& state = context->GetState();
        const bool stateMoved = state.Version() != _builtVersion;
        if (!_canvas) {
            if (!stateMoved) {
                return;
            }
            _canvas = GetNode().GetComponent<UICanvasComponent>();
            if (!_canvas) {
                LOG_ERROR("StressUiComponent: its node has no UICanvasComponent; no labels are shown");
                return;
            }
        }
        // The canvas's size is read every frame (a few fields): a change of the reference size has no StressState version
        const FieldView view = CanvasView(*_canvas, GetScene());
        if (!stateMoved && view == _builtView) {
            return;
        }
        _builtVersion = state.Version();
        ApplyLanguage(state.GetLanguage());
        if (state.GetCount() != _builtCount || view != _builtView) {
            Rebuild(*_canvas, state.GetCount(), view);
        }
    }

    FieldView StressUiComponent::CanvasView(const UICanvasComponent& canvas, const Scene& scene) {
        // A Screen canvas that scales with the screen works in its reference size (a window of another aspect shows more or less of it around);
        // the canvas has no accessor for its bounds before its first layout, which runs after this update. The other modes
        // have no size of their own that is known here (a pixel size follows the window), so the scene's view stands in.
        if (canvas._space == CanvasSpace::Screen && canvas._scaleMode == CanvasScaleMode::ScaleWithScreen) {
            return FieldView{canvas._referenceWidth, canvas._referenceHeight};
        }
        return FieldView{scene.GetViewWidth(), scene.GetViewHeight()};
    }

    void StressUiComponent::ApplyLanguage(StressLanguage language) {
        if (_languageApplied && language == _builtLanguage) {
            return;
        }
        _languageApplied = true;
        _builtLanguage = language;
        const PoolString id = PoolString::Intern(ToFlagValue(language));
        if (!CoreManager::GetUIStrings().SetLanguage(id)) {
            LOG_WARNING("StressUiComponent: the string table has no language '{}'; the {{#key}} labels show their keys", ToFlagValue(language));
        }
    }

    void StressUiComponent::Rebuild(UICanvasComponent& canvas, uint32_t count, const FieldView& view) {
        const UiGrid grid = MakeGrid(count, view);
        const size_t target = count;
        auto& rootChildren = canvas.GetRoot().children;

        // The labels are the last children of the root: a shrink takes them off its tail (a child is owned by `children` alone, UIElement::AddChild)
        if (_labels.size() > target) {
            rootChildren.resize(rootChildren.size() - (_labels.size() - target));
            _labels.resize(target);
        }

        _labels.reserve(target);
        rootChildren.reserve(rootChildren.size() + (target - _labels.size()));
        while (_labels.size() < target) {
            Label label;
            label.element = canvas.GetRoot().AddChild(Ids::label);
            label.text = New<UITextComponent>();
            label.text->wrap = false;
            label.text->verticalAlign = UIVerticalAlign::Center;
            label.element->components.push_back(label.text);
            const StringView text = TextOf(static_cast<uint32_t>(_labels.size()));
            label.text->text.assign(text.data(), text.size());
            _labels.push_back(std::move(label));
        }

        // The grid depends on the count and on the view, so every label gets its cell again (once, not per frame)
        for (size_t i = 0; i < _labels.size(); ++i) {
            Place(_labels[i], static_cast<uint32_t>(i), grid);
        }

        // The tree changed behind the layout's back: one Invalidate for the whole change
        canvas.Invalidate();

        // The variables of the `Variable` labels; an equal value changes nothing, so nothing re-expands then
        CoreManager::GetUIVars().Set(Ids::count, count);
        CoreManager::GetUIVars().Set(Ids::last, count == 0 ? 0u : count - 1);
        _builtCount = count;
        _builtView = view;
    }

    void StressUiComponent::Place(Label& label, uint32_t index, const UiGrid& grid) const {
        const UiCell cell = CellOf(index, grid);
        UIElementStyle& style = label.element->style;
        style.rect.anchor = UIAnchor::TopLeft;
        style.rect.x = UILength::Px(cell.x);
        style.rect.y = UILength::Px(cell.y);
        style.rect.width = UILength::Px(cell.width);
        style.rect.height = UILength::Px(cell.height);
        style.fontSize = cell.fontSize;
    }

}  // namespace BECore::Stress
