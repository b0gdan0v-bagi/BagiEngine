---
paths:
  - "src/Modules/BECore/UI/UIPanel*"
  - "src/Modules/BECore/UI/UIComponent*"
  - "src/Modules/BECore/UI/UIImageComponent*"
  - "src/Modules/BECore/UI/UITextComponent*"
  - "src/Modules/BECore/UI/UIInputClicker*"
  - "src/Modules/BECore/UI/UITooltipComponent*"
  - "src/Modules/BECore/UI/UIStatesComponent*"
  - "src/Modules/BECore/UI/UIStateLook*"
  - "src/Modules/BECore/UI/UITextPainter*"
  - "src/Modules/BECore/UI/UIStack*"
  - "src/Modules/BECore/UI/UISegmented*"
  - "src/Modules/BECore/UI/UIToggleComponent*"
  - "src/Modules/BECore/UI/UISwitchComponent*"
  - "src/Modules/BECore/UI/UISliderComponent*"
  - "src/Modules/BECore/UI/UITextFieldComponent*"
  - "src/Modules/BECore/UI/UIDropdown*"
  - "src/Modules/BECore/UI/UIProgressBar*"
  - "src/Modules/BECore/UI/UIVars*"
  - "src/Modules/BECore/UI/UIStrings*"
  - "src/Modules/BECore/UI/UIDocument*"
  - "src/Modules/BECore/UI/UIScreenContent*"
  - "src/Modules/BECore/UI/UIAttributeIO*"
  - "src/Modules/BECore/UI/UIValueText*"
  - "src/Modules/BECore/UI/UISprite*"
  - "src/Modules/BECore/UI/UINineSlice*"
  - "tests/BECore/UIControls*"
  - "tests/BECore/UIStrings*"
  - "tests/BECore/UIVars*"
  - "tests/BECore/UIDocument*"
  - "**/*.ui.xml"
---

# UI controls, screens in XML, variables and strings

The module's contract: `src/Modules/BECore/UI/CLAUDE.md`; layout and the screen test: `ui-layout.md`.

## Writing a screen in XML

The elements and variants are reflected fields of `UICanvasComponent`, so a screen is data in `SceneConfig.xml` (or a node file, `Scene/CLAUDE.md`, "Node files"):

```xml
<component type="UICanvasComponent" space="Screen" scaleMode="ScaleWithScreen" referenceWidth="1280" referenceHeight="720" match="0.5" minScale="0.7" useSafeArea="true">
  <elements>
    <element type="UIPanel" name="Hud" x="16" y="16" width="240" height="120" color="0,0,0,160">
      <children>
        <element type="UIElement" name="Score" x="12" y="10" width="216" height="32" fontSize="28">
          <components><component type="UITextComponent" text="{#hud.score}: {score}"/></components>
        </element>
        <element type="UIElement" name="Reset" anchor="BottomRight" x="-12" y="-10" width="96" height="48">
          <components><component type="UITextComponent" text="{#hud.reset}" align="Center" verticalAlign="Center" wrap="false"/><component type="UIInputClicker" action="GameReset"/></components>
        </element>
      </children>
    </element>
  </elements>
  <variants>
    <variant when="orientation:portrait"><overrides><set element="Hud" anchor="Top" x="0" width="90%"/></overrides></variant>
  </variants>
</component>
```

