#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Text/Font.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIStateBlend.h>
#include <BECore/UI/UITextEdit.h>
#include <BECore/UI/UITextPainter.h>
#include <SDL3/SDL_keycode.h>

namespace BECore {

    /**
     * @brief A single line of text a person types into, as a component:
     * `<component type="UITextFieldComponent" bind="name" action="Submit" placeholder="Name" maxLength="12"/>`.
     *
     * The value is the `UIVars` variable `bind` names, which every edit writes; without a `bind` the component keeps it itself. The component holds the caret, the selection
     * and the composition (`UITextEdit`), draws them while it is told it is edited and carries out the edits; who holds the keyboard is the canvas's business. The size of the
     * text is `fontSize` of the owner's style, and a `UIInputClicker` beside it disables the field. The contract: `.claude/rules/ui-text-field.md`.
     */
    class UITextFieldComponent : public UIComponent {
        BE_CLASS(UITextFieldComponent)
    public:
        UITextFieldComponent() = default;
        ~UITextFieldComponent() override = default;

        BE_REFLECT_FIELD PoolString bind;         ///< the variable that holds the value; empty: the component keeps it
        BE_REFLECT_FIELD PoolString action;       ///< emitted with an empty value when the person submits
        BE_REFLECT_FIELD String placeholder;      ///< shown while the value is empty; may hold `{#key}` and `{var}`
        BE_REFLECT_FIELD uint32_t maxLength = 0;  ///< the most characters an edit makes the value; 0: `UITextEdit::kMaxBytes` alone
        BE_REFLECT_FIELD UITextFilter filter = UITextFilter::Any;
        BE_REFLECT_FIELD String allowed;                                            ///< not empty: only these characters, on top of `filter`
        BE_REFLECT_FIELD BE_FIELD_ATTRS(asset(Font)) PoolString font;               ///< a font path; empty: the face of `fontFamily` and `fontWeight`
        BE_REFLECT_FIELD BE_FIELD_ATTRS(drawer(fontFamily)) PoolString fontFamily;  ///< a family of the `families` table of TextConfig.xml; empty is its default family
        BE_REFLECT_FIELD uint16_t fontWeight = 400;
        BE_REFLECT_FIELD UIColor textColor{255, 255, 255, 255};
        BE_REFLECT_FIELD UIColor placeholderColor;  ///< transparent: a fainter `textColor`
        BE_REFLECT_FIELD UIColor selectionColor;    ///< behind the selected text; transparent: `kSelectionFallback`
        BE_REFLECT_FIELD UIColor caretColor;        ///< transparent: `textColor`
        BE_REFLECT_FIELD UIColor focusColor;        ///< the frame of the edited field; transparent: a fainter caret colour

        static constexpr float kPadding = 8.0f;  ///< canvas units between the left and right edge of the rect and the text
        static constexpr float kCaretWidth = 2.0f;
        static constexpr float kUnderlineHeight = 1.0f;  ///< the line under a composition
        static constexpr float kFocusFrameWidth = 2.0f;
        static constexpr double kCaretBlink = 0.5;  ///< game seconds the caret is shown, then hidden
        static constexpr float kPlaceholderAlpha = 0.5f;
        static constexpr float kFocusFrameAlpha = 0.7f;
        static constexpr Color kSelectionFallback{80, 130, 230, 140};

        /// The value now: the bound variable, else what the component keeps. Valid until the next change of it
        [[nodiscard]] StringView GetValue() const;

        /// The caret, the selection and the composition, over the value as it is now
        [[nodiscard]] const UITextEdit& GetEdit() const;

        /// `placeholder` as it is shown, its `{#key}` and `{var}` replaced. Valid until the next call or draw
        [[nodiscard]] StringView GetShownPlaceholder() const;

        /// How many times the value or the placeholder was laid out for a draw (`UITextPainter::GetLayoutCount`)
        [[nodiscard]] uint32_t GetLayoutCount() const {
            return _painter.GetLayoutCount();
        }

        [[nodiscard]] bool IsEdited() const {
            return _edited;
        }

        /// An input method shows uncommitted text; the editing keys are its own then
        [[nodiscard]] bool IsComposing() const {
            return !_edit.GetComposition().empty();
        }

