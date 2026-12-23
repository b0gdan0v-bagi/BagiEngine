---
paths:
  - "src/Modules/BECore/UI/UITextField*"
  - "src/Modules/BECore/UI/UITextEdit*"
  - "src/Modules/BECore/UI/UICanvasTextFocus*"
  - "src/Modules/BECore/Input/UITextInput*"
  - "tests/BECore/UITextField*"
  - "tests/BECore/UITextEdit*"
  - "tests/BECore/UITextInput*"
---

# The text field

A single line a person types into: `UITextFieldComponent` on a `UIElement`. The other controls: `ui-controls.md`; who holds the keyboard: `BECore/Input/CLAUDE.md`, "Text focus".

```xml
<element type="UIElement" name="Name" height="48" fontSize="24" color="30,30,40,255" cornerRadius="8">
  <components><component type="UIInputClicker"/><component type="UITextFieldComponent" bind="name" action="Join" placeholder="{#join.name}" maxLength="12"/></components>
</element>
```

In HTML it is an `<input>` (`ui-web.md`, "Elements"). A client reads and types it with `ui_tree` and `ui_type` (`ui-control-api.md`).

| Class | Role |
|-------|------|
| `UITextEdit` | pure: a UTF-8 value with a caret, a selection and the composition of an input method; limit and filter. No engine service |
| `UITextFieldComponent` | the attributes, the bound variable, the drawing, the hit test of the caret, the editing keys, the fit check |
| `UICanvasTextFocus` | a member of the canvas and its `IUITextHandler`: which field is typed into, Enter and Escape, when the focus ends |

## Value

- With `bind` the value **is** the variable. Every edit writes it, so the field is the one control that writes its variable: a caret cannot wait for the app to echo each key. A change by the app reaches the edit at the next use and pulls the caret back onto the new text. A move of the caret or a composition writes nothing.
- Without `bind` the component keeps the value while it lives. No reflected field holds it: running never changes content.
- Typed text never becomes a `PoolString` (each prefix would stay in the pool for good), so `action` is emitted with an empty value and the app reads the variable.
- A value the app sets is taken as it is, also past `maxLength` or against the filter; editing never adds such text. What editing refuses and how the limit counts: `UITextEdit.h`.

## Focus and keys

- A click (press and release on the element) on a usable field focuses it with the caret at the release point. A press alone does not, so a touch held long enough for a tooltip is no focus.
- A tree view gives the field of the row it renames the focus with no click (`ui-tree-view.md`, "Rename").
- A press on the focused field claims the focus and places the caret (Shift selects), and a drag selects. Any other left press, on another field too, takes the focus away (`Input/CLAUDE.md`, "Text focus"); the click that follows on a field focuses that one.
- While a field is focused every key down is its own, used or not. `UITextFieldComponent::HandleKey` lists the editing keys; copy and cut go to `CoreManager::GetClipboard()`, and a cut the clipboard refused removes nothing. The paste arrives as typed text.
- Enter gives the focus up and then emits `ActionEvent(action)`, last and from a copy: the handler may switch the scene. Escape and a click outside give it up, keep the text and emit nothing. While an input method composes, Enter, Escape and the editing keys are its own.
- **Usable** is one rule for taking and keeping the focus: the canvas takes input (shown, enabled, input on, scene active) and the element is in its tree, has a rect, is not locked by a transition and neither it nor an ancestor is disabled. It is asked by `UITextInput::Update`, by the canvas after its layout and before text or a key is applied, so nothing reaches a field that was hidden a moment ago. An edit of the tree is seen as for the draw: after `Invalidate()`.
- A modal canvas that appears over a focused field does not take the focus by itself: the next press does.
- A destroyed canvas releases the focus with no callback. A canvas reports its field with `GetTextFocus()`.

## Drawing

- One line, left aligned, centred in the height, clipped to the rect minus `kPadding` at the sides. An edited field scrolls to keep its caret inside; a resting one shows its start.
- The value is literal (`UITextParams::literal`): `{x}` shows as typed. The `placeholder` is expanded like a label and shown while the value is empty, edited or not.
- The element draws its box; the component adds the frame of the edited field, the selection, the underlined composition (in place of the selection) and the caret. `focusColor` and `caretColor` fall back to the caret and the text colour.
- The caret blinks on game time and names its next change to `FrameDemand`, so it stands in a paused app and costs no frames between two changes.
- Caret places are the pen positions `TextLayout` gives the glyphs (advances and kerning at the whole pixel size). A change in how a line is placed there must reach the field.
- A click maps through the scale and the scroll of the last draw: what the person sees.

## Platforms

The field knows no platform: `UITextInput` asks the main window for text input and the platform layer gives it text, a composition and keys.

- **Desktop** (SDL): text input of the window, with an input method; its candidate window is placed by the field's rect, in the editor's viewport too (`TextOutputPlacement`). A Viewport panel dragged into an OS window of its own gets no text: text input is started on the main window.
- **Browser, mouse** (a fine pointer): SDL's own key events type. SDL has no composition there, so a language that needs an input method cannot be typed.
- **Browser, touch** (a coarse pointer): `SDLWebTextInput` focuses a hidden `<input>` over the field, which opens the keyboard; autocorrect and capitals off, a numeric keyboard for the digits filter. Text, composition, Backspace and Enter come from the input; the other keys and chords of a hardware keyboard come through SDL. The field loses the focus when the input loses the browser's. The input takes no touch, so there is no paste menu.
- **Seen** in headless Chromium only, with an emulated touch screen: typing, Backspace, a composition, Enter, a blur of the input and one paste. **Not checked on a device.** iOS Safari opens a keyboard only for a focus made inside the touch gesture, and ours comes a frame after the tap: it may open none. A keyboard hidden while the input keeps the focus (the hide button of some Android keyboards) is not seen: the field stays focused until a press elsewhere.
- **Paste** in a browser is one per press (`Clipboard/CLAUDE.md`, "Browser").

## Validator

A line higher than the rect is `TextDoesNotFit`. A value never is (it scrolls). A placeholder wider than the text area is content that can shrink.