- `type` is the class name in `AbstractFactory<UIElement>`; unknown → deserialize error, a plain `UIElement`.
- Style attributes are flat (`anchor`, `anchorMin`, `anchorMax`, `pivot`, `x`, `y`, `width`, `height`, `min*`, `max*`, `aspectRatio`, `aspectMode`, `margin`, `flex`, `direction`, `spacing`, `padding`, `wrapChildren`, `crossAlign`, `fontSize`, `visible`). A length is `220`, `220px` or `90%`; margins / padding one number or `l,t,r,b`; `anchorMin` / `anchorMax` / `pivot` two numbers `x,y` (`0.65,0` or `65%,0`; a malformed one is reported and leaves the shorthand's); a color `r,g,b,a`, `#RRGGBB[AA]` or a theme token `@name` (any colour attribute, also the colour inside `shadow`, `glow`, `textOutline`, `textShadow`; `UIColor::token`, `UIThemes`; a malformed name is reported like a malformed colour). The reflected fields are `visible` and `inputEnabled`, not `enabled` (taken by factory vectors).
- `showOn="Touch"` on the canvas (default `Always`) keeps a screen of touch controls off a desktop (`src/Modules/BECore/UI/CLAUDE.md`, "Canvases").
- `opacity` (element and canvas, 0..1) fades a subtree: paint only, so layout, hit test and `ui_tree` are as at 1; hide with `visible`.
- Edge anchors: a side panel is `<element type="UIPanel" name="Side" anchorMin="0.65,0" anchorMax="1,1" margin="8"/>` (no `x`, `width`), a bar pinned to the bottom edge and 80% wide is `anchorMin="10%,1" anchorMax="90%,1" pivot="0.5,1" y="-16" height="56"`; a portrait variant moves it with `<set element="Side" anchorMin="0,0.6"/>` (`ui-layout.md`, "Edge anchors").
- A variant's `when` is `name:value;...` (`orientation`, `minAspect`, `maxAspect`, `minWidth`, ...). An override can set `visible`, `anchor`, `anchorMin`, `anchorMax`, `pivot`, `x`, `y`, `width`, `height`, `margin`, `region`, `direction`, `fontSize`, and is written even when equal to the default.
- `source="assets/ui/hud.ui.xml"` loads a `UIDocument` (`<ui><elements/><variants/></ui>`); its elements come first, the inline ones on top; only the inline part is saved back.
- Attribute names of style and control fields share one `<element>` and must not clash. Factory fields are declared `IntrusivePtr<UIElement>`.

## Controls

Each derives from `UIElement`, draws itself in `DrawSelf` in canvas units; `color` is a fill behind the content. Sprites come from `TextureLibrary` by name. **A text, a picture, a button, a toggle and a slider are not classes** (`UILabel`, `UIImage`, `UIButton`, `UIToggle`, `UISlider` are removed; the old files are moved by `tools/migrate`): they are a plain `UIElement` with the components of "Components" below. A control is a class only when it holds behaviour a component does not: a panel, a stack, a choice group, pages, a window layer, a dropdown, a progress bar.

| Type | Fields | Behavior |
|------|--------|----------|
| `UIElement` | `cornerRadius`, `border*`, `gradient*`, `shadow`, `glow`, `highlight` | a box (flat unless set: `ui-shapes.md`) and children |
| `UIPanel` | `sprite`, `sliceBorder`, `spriteTint` | fill then sprite, nine-sliced with `sliceBorder`; `blocksInput` by default |
| `UIStack` | — | a stack container |
| `UISegmented` | `bind`, `disabled` | radio group over direct children that are options (`UIChoice::IsOption`: an element with a `UIInputClicker`): the segment whose `value` equals the variable is `selected`. **Every segment needs an explicit `height`**, also with `flex` (else it is a 0-high rect: not drawn, not clickable, skipped by the validator) |
| `UIPages` | `bind` | of its direct children one is shown, the one named like the variable, else the first visible (`ui-tabs-badges.md`, "Tabs") |
| `UIWindowLayer` | `dimColor`, `dimFade`, `preview` | of its direct children those that `UIWindows` has open are shown, in stack order over a dim (`ui-windows.md`) |
| `UIDropdown` | `bind`, `action`, `disabled`, `optionHeight`, `arrowColor` | a header that is the box of any element (with the shifts of a button) and a `UITextComponent` in its `components` (the font, colour and placeholder `text`; `fontSize` is the element's) over direct options (a popup; elements with a `UIInputClicker`): the text component draws left of the arrow (`GetComponentArea()`) and shows the caption of the option whose `value` equals the variable (`GetTextOverride()`), else its own `text`; a click on an option emits `ActionEvent(action, option value)` and closes the list. **Every option needs a height**: its own, else `optionHeight`, else the header's. The list opens under the header, above when it does not fit, else shifted into `contentBounds`; no scrolling |
| `UIProgressBar` | `bind`, `minValue`, `maxValue`, track / fill colors, `partShape` | read-only fraction of the width; anything that is not a number in range is 0; takes no input. `partShape="Round"`: pill track and fill |
| `UIScrollView` | `scrollAxis`, `snap`, `scrollBar`, `thumbColor` | content larger than the box, shown shifted along one axis (`ui-scroll.md`); `blocksInput` by default |
| `UIListView` | `bind`, and those of `UIScrollView` | a list or a grid of many items, only those in view alive, made from its first child, the item template (`ui-virtual-list.md`) |
| `UITable` | `bind`, `sortBind`, `sortAction`, `selectionBind`, and those of `UIScrollView` but `scrollAxis` and `snap`, which a table does not read | a header row (first child) over virtual rows made from the row template (second child), the cells in the header's columns (`ui-table.md`) |
| `UITreeView` | `bind`, `indent`, `arrowColor`, `selectionBind`, `selectAction`, `multiSelect`, `renameAction`, and those of `UIScrollView` | a tree of expandable rows, only those in view alive, made from its first child, the row template (`ui-tree-view.md`) |

- **A tooltip** is the text of a `UITooltipComponent`, shown by its canvas (`UITooltip`, not an element of the tree): a mouse resting on the button `kHoverDelay`, or a finger held on it `kLongPress`, which is then no click; it may hold `{#key}` and `{var}`. Give an icon-only button one so it says what it does.
- **A choice panel**: one `UISegmented` per choice in a modal canvas started hidden (`visible="false" modal="true"`): a dim, a plate, a row per choice, an OK button; a HUD button opens it with `SetVisibleByName`. Its groups read the variables on the first draw after it is shown. Five values and up, or long words: a `UIDropdown`.
- **Adding a control:** a `UIComponent` (`BE_CLASS`, `DrawSelf(renderer, owner)`, include the `.gen.hpp`), added to `UIComponentTest`'s round trip; a new control is a class only for behaviour no component can hold (a group, a popup).

## Components

A button is no class but a set of components on one `UIElement` (`<components><component type="..."/></components>`, `UIElement::components`, factory base `UIComponent`). Icon-only, captioned and icon-left buttons are all this. The HTML compiler (`ui-web.md`) and `tools/migrate` (steps 1 to 4) write the forms below; new content is written in them. A plain text is `UIElement` + `UITextComponent`, a picture `UIElement` + `UIImageComponent`; an icon beside a caption has no composed form above the caption (`iconPlacement="Above"` is gone).

An `ActionEvent` of a control names the canvas's node: the control passes `UIElement::canvasNode` of its element, which the canvas sets as it makes its draw list (`Events/CLAUDE.md`, "The node of an event").

| Component | Fields | Does |
|-----------|--------|------|
| `UIImageComponent` | `sprite`, `tint`, `hoverTint`, `pressedTint`, `disabledTint`, `stretch`, `material` | the sprite fitted, centred and proportional in the owner's rect (`UISprite::FitInto`); a transparent state tint is derived (`UIStateLook::ResolveTint`); `material` draws it with a sprite shader (`BECore/Renderer/Material/CLAUDE.md`, "A sprite shader") |
| `UITextComponent` | `text`, `font` (a file path, wins), `fontFamily` + `fontWeight` (a face of the `families` table of `TextConfig.xml`; the layout check measures with it), `textColor`, `align`, `verticalAlign`, `overflow` (`Ellipsis` default, `Clip`, `AutoFit`), `wrap`, `lineSpacing`, `minFontSize`, `textOutline` (`width,color`), `textShadow` (`offsetX,offsetY,color`), `hoverTextColor`, `pressedTextColor`, `disabledTextColor`, `selectedTextColor`, `fadeWhenDisabled` (the caption of a toggle: half alpha while disabled) | the text in the owner's rect (`GetComponentArea()`; a dropdown's header shows `GetTextOverride()`), at the owner's `fontSize` (24 when 0) x canvas scale in whole pixels; a transparent state colour leaves `textColor`; measured by `CheckContent`. The outline and the hard shadow are UI units x scale, paint only (never measured, cut by `Clip`), faded with a disabled caption |
| `UIInputClicker` | `action`, `value`, `disabled`, `stateLook` | a click emits `ActionEvent(action, value)`; makes the element `IsInteractive()` (hit target, touch size, `ui_click`) and gives its box the state look (`stateLook="false"`: the box stays still); a disabled one still takes the click |
| `UIWindowButtonComponent` | `open`, `close` | a click closes the window `close`, then opens `open`, unless the element is disabled; makes it `IsInteractive()`, the state look is the clicker's (`ui-windows.md`, "Without code") |
| `UIStatesComponent` | `bind` (`state:variable;...`) | named states of its element, on while their variable is `true` (`ui-states.md`) |
| `UITooltipComponent` | `text` | the tooltip of a hit-testable element (a clicker or `blocksInput`), not only of a clicker; it may hold `{#key}` and `{var}` |
| `UITransitionComponent` | `fade`, `scaleFrom`, `slideX`, `slideY`, `duration`, `hideDuration`, `ease`, `inputDuringTransition` | a fade / scale / slide when its element is shown or hidden; the authored `visible` stays the target (`ui-transitions.md`) |
| `UIToggleComponent` | `bind`, `action`, `onValue`, `offValue` | on the row of a toggle (a caption with a switch at the right; the whole row is the touch target): on when the variable equals `onValue` (`IsOn()`, the row's state `checked`); a click emits the opposite value (its own `action`: the clicker's stays empty) |
| `UISwitchComponent` | `trackColor`, `fillColor`, `thumbColor`, `partShape` | the track and the thumb in the rect of its element (`Round`: pill track, round thumb), on / off from the row's `checked`; the element is `height="100%" aspectRatio="1.25"` (`kAreaAspect`) |
| `UISliderComponent` | `bind`, `action`, `minValue`, `maxValue`, `step`, colors, `partShape` | a whole slider on one element with a clicker `stateLook="false"` (the plate stays still): horizontal; press and drag emit the value text under the pointer (only when it changes), snapped to `step`; a continuous slider (`step` 0) snaps to 1000 steps of its range, so the pool holds at most 1001 texts of it. The thumb is as high as the element, so height decides the touch check. `Round`: pill track and fill, round thumb |
| `UIBadgeComponent` | `bind`, `kind` (`Dot`, `Count`), `color`, `textColor`, `size`, `offsetX`, `offsetY` | a dot or a count over its element and the subtree, counted from the variables under `bind` (`ui-tabs-badges.md`, "Badges") |
| `UICounterComponent` | `bind`, `duration` | the `UITextComponent` beside it shows the number of the variable and rolls to a new one (`ui-tabs-badges.md`, "Counters") |
| `UITextFieldComponent` | `bind`, `action`, `placeholder`, `maxLength`, `filter`, `allowed`, font and colours | a line a person types into; the one control that writes its bound variable (`ui-text-field.md`) |
| `UIChartComponent` | `series`, `heatmap`, fixed ends, titles, `legend`, `grid`, colors | a chart of the named series and heat map grid the app feeds, drawn over the element's box; with `readout` it shows the value under the pointer, with `zoom` it takes the wheel and drags (`ui-charts.md`) |
| `UITouchStickComponent` | `axisX`, `axisY` (either may be empty), `deadzone` (0.2, radial, rescaled), `baseColor`, `knobColor` | an on-screen stick: feeds the two axes of the input map from the finger's offset to the centre (+y down, no longer than 1) while a pointer holds the element, also outside its rect; a mouse axis takes nothing |
| `UITouchButtonComponent` | `action` | an on-screen button: holds the action of the input map down while a pointer holds the element, also off its rect (`input:down`, one `ActionEvent` as it goes down); no click, its box shows the press |
| `UITouchLookComponent` | `sensitivity` (1; negative inverts) | a look area: the drag of the finger that holds the element, in canvas units, moves the mouse of the input map (every mouse axis reads it; the press moves nothing), also outside its rect; draws nothing; below the sticks and buttons it is meant to sit under |
| `UITableColumnComponent` | `sortKey`, `resizable` | on a header cell of a `UITable`: a click asks for a sort, a triangle shows its direction, a drag of its right edge resizes the column (`ui-table.md`) |

- **A held control** (the touch components, `UIComponent::HoldsPointer`) keeps each pointer that goes down on it, so several fingers hold several controls of one canvas at once, and it is no click, hover or scroll (`src/Modules/BECore/UI/CLAUDE.md`, "Canvases").
- **One component of each type per element:** `GetComponent<T>()` is the first, `AddComponent<T>()` returns the existing one, a second in a file is logged and dropped.
- **Order:** the element draws its box, then its components in list order, then its children, then what a component draws over the subtree (`DrawOverSubtree`: a badge). `OnClick` / `OnPress` / `OnDrag` and `CheckContent` reach the components with the owner as the argument; a subclass that overrides them is unchanged. A component that uses a drag of one direction says so with `ClaimsDrag`, else a scroll view around it takes it (`ui-scroll.md`). One that keeps state about what its owner shows drops it in `OnRecycled` (`ui-virtual-list.md`).
- **State** lives on the element: `hovered`, `pressed`, `selected`, `groupDisabled`, `IsDisabled()` (`groupDisabled` or the clicker's `disabled`) and the fills `hoverColor`, `pressedColor`, `disabledColor`, `selectedColor`; the box takes the state look only when a component says `GivesStateLook()` (the clicker) or the element is a `stateOwner` (a row of a tree view), so a `blocksInput` panel does not light up. Image and text have per-state variants of their own. `stateDuration` (seconds; -1 is `UISettings::stateTransition`, 0 off) eases the box, and the picture and text of the children, between states; a toggle's switch and a dropdown's arrow and list are not animated (a named state does ease the arrow, `ui-states.md`).
- **A child follows the button it is in:** an element that owns no state (`UIElement::OwnsState()`: a clicker, a held control, a `stateOwner` or a dropdown does) draws (and `GetVisualState()` says) in the state of its nearest ancestor that owns one, so the image of `<N>Icon` and the text of `<N>Caption` follow hover, press and disabled; the child is not hovered or hit, only drawn so. The selected bar takes its colour from the `UITextComponent` of the element or of the first child that has one.
- **A group child is a button.** The segments of a `UISegmented` and the options of a `UIDropdown` are composed buttons; `UIChoice` (`BECore/UI/`) says what an option is, its `value` (the clicker's), its caption (the `UITextComponent` of the element or of the first descendant that has one). The group sets `selected` and `groupDisabled` on them at run time; `selectedColor` is the element's, the bar takes the caption's colour. A dropdown option has `value` and no `action` (the dropdown emits it):
  ```xml
  <element type="UISegmented" name="Language" bind="language" height="48" direction="Horizontal" spacing="4">
    <children>
      <element type="UIElement" name="LanguageEn" flex="1" height="48" color="70,70,100,255" selectedColor="110,130,200,255">
        <components><component type="UITextComponent" text="English" align="Center" verticalAlign="Center" wrap="false"/><component type="UIInputClicker" action="SettingsLanguage" value="en"/></components>
      </element>
    </children>
  </element>
  ```
- **A stack child with `aspectRatio` and one side given gets the other** (`height="50%" aspectRatio="1"` is a square as high as half the stack), which is how an icon is written next to a caption.
- **Icon and caption together** are two children of a stack (an image element and a text element), the clicker on the stack: the target is the rect of the stack, never a picture. `ui_tree` and `ui_click` answer a composed element as a button, with `text` and `icon` taken from the children (`ui-control-api.md`).
- **The two icon forms** (the HTML compiler and the migration step write exactly these, `<N>` the name of the button; children have no name when it has none): *icon only*, one child `<N>Icon` with `UIImageComponent` (`tint` is `iconTint`, else the `textColor` of the button, else white), `anchor="Center" width="60%" height="60%" aspectRatio="1"` (the square that fits; `UIImageComponent::kIconOnlyShare`); *icon left of a caption*, the button is `layout="Stack" direction="Horizontal" padding="8,0,0,0" spacing="6" crossAlign="Center"` (`UIImageComponent::kIconPadding`, `kIconGap`) with `<N>Icon` (`height="50%" aspectRatio="1"`) and `<N>Caption` (`flex="1" height="100%"`, the `UITextComponent` and the `fontSize`). A variant that changes the font size of such a button is a `<set>` for `<N>Caption`. An icon above the caption has no composed form yet.

```xml
<element type="UIElement" name="Play" layout="Stack" direction="Horizontal" padding="8,0,0,0" spacing="6" crossAlign="Center" width="200" height="48" color="40,60,90,255" cornerRadius="8">
  <components><component type="UIInputClicker" action="Play"/><component type="UITooltipComponent" text="{#tip.play}"/></components>
  <children>
    <element type="UIElement" name="PlayIcon" height="50%" aspectRatio="1"><components><component type="UIImageComponent" sprite="icons.play"/></components></element>
    <element type="UIElement" name="PlayCaption" flex="1" height="100%" fontSize="24">
      <components><component type="UITextComponent" text="{#menu.play}" align="Center" verticalAlign="Center" wrap="false"/></components>
    </element>
  </children>
</element>
```

A toggle is a row of a caption and a switch, the whole row the touch target; a slider is one element. Both carry their own `action`; the clicker is there for `disabled`, hover and press:

```xml
<element type="UIElement" name="Sound" height="56" layout="Stack" direction="Horizontal" spacing="8" crossAlign="Center">
  <components><component type="UIInputClicker"/><component type="UIToggleComponent" bind="soundOn" action="SetSound"/></components>
  <children>
    <element type="UIElement" name="SoundCaption" flex="1" height="100%"><components><component type="UITextComponent" text="Sound" verticalAlign="Center" wrap="false" fadeWhenDisabled="true"/></components></element>
    <element type="UIElement" name="SoundSwitch" height="100%" aspectRatio="1.25"><components><component type="UISwitchComponent"/></components></element>
  </children>
</element>
<element type="UIElement" name="Volume" height="56"><components><component type="UIInputClicker" stateLook="false"/><component type="UISliderComponent" bind="vol" action="SetVolume" maxValue="10" step="0.5"/></components></element>
```

A caption colour other than white comes with an explicit `trackColor` / `thumbColor` (the switch cannot see the caption; the step and the compiler write them). `State::checked` reaches the row's children like `hovered`; no box or tint reads it.

## Variables and strings

- **`UIVars`** (`CoreManager::GetUIVars().Set("score"_intern, 120)`): name → text, a version that never goes back; `{name}` in a label is replaced, an unset one, and a name nobody ever set, is empty (`Expand` only looks a name up, it never interns), `{{` / `}}` are literal braces. A variable set by `Publish` mirrors content (`sheet.<Sheet>.<name>`, `Values/Sheet/CLAUDE.md`): `Clear()` keeps it and a state dump leaves it out.
- **From a script:** `bagi.vars.get` / `bagi.vars.set` (`LuauHost/CLAUDE.md`, "Script API"); no control root does it.
- **`UIStrings`** (`config/UIStrings.xml`: `<UIStrings default="en"><language id="en"><string key="menu.start" text="Start"/>...`): `{#key}` resolves in the current language, then the default; **a missing key shows as the key** and is recorded once in `GetMissing()`. Strings resolve first, variables second, so a translation may hold `{score}`; a literal `{#x}` is `{{#x}}`. `SetLanguage(id)` is false and changes nothing for an unknown id. `Remove(language, key)` takes one string back (an editor's delete or rename; the language stays). Problems of the file are warnings; the rest loads.
- **Plural forms:** in place of `text` a string has the attributes `zero one two few many other` (CLDR cardinal categories), and `{#key|var}` picks the form by the number in the `UIVars` variable `var`; the form shows that number itself (`few="{score} очка"`). A language answers when its string is a plain `text` or has the form that its own rules give the number, else the default language is asked, then the key shows. No number (no parameter, the variable unset or not `[-+]digits[.digits]`) and `Find()` take `other`; `Resolve()` chooses only in its overloads that take the `UIVars`. The known languages are the table of `UI/UIPlural.cpp`: any other never answers with forms. A key has no `}` and no `|`.
- **Derived values of a screen** (`Values/Derived/CLAUDE.md`): an app keeps one `Context` as a member and a `Derived` per text, list or layout, with no version key of its own. `UIAmbient::Declare(decl)` adds the levels `language` (`UILanguageView`, owned by `UIStrings`: `language.language`, `language.defaultLanguage`) and `window` (`UIWindowView`, owned by each `UICanvasComponent`: `window.outputWidth`, `pixelDensity`, `safeArea`, ...); `UIAmbient::Fill(context, levels, strings, canvas.GetWindowView(), canvas.GetWindowVersion())` puts them in once, not per frame. The language counter is the `UIStrings` version (a changed string moves it too: versions are per level); the window counter moves exactly when the canvas lays out for another `UILayoutContext` (its first layout counts). `UIVars::GetVersionCounter()` is for `DerivedReads::AddSource`, since variables belong to no level.
- **Cost:** a label re-expands (`UITextPainter`'s `Derived<String>`, declared again when the `text` changes) only when its `text`, the `UIVars` version or (for a text with `{#`) the `UIStrings` version moved, and lays out again only when the result changed. A language switch rewords every label at the next draw; the control API and ids stay language-free.

## Themes

- **`UIThemes`** (`CoreManager::GetUIThemes()`, `config/UIThemes.xml`, an app ships the file, the engine none): `<UIThemes default="light"><theme id="light"><color name="primary" value="#33aa66"/></theme>...</UIThemes>`; `value` is any colour text form. A token name is `[A-Za-z][A-Za-z0-9_-]*` (also a CSS custom property name). `SetTheme(id)` is false and changes nothing for an unknown id; a theme that lacks a token the default has shows the default's colour (like strings). Problems of the file are warnings; the rest loads.
- **`color="@primary"`** in any colour attribute (also inside `shadow`, `glow`, `textOutline`, `textShadow`). The element keeps the token and **resolves it when it is drawn** after the table's version moved, so `SetTheme` recolours the open screen at the next frame with no tree edit. **A token assigned in code needs `ResetTheme()` on the element.** A save writes `@name` back.
- **From a script and bindings:** `bagi.theme` and `ui.SetTheme(name)` switch the theme. A script reads an element's colour whole (`{r, g, b, a, token}`) and writes `"@primary"`, a literal text or such a table, which needs no `ResetTheme()`.
- **An unknown token** draws magenta (`kMissingTokenColor`), is logged once and is in `GetMissing()`; never silent, never a crash. The HTML + CSS front-end writes `var(--name)` as `@name` (`ui-web.md`).
- **Not tokens:** fonts and the shape values (corner radius, border width, shadow offsets): a literal stays a literal.
- **Test:** `ForEachTheme(themes, check)` and `ExpectThemesComplete(themes)` (`tests/Common/UIThemeTestSupport.h`); `UIThemeScreenTest` is the template (a screen per theme, the matrix, the fit, a text-against-plate contrast ratio, no missing token).
- `<contrast text="text" on="panel" min="4.5"/>` children of `<UIThemes>` (not of a theme) declare which text token has to stand out on which plate token (`min` 1..21, default 4.5, `UIThemes::GetContrastPairs()`, `GetContrast(theme, pair)`, ratio by `UIContrast.h`); drawing ignores them, the engine's editor and an app's checks use them, and the engine ships none.
