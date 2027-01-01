# Bindings: behaviour written as data

A bindings document says "on this event, when this holds, call this method", which is how an app without C++ reacts to its buttons. It is an XML file `config/<Name>.xml` of the app. A node with a `BindingsComponent` whose `document` is `<Name>` runs it while the app plays, not while the scene is edited.

## Add a rule
<!-- keywords: add rule, add binding, doc_list_insert, bindings document, doc_save, link -->

`doc_list(scope="app")` names the document (`config:<Name>`); `doc_open(path="config/<Name>.xml")` opens it if the list does not show it open. `doc_list_insert(document="config:<Name>", path="bindings", value={"id": "OnPlay", "on": "ActionEvent", "when": "event.action == 'Play'", "call": "ui.SetVarInt", "args": "'score', 1"})` adds a rule at the end (`when` is optional); `machines` takes a machine the same way. `doc_set` changes one attribute (`machines[0].states[0].transitions[0].to`), `doc_save(document="config:<Name>")` writes the file.

A label that shows the variable, on the node of a canvas: `scene_list_insert(node="<canvas>", component="UICanvasComponent", path="elements", value={"type": "UIElement", "name": "Score", "anchor": "Top", "y": "40", "width": "320", "height": "64", "components": [{"type": "UITextComponent", "text": "{score}", "align": "Center"}]})`, then `scene_save()`.

- A document that does not link is refused at doc_save: `save_failed`, the message reads `Bindings 'the document': <where>: <what>` and the file stays as it was. content_validate lists the same problem.
- A save writes the edited element whole, so the layout of its lines is the serializer's, not the file's.
- `context` and `formulas` are read and put whole, as objects in their order: doc_put(document=..., path="context", value={"ui": "BindingUi", "flash": "AnimationPlayerComponent"}), and `formulas` as `{"name": "expression"}`. A put is refused when the formulas would no longer check against the context; a rule that uses a level that went is refused at doc_save.
- A new document is doc_open(path="config/<Name>.xml", create="bindings"): it names the level `ui` and has no rules. Set `document` of a BindingsComponent to `<Name>` to run it.

## Grammar
<!-- keywords: bindings, grammar, event, call, handler, xml, state machine -->

The root is `<Bindings>`, with these children in this order:

