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

| Class | Role |
|-------|------|
| `UITextEdit` | pure: a UTF-8 value with a caret, a selection and the composition of an input method; limit and filter. No engine service |
| `UITextFieldComponent` | the attributes, the bound variable, the drawing, the hit test of the caret, the editing keys, the fit check |

## Value

- With `bind` the value **is** the variable. Every edit writes it, so the field is the one control that writes its variable: a caret cannot wait for the game to echo each key. A change by the game reaches the edit at the next use and pulls the caret back onto the new text. A move of the caret or a composition writes nothing.
- Without `bind` the component keeps the value while it lives. No reflected field holds it: running never changes content.
- Typed text never becomes a `PoolString` (each prefix would stay in the pool for good), so `action` is emitted with an empty value and the game reads the variable.
- A value the game sets is taken as it is, also past `maxLength` or against the filter; editing never adds such text. What editing refuses and how the limit counts: `UITextEdit.h`.

## Drawing

- One line, left aligned, centred in the height, clipped to the rect minus `kPadding` at the sides. An edited field scrolls to keep its caret inside; a resting one shows its start.
- The value is literal (`UITextParams::literal`): `{x}` shows as typed. The `placeholder` is expanded like a label and shown while the value is empty, edited or not.
- The element draws its box; the component adds the frame of the edited field, the selection, the underlined composition (in place of the selection) and the caret. `focusColor` and `caretColor` fall back to the caret and the text colour.
- The caret blinks on game time and names its next change to `FrameDemand`, so it stands in a paused game and costs no frames between two changes.
- Caret places are the pen positions `TextLayout` gives the glyphs (advances and kerning at the whole pixel size). A change in how a line is placed there must reach the field.
- A click maps through the scale and the scroll of the last draw: what the person sees.

## Validator

A line higher than the rect is `TextDoesNotFit`. A value never is (it scrolls). A placeholder wider than the text area is content that can shrink.
