---
paths:
  - "src/Modules/Apps/src/Apps/AppEditorTools*"
  - "src/Widgets/AppPanel/**/*"
  - "tests/BECore/AppEditorTools*"
  - "tests/BECore/AppCommandForm*"
  - "tests/BECore/AppEditorCommands*"
  - "tests/BECore/AppEditorPanels*"
  - "src/Widgets/EditorLayout/ComponentCategories*"
---

# An app's editor commands, debug panels and component categories

An app adds cheat commands, debug panels and component categories to the editor without the engine knowing it: it overrides `IApp::RegisterEditorTools` and fills the `AppEditorTools` it is given (`Apps/AppEditorTools.h`). `AppManager` owns that registry (`GetEditorTools()`), and the editor reads it. All of it, the hook included, exists only with `BE_WITH_EDITOR`.

## What an app registers

- **A command** (`AppToolCommand`): `name`, `title` (empty: the name), `summary`, parameters (`name`, `type`: `String`, `Integer`, `Number`, `Boolean` or `Json`, `required`, `description`) and the callback. The callback has the contract of `IControllableApp::PerformAction`: it writes exactly one value (`Null()` for nothing to say) and returns success, or returns an error and what it wrote is dropped.
- **A panel** (`AppToolPanel`): `id`, `title` (empty: the id) and the draw callback. The registered entry adds `open`, true at first.
- **A category** (`AppToolCategory`): `name` (`[a-z0-9-]+`, what its components write in `BE_CLASS(..., CATEGORY=<name>)`) and `color` (give the alpha too: a default `Color` is fully transparent). The editor tints the hierarchy icon and the selection outline of a node with it (`.claude/rules/widgets-module.md`, "Editor look"). A built-in name (`kBuiltInComponentCategories`) cannot be taken. The colour shows only while the app is active: while the scenes are edited its components draw neutral.

## The editor

The command palette lists `<App>: <title>` for a command (one with parameters opens a form) and `<App>: Panel <title>` for a panel, which the editor's list of all panels ("All") holds too. A panel is a dockable window in the Editor run mode only; the draw callback is called between its `ImGui::Begin` and `ImGui::End`, only while the window shows, so it draws the content and leaves the ImGui stacks as it found them. The window is kept in layouts by the prefix and the panel id. Details: `src/Widgets/AppPanel/CLAUDE.md`.

An app may also describe a panel as an asset instead of C++ (`src/Widgets/PanelAssets/CLAUDE.md`): its button names the app's command by the method id, and its model is a `BE_CLASS` of the app (an `IPanelModel`, found by name like the engine's). The asset is listed in the app's own `config/WidgetsConfig.xml` as an `AssetPanelWidget`.

**A document is not a tool.** What a person opens, saves and undoes (a map, a level) is edited while the scenes are, when this registry is empty: it is an `IAppDocument` of its own, with its commands (`<kind>.<name>`) and panel assets (`src/Widgets/AppDocuments/CLAUDE.md`).

## Names

A command is the control method `<prefix>.<name>`, listed by `list_methods` with its parameters, in every run mode of an editor build. The prefix is the app's name in ASCII lower case with every other byte outside `[a-z0-9_]` as `_`; no engine method has a dot, so a command cannot shadow one. Command names, panel ids and parameter names are `[A-Za-z0-9_]+`. A bad or repeated one, a missing callback, an app whose name is empty and a registration while no app is activated are refused with one error line, never an assert. A category needs no prefix, so it is accepted from an app with an empty name too.

## Arguments

The engine checks the declared parameters before the callback, for a control request and for `AppEditorTools::Invoke` alike: a missing required one or a wrong type (`null` too, a number that is not finite too) is `invalid_params` naming it; `Json` takes any value; an undeclared key is ignored. So a callback reads a declared required parameter without a second check, with the readers of `ControlParams.h`. A client still decides the values: check their range. `Invoke` leaves one check to its caller, that the callback wrote a complete value.

## Lifetime

- `SwitchTo` clears the registry before the old app's `Stop()` and calls the new app's hook after its `Start()`; `Shutdown` and a Stop of the play session clear it before `Stop()`. The hook runs on every activation and nothing is carried over. A no-op switch and `ResetActive` leave the registry alone.
- **While the scenes are edited the registry is empty** (an editor starts so): no app is active, so a command is reached only during a Play, and the categories an app declares exist only then.
- A registration is accepted in the hook and later while that app is active; `Start()` is too early. The registry cannot tell who calls, so an app that registers later does it only while it is the active one.
- A callback may switch the app, which removes its own entry while it runs. Whoever calls a callback holds the entry's `IntrusivePtr` for the whole call and keeps no iterator over the lists across it, and nobody calls a callback of an entry that left the registry. `GetVersion()` grows on every change: a reader keeps a copy of the lists and rebuilds it when the number moves.

## Recording

A command is not written into a session recording: the engine cannot know whether it changes the state. A command that does goes through `ControlledReset`, `ControlledAction` or `ControlledSetState` (`Apps/AppControl.h`), or a recording does not replay (`apps-replay.md`).

## How an app follows

The override is guarded as the declaration is, or a build without the editor does not compile.

```cpp
// MyGame.h
#if BE_WITH_EDITOR
    void RegisterEditorTools(AppEditorTools& tools) override;
#endif

// MyGame.cpp, with <Apps/AppEditorTools.h> and <Apps/AppControl.h>
#if BE_WITH_EDITOR
    void MyGame::RegisterEditorTools(AppEditorTools& tools) {
        AppToolCommand deal;
        deal.name = "deal";
        deal.title = "Deal a seed";
        deal.params = {{"seed", AppCommandParamType::Integer, true, "The seed of the deal"}};
        deal.run = [this](JsonView arguments, JsonWriter& result) -> std::expected<void, ControlError> {
            if (auto reset = ControlledReset(*AsControllable(), arguments); !reset) {
                return reset;
            }
            result.Null();
            return {};
        };
        tools.AddCommand(std::move(deal));

        AppToolPanel hands;
        hands.id = "hands";
        hands.draw = [this] { DrawHandsPanel(); };
        tools.AddPanel(std::move(hands));

        tools.AddCategory({"cards", Color(220, 90, 90, 255)});
    }
#endif
```

A panel asset of an app (`config/panels/DealPanel.xml`), the model `DealPanelModel` being a `BE_CLASS` of the app with a reflected `String status`, and `<widget type="AssetPanelWidget" asset="DealPanel"/>` in the app's `config/WidgetsConfig.xml`:

```xml
<PanelAsset id="Deal" title="Deal" open="true">
  <sources>
    <item name="deal" model="DealPanelModel"/>
  </sources>
  <elements>
    <element type="PanelText" id="status" bind="deal.status"/>
    <element type="PanelButton" id="go" text="Deal" command="mygame.deal"/>
  </elements>
</PanelAsset>
```

The button's `command` is checked against the registry while the app is active and is run by `AppCommandRunner`. The asset's own `command` (the toggle) must be a row of the editor's table, so this one has none.

Tests: `AppEditorToolsTest`, and for the editor `ComponentCategoriesTest`, `AppEditorCommandsTest`, `AppCommandFormTest` and `AppEditorPanelsTest` (all in `tests/BECore/`, over the hook of `FakeControllableGame`).
