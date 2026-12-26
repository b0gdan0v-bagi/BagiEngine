#pragma once

#include <BECore/Input/UITextInput.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class UICanvasComponent;
    class UIElement;
    class UITextFieldComponent;
    class UITreeView;

    /**
     * @brief The text focus of one canvas: which of its fields is typed into. A member of the canvas, and the handler it gives UITextInput.
     *
     * Holds the focused element, so that a tree edit cannot leave it dangling, and gives the focus up when the field can no longer be typed into. The contract:
     * `.claude/rules/ui-text-field.md`, "Focus and keys".
     */
    class UICanvasTextFocus : public IUITextHandler {
    public:
        explicit UICanvasTextFocus(const UICanvasComponent& canvas);
        /// Releases the focus with no callback: the canvas is being destroyed
        ~UICanvasTextFocus() override;

        UICanvasTextFocus(const UICanvasTextFocus&) = delete;
        UICanvasTextFocus& operator=(const UICanvasTextFocus&) = delete;
        UICanvasTextFocus(UICanvasTextFocus&&) = delete;
        UICanvasTextFocus& operator=(UICanvasTextFocus&&) = delete;

        /// The left button went down on @p element at @p canvasX: on the focused field it keeps the focus and places the caret (Shift selects). Call it inside UIInput's dispatch
        void OnPress(UIElement& element, float canvasX);
        /// The press that began on @p element moved to @p canvasX: over the focused field it selects
        void OnDrag(UIElement& element, float canvasX);
        /// A click ended on @p element: a field that can be typed into takes the focus, with the caret at @p canvasX
        void OnClick(UIElement& element, float canvasX);

        /// Gives the keyboard to the field of the rename @p tree waits with; one that cannot be typed into is canceled
        void FocusRename(UITreeView& tree);

        /// Gives the focus up when KeepsTextFocus() says no: for the canvas, after what can change the answer
        void Check();

        /// The element that is typed into, null when this canvas does not hold the focus
        [[nodiscard]] UIElement* GetFocused() const;

        [[nodiscard]] bool KeepsTextFocus() const override;
        [[nodiscard]] TextInputRequest GetTextInputRequest() const override;
        void OnTextInput(StringView utf8) override;
        void OnTextEditing(StringView composition) override;
        void OnTextKey(SDL_Keycode key, SDL_Keymod mod, bool repeat) override;
        void OnTextFocusLost() override;

    private:
        /// The field of @p element when it can be typed into now: the canvas takes input and the element is in its tree, shown, enabled up to the root, not locked by a transition and not covered by a
        /// window
        [[nodiscard]] UITextFieldComponent* UsableField(UIElement& element) const;
        /// The usable field that is edited, null when there is none
        [[nodiscard]] UITextFieldComponent* EditedField() const;
        /// Ends the edit of the element held and lets it go; a rename that was not committed is canceled
        void Forget();

        const UICanvasComponent& _canvas;
        IntrusivePtr<UIElement> _element;
        mutable Vector<IntrusivePtr<UIElement>> _path;  ///< from the root of the canvas to the element last asked about; searched again only after a layout run or an edit
        mutable uint32_t _pathRuns = 0;
        IntrusivePtr<UITreeView> _tree;  ///< the tree whose rename is typed into, null for an ordinary field
        PoolString _renamed;             ///< the node of that rename
        uint32_t _renameEdits = 0;       ///< `UICanvasComponent::GetEditCount` as it began
    };

}  // namespace BECore
