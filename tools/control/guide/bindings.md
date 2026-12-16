# Bindings: behaviour written as data

A bindings document says "on this event, when this holds, call this method", which is how a game without C++ reacts to its buttons. It is an XML file `config/<Name>.xml` of the game. A node with a `BindingsComponent` whose `document` is `<Name>` runs it while the game plays, not while the scene is edited.

No tool writes rules: the document is written as a file. A client without file access cannot add a rule, only point a `BindingsComponent` at a document that exists.

## Grammar
<!-- keywords: bindings, grammar, event, call, handler, xml, state machine -->

The root is `<Bindings>`, with these children in this order:

- `<context .../>`: each attribute names an object the rules use and gives its type, for example `ui="BindingUi"`.
- `<formulas>` (optional): `<formula name="..." expr="..."/>`, a named expression.
- `<bindings>` (optional): rules `<binding id on when call args/>`.
  - `on`: an event type, or `object.member` for an event of an object. A button emits `ActionEvent`, whose `event.action` and `event.value` are those of its `UIInputClicker`. list_types(query="Event") finds the event types by name.
  - `when` (optional): a condition with `==`, `!=`, `<`, `<=`, `>`, `>=`, `&&`, `||`, `!`, arithmetic and text in single quotes. In XML write `&&` as `&amp;&amp;` and `<` as `&lt;`.
  - `call`: `object.Method`. `args`: one expression per parameter, separated by commas.
- `<machines>` (optional): `<machine id initial>` holds `<states>` of `<state id>`, each with `<enter>` and `<exit>` actions (`<action call args when/>`) and `<transitions>` (`<transition to on when/>`, with `on`, `when` or both).

A document with any mistake is refused as a whole, and the game's log says where and why.

## What can be called
<!-- keywords: bind button, scene switch, call a method, game.ShowScene, what can be called -->

- An object of type `BindingUi`, by convention `ui`, works on the scene of the component: `ui.SetCanvasVisible` (node, visible), `ui.SetElementVisible` (element, visible), `ui.SetVar` (name, value), `ui.SetVarBool`, `ui.SetVarInt`, `ui.Act` (action, value). A text `{name}` in a UI shows the variable.
- A component type, for example `anim="AnimationPlayerComponent"`: the first such component on the node, else the first in the scene. describe_type(name) lists its methods.
- In a data-only game, `game="ProjectGame"`: `game.ShowScene` with the scene name in single quotes shows that scene. A C++ game has no `ProjectGame` (`describe_type` answers `unknown_type`), and its own type is the one `editor_state` calls `gameType` while it plays.

## Examples
<!-- keywords: bindings example, button to scene, tween, state machine example -->

Two buttons that switch scenes, for a data-only game; each scene holds a `BindingsComponent` with this document:

<!-- include: tools/player/projects/sample/config/SampleBindings.xml -->

A state machine that follows a toggle and writes a variable:

<!-- include: tools/demo/config/DemoBindings.xml -->

## Who sets a text variable
<!-- keywords: text variable, score, UIVars, {score}, SetVar, label value, who sets -->

A text `{score}` in a label shows the variable `score`, and it is empty while nobody has set it. Who sets it depends on the kind of game (topic `start`, recipe "Which game is open"): in a data-only game a binding (`ui.SetVar`, `ui.SetVarInt`) or a Luau script, where this server has script tools; in a C++ game its own code does. A binding can answer an action with `ui.SetVar` in either kind of game, once its document exists; but you cannot change a C++ game's code, so when the variable it shows is never set there, say so to the person.