- `<context .../>`: each attribute names an object the rules use and gives its type, for example `ui="BindingUi"`.
- `<formulas>` (optional): `<formula name="..." expr="..."/>`, a named expression.
- An expression may call `min`, `max`, `clamp`, `abs`, `lerp`, `select` and the conversions `int`, `int64`, `float`, `double`; and, on a `float` or `double` only, `floor`, `ceil`, `round`, `sqrt`, `pow`, `exp`, `log` (natural), `log10`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan` and `atan2` (y first, then x), angles in radians. A formula cannot take one of these names.
- `<bindings>` (optional): rules `<binding id on when call args/>`.
  - `on`: an event type, or `object.member` for an event of an object. A button emits `ActionEvent`, whose `event.action` and `event.value` are those of its `UIInputClicker`. list_types(query="Event") finds the event types by name.
  - `when` (optional): a condition with `==`, `!=`, `<`, `<=`, `>`, `>=`, `&&`, `||`, `!`, arithmetic and text in single quotes. In XML write `&&` as `&amp;&amp;` and `<` as `&lt;`.
  - `call`: `object.Method`. `args`: one expression per parameter, separated by commas.
- `<machines>` (optional): `<machine id initial>` holds `<states>` of `<state id>`, each with `<enter>` and `<exit>` actions (`<action call args when/>`) and `<transitions>` (`<transition to on when/>`, with `on`, `when` or both).

A document with any mistake is refused as a whole, and the app's log says where and why.

## What can be called
<!-- keywords: bind button, scene switch, call a method, app.ShowScene, what can be called -->

- An object of type `BindingUi`, by convention `ui`, works on the scene of the component: `ui.SetCanvasVisible` (node, visible), `ui.SetElementVisible` (element, visible), `ui.SetVar` (name, value), `ui.SetVarBool`, `ui.SetVarInt`, `ui.SetVarFloat`, `ui.SetVolume` (bus, level), `ui.SetMuted` (bus, muted), `ui.SetTheme` (theme), `ui.TakeBack`, `ui.Act` (action, value), `ui.OpenWindow` (window), `ui.CloseWindow` (window), `ui.QueueWindow` (window, value), `ui.ClearWindows`: a window is a child of a `UIWindowLayer` element of a UI, by its name, and `on="UIWindowClosedEvent"` hears a close (`event.window`). A text `{name}` in a UI shows the variable. A new project's document declares `ui`. An older one may not, and no tool adds it: its rules cannot call `ui`, and a script still sets variables.
- A component type, for example `anim="AnimationPlayerComponent"`: the first such component on the node, else the first in the scene. describe_type(name) lists its methods.
- In a data-only app, `app="ProjectGame"`: `app.ShowScene` with the scene name in single quotes shows that scene. A C++ app has no `ProjectGame` (`describe_type` answers `unknown_type`), and its own type is the one `editor_state` calls `appType` while it plays.

## Sound, themes, Back
<!-- keywords: bindings sound, volume, mute, SetTheme, BackEvent, back button, dark theme -->

- `ui.SetVolume` takes `master`, `sfx`, `music` or `ui` and the slider position 0 to 1 (clamped), `ui.SetMuted` the same names and `true` or `false`, `ui.SetTheme` a theme of `UIThemes.xml` (topic `scripts`, recipe "A dark theme with tokens"). A control sends text, so `args="'music', event.value"` passes it on.
- A rule reads them as fields: `ui.theme`, `ui.masterVolume`, `ui.sfxVolume`, `ui.musicVolume`, `ui.uiVolume`, `ui.masterMuted`, `ui.sfxMuted`, `ui.musicMuted`, `ui.uiMuted`. `ui.SetVarFloat` with `args="'music', ui.musicVolume"` shows a level on a slider bound to `music`. Nothing is kept between launches.
- `on="BackEvent"` is the Back of a phone that no text field and no window took. `ui.TakeBack` takes it; a Back that nobody takes quits the app. A state machine takes it only where there is something to leave: here a transition from the settings page does, and the exit action takes the Back.

```xml
<state id="settings">
  <enter><action call="ui.SetVar" args="'page', 'settings'"/></enter>
  <exit><action call="ui.SetVar" args="'page', 'home'"/><action call="ui.TakeBack"/></exit>
  <transitions><transition to="home" on="BackEvent"/></transitions>
</state>
```

## Examples
<!-- keywords: bindings example, button to scene, tween, state machine example -->

Two buttons that switch scenes, for a data-only app; each scene holds a `BindingsComponent` with this document:

<!-- include: tools/player/projects/sample/config/SampleBindings.xml -->

A state machine that follows a toggle and writes a variable:

<!-- include: tools/demo/config/DemoBindings.xml -->

## Who sets a text variable
<!-- keywords: text variable, score, UIVars, {score}, SetVar, label value, who sets -->

A text `{score}` in a label shows the variable `score`, and it is empty while nobody has set it. It is set by a binding (`ui.SetVar`, `ui.SetVarInt`), by a Luau script (`bagi.vars.set`) where this server has script tools, by a C++ app's own code, and by a text field bound to that name, which writes what is typed. A toggle and a slider never set theirs: they show it and send an `ActionEvent` that a rule or a script answers. A data-only app (`ProjectGame`) has no code of its own, a C++ app does (topic `start`, recipe "Which app is open"). A binding can answer an action with `ui.SetVar` in either kind, once its document exists; but you cannot change a C++ app's code, so when the variable it shows is never set there, say so to the person. Where there are script tools, the topic `scripts` has a settings screen made of these controls (recipes "A settings screen").
