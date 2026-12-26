#include "UICanvasTextFocus.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextFieldComponent.h>
#include <BECore/UI/UITreeView.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
#include <SDL3/SDL_keyboard.h>

namespace BECore {

    namespace {

        UITextInput& TextInput() {
            return CoreManager::GetUIInput().GetTextInput();
        }

    }  // namespace

    UICanvasTextFocus::UICanvasTextFocus(const UICanvasComponent& canvas) : _canvas(canvas) {}

    UICanvasTextFocus::~UICanvasTextFocus() {
        _tree.Reset();  // no rows are bound while a canvas is torn down
        if (_element) {
            TextInput().Release(*this);
            Forget();
        }
    }

    void UICanvasTextFocus::OnPress(UIElement& element, float canvasX) {
        if (&element != GetFocused()) {
            return;
        }
        // A field that cannot be typed into any more leaves the press unclaimed, which takes the focus away
        if (UITextFieldComponent* field = EditedField()) {
            TextInput().Claim(*this);
            field->SetCaretAt(element, canvasX, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0);
        }
    }

    void UICanvasTextFocus::OnDrag(UIElement& element, float canvasX) {
        if (&element != GetFocused()) {
            return;
        }
        if (UITextFieldComponent* field = EditedField()) {
            field->SetCaretAt(element, canvasX, true);
        }
    }

    void UICanvasTextFocus::OnClick(UIElement& element, float canvasX) {
        if (&element == GetFocused() && EditedField()) {
            return;  // the press placed the caret
        }
        UITextFieldComponent* field = UsableField(element);
        if (!field) {
            return;
        }
        const IntrusivePtr<UIElement> keep(&element);
        Forget();  // another field of this canvas: UITextInput sends no loss to the handler it already has
        _element = keep;
        field->BeginEdit(element, canvasX);
        // Last: the handler that had the focus may do anything as it loses it
        TextInput().Focus(*this);
    }

    void UICanvasTextFocus::FocusRename(UITreeView& tree) {
        const IntrusivePtr<UITreeView> renaming(&tree);
        const PoolString node = tree.GetRenaming();
        const IntrusivePtr<UIElement> element(tree.TakeRenameField({}));
        UITextFieldComponent* field = element ? UsableField(*element) : nullptr;
        if (!field) {
            tree.CancelRename();
            return;
        }
        if (_tree.Get() == &tree) {
            _tree.Reset();  // the edit that ends here must not cancel the rename that begins
        }
        Forget();
        _element = element;
        _tree = renaming;
        _renamed = node;
        _renameEdits = _canvas.GetEditCount();
        const String name(tree.GetNodeName(node));  // a copy: the field writes a variable, which the view may be of
        field->SetValue(StringView(name));
        field->BeginEdit(*element, element->rect.x);
        field->SelectAll();
        // Last: the handler that had the focus may do anything as it loses it
        TextInput().Focus(*this);
    }

    void UICanvasTextFocus::Check() {
        if (GetFocused() && !KeepsTextFocus()) {
            TextInput().Blur();
        }
    }

    UIElement* UICanvasTextFocus::GetFocused() const {
        return _element && TextInput().IsFocused(*this) ? _element.Get() : nullptr;
    }

    UITextFieldComponent* UICanvasTextFocus::UsableField(UIElement& element) const {
        UITextFieldComponent* field = element.GetComponent<UITextFieldComponent>();
        const UICanvasLayout& layout = _canvas.GetLayout();
        if (!field || !_canvas.TakesInput() || element.rect.IsEmpty() || element.inputLocked || layout.IsCovered(element)) {
            return nullptr;
        }
        if (_path.empty() || _path.back().Get() != &element || _pathRuns != layout.GetLayoutRuns() || !layout.IsValid()) {
            _path.clear();
            layout.root->FindPathTo(element, _path);
            _pathRuns = layout.GetLayoutRuns();
        }
        // Asked every time: `disabled` changes with no Invalidate()
        const bool disabled = eastl::any_of(_path.begin(), _path.end(), [](const IntrusivePtr<UIElement>& step) { return step->IsDisabled(); });
        return _path.empty() || disabled ? nullptr : field;
    }

    UITextFieldComponent* UICanvasTextFocus::EditedField() const {
        UITextFieldComponent* field = _element ? UsableField(*_element) : nullptr;
        return field && field->IsEdited() ? field : nullptr;
    }

    bool UICanvasTextFocus::KeepsTextFocus() const {
        if (!EditedField()) {
            return false;
        }
        // A rename ends also when the tree gave it up, the canvas was told of an edit or the row left the view
        return !_tree || (_tree->GetRenaming() == _renamed && _renameEdits == _canvas.GetEditCount() && !UICanvasLayout::CutRect(_element->rect, _tree->rect).IsEmpty());
    }

    TextInputRequest UICanvasTextFocus::GetTextInputRequest() const {
        TextInputRequest request;
        if (_element) {
            const Rect& rect = _element->rect;
            request.area = _canvas.GetLayout().GetResolved().transform.ToOutput(rect.x, rect.y, rect.w, rect.h);
            const UITextFieldComponent* field = _element->GetComponent<UITextFieldComponent>();
            request.digitsOnly = field && field->filter == UITextFilter::Digits;
        }
        return request;
    }

    void UICanvasTextFocus::OnTextInput(StringView utf8) {
        if (UITextFieldComponent* field = EditedField()) {
            field->Insert(utf8);
        } else {
            TextInput().Blur();  // hidden or disabled since the last UITextInput::Update
        }
    }

    void UICanvasTextFocus::OnTextEditing(StringView composition) {
        if (UITextFieldComponent* field = EditedField()) {
            field->SetComposition(composition);
        } else {
            TextInput().Blur();
        }
    }

    void UICanvasTextFocus::OnTextKey(SDL_Keycode key, SDL_Keymod mod, bool /*repeat*/) {
        UITextFieldComponent* field = KeepsTextFocus() ? EditedField() : nullptr;
        if (!field) {
            TextInput().Blur();
            return;
        }
        const bool submit = key == SDLK_RETURN || key == SDLK_KP_ENTER;
        // While an input method composes, Enter and Escape are its own, like the editing keys
        if (field->IsComposing() || (!submit && key != SDLK_ESCAPE)) {
            field->HandleKey(key, mod);
            return;
        }
        const PoolString action = submit ? field->action : PoolString{};
        // Taken before the blur, which is then no cancel
        const IntrusivePtr<UITreeView> tree = submit ? std::exchange(_tree, {}) : IntrusivePtr<UITreeView>{};
        const PoolString node = _renamed;
        const String name = tree ? String(field->GetValue()) : String();
        const NodeId canvasNode = _element->canvasNode;
        TextInput().Blur();
        // Last, and from copies: a handler may switch the scene and destroy this canvas
        if (!action.Empty()) {
            InputEvents::ActionEvent::Emit(action, PoolString{}, canvasNode);
        }
        if (tree) {
            tree->CommitRename(node, StringView(name), {});
        }
    }

    void UICanvasTextFocus::OnTextFocusLost() {
        Forget();
    }

    void UICanvasTextFocus::Forget() {
        if (_element) {
            if (UITextFieldComponent* field = _element->GetComponent<UITextFieldComponent>()) {
                field->EndEdit();
            }
            _element.Reset();
        }
        _path.clear();
        // Last: the tree binds its rows again
        if (const IntrusivePtr<UITreeView> tree = std::exchange(_tree, {}); tree && tree->GetRenaming() == _renamed) {
            tree->CancelRename();
        }
    }

}  // namespace BECore
