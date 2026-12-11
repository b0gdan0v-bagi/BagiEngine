#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextComponent.h>
#include <Stress/StressSettings.h>
#include <Stress/UiField.h>

namespace BECore {
    class Scene;
}

namespace BECore::SceneEvents {
    struct SceneUpdateEvent;
}

namespace BECore::Stress {

    /**
     * @brief The scene `StressUi`: `StressState::GetCount()` text labels on the `UICanvasComponent` of this node, laid out on the grid of `UiField`,
     *        in English and Russian.
     *
     * The labels are `UIElement` + `UITextComponent` children of the canvas's root, made when `StressState::Version()` moved; the kept labels get their
     * cells again, because the grid changes with the count and with the canvas's size (`CanvasView`), which is checked every frame. The canvas is invalidated once after the change. A language change
     * is one `UIStrings::SetLanguage`: the strings' own version rewords the `{#key}` labels, no label is touched. A steady frame does nothing here. Does nothing without a stress context
     * (`FindStressContext`).
     */
    class StressUiComponent : public IComponent {
        BE_CLASS(StressUiComponent, CATEGORY = logic)
    public:
        StressUiComponent() = default;
        ~StressUiComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

        /// The labels made so far (a test counts them)
        size_t GetLabelCount() const {
            return _labels.size();
        }

    private:
        static constexpr uint32_t kNothingBuilt = std::numeric_limits<uint32_t>::max();  // above kMaxCount: the first update always builds

        struct Label {
            IntrusivePtr<UIElement> element;
            IntrusivePtr<UITextComponent> text;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// The rectangle of canvas units the labels are placed in
        static FieldView CanvasView(const UICanvasComponent& canvas, const Scene& scene);
        /// Brings the labels to @p count (appends or removes from the tail; the removal is `UIElement::children` shrinking) and places all of them on the grid of @p view
        void Rebuild(UICanvasComponent& canvas, uint32_t count, const FieldView& view);
        void Place(Label& label, uint32_t index, const UiGrid& grid) const;
        /// Makes @p language the language of the string table, once per change
        void ApplyLanguage(StressLanguage language);

        Vector<Label> _labels;
        IntrusivePtr<UICanvasComponent> _canvas;
        uint64_t _builtVersion = 0;  // the StressState version the labels were last brought to; 0 is never a version
        uint32_t _builtCount = kNothingBuilt;
        FieldView _builtView;
        bool _languageApplied = false;
        StressLanguage _builtLanguage = StressLanguage::En;
    };

}  // namespace BECore::Stress