        /// Writes @p value as an edit does, into the bound variable else into what the component keeps, past `filter` and `maxLength`
        void SetValue(StringView value);

        /// The whole value is selected, so that typing replaces it
        void SelectAll();

        /// The edit begins with the caret at @p canvasX, a point of the field as it was drawn last
        void BeginEdit(const UIElement& owner, float canvasX);

        /// The caret goes to @p canvasX; @p extend selects from where it was (a drag, a Shift press)
        void SetCaretAt(const UIElement& owner, float canvasX, bool extend);

        /// Typed or pasted text in place of the selection (`UITextEdit::Insert`)
        void Insert(StringView text);

        /// The uncommitted text of an input method; empty ends it
        void SetComposition(StringView text);

        /// An editing key: Backspace, Delete, Left, Right, Home, End (Shift selects), Ctrl or Cmd with A, C or X. Anything else, and every key while composing, does nothing
        void HandleKey(SDL_Keycode key, SDL_Keymod mod);

        /// The edit is over: the value stays, a composition is dropped
        void EndEdit();

        void DrawSelf(IRenderer& renderer, UIElement& owner) override;
        /// A line higher than the rect is a defect; a value never is (it scrolls) and a placeholder that is too wide is cut
        [[nodiscard]] UIContentFit CheckContent(const UIElement& owner, float width, float height, float scale) const override;
        [[nodiscard]] bool MakesInteractive() const override;
        /// A field that is typed into takes a sideways drag: it selects
        [[nodiscard]] bool ClaimsDrag(const UIElement& owner, bool horizontal) const override;
        void ApplyTheme(UIThemes& themes) override;
        /// Ends the edit and empties the line
        void OnRecycled(UIElement& owner) override;
        void BindItemTokens(const UIComponent& from, const UIListItemScope& scope) override;

    private:
        /// Where the caret can stand: before the byte `offset` of the shown line, `x` output pixels from its start
        struct CaretStop {
            size_t offset = 0;
            float x = 0.0f;
        };

        [[nodiscard]] static Rect TextArea(const Rect& rect);
        [[nodiscard]] UITextParams MakeParams(float fontSize, StringView text) const;

        /// Takes the bound variable into the edit when it may have changed
        void Sync() const;
        /// Sync() and the limit and the filter, before anything that edits
        void PrepareEdit();
        void WriteValue();
        bool CopySelection() const;

        /// Makes the shown line (the value, with the composition in place of the selection) and its caret stops, unless they are of this edit, these fonts and this size already.
        /// The chain of @p fonts is not empty
        void MeasureLine(const TextFonts& fonts, int pixelSize);
        [[nodiscard]] float StopX(size_t offset) const;
        /// The offset in the shown line of the caret stop nearest to @p x
        [[nodiscard]] size_t NearestOffset(float x) const;
        [[nodiscard]] size_t ShownCaret() const;
        /// Moves the scroll so that the caret of an edited field is inside @p visible pixels; a field that is not edited shows its start
        void FollowCaret(float visible);
        /// @p text is the text colour as shown: the caret's when `caretColor` is transparent
        void DrawCaret(IRenderer& renderer, float x, float y, float height, const Color& text);

        mutable UITextEdit _edit;  ///< behind a bound variable until the next Sync()
        mutable uint64_t _seenVersion = 0;
        mutable PoolString _seenBind;
        mutable UITextPainter _painter;
        UIBlend<Color> _textBlend;  ///< runtime: the text colour of a repaintable owner as it is shown while a change eases

        String _line;
        Vector<CaretStop> _stops;
        uint32_t _stopsFontLoad = 0;  ///< TextFonts::GetLoadCount() of the fonts the stops are of; 0: no stops yet
        uint64_t _stopsVersion = 0;
        int _stopsPixelSize = 0;

        float _scale = 1.0f;   ///< output pixels per canvas unit at rest, as of the last draw
        float _scroll = 0.0f;  ///< output pixels of the line left of the text area
        double _blinkStart = 0.0;
        uint64_t _blinkVersion = 0;  ///< the edit version the blink started at: an edit shows the caret again
        bool _edited = false;
    };

}  // namespace BECore
