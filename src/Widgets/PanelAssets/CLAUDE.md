# Panel assets in the editor

The editor half of "panels as data": it draws a `PanelAsset` (`config/panels/<Name>Panel.xml`) on ImGui and hosts it as a widget. The format, the loader, the sources and the reads of a bound value are the pure half, `src/Modules/BECore/Widgets/PanelAssets/CLAUDE.md` (read it first); what a field of an element means is the comment of its class in `PanelElements.h`. Editor only. Each shipped asset's model and slots are in the folder of its panel (`.claude/rules/widgets-module.md` lists them).

## The interpreter

`PanelInterpreter::Prepare(asset)`, once per asset change, parses every binding text into a `PreparedElement` tree (parsing allocates); `Draw` walks it inside the window the caller has begun and allocates nothing in a steady frame. Keep `CanDraw` in step with `KindOf` when a kind is added: the test of the shipped panels uses it.

- **A click is noted, then emitted.** `Draw` only notes the command and argument in `PanelDrawResult`; the host emits `EditorCommandEvent` after the walk, because a command may change the list being walked. One click per frame is kept, the last.
- **Ids are the asset's.** The element `id` is pushed around every element, and the row index and column `id` around every table cell, so the control API's lookup by name finds a control by the ids of the file (a child and a popup are their own ImGui windows, so ids chain from them). The window is `<title>###<asset id>`. A titled control is labelled `<icon> <text>###<id>`, so a changing text keeps its ImGui id; a `Selectable` cell is `<text>##select`.
- **A read that fails is a `?`**, never an error: a gone source or a wrong path is what a hot-reloaded asset shows while it is edited. An unreadable condition counts as true for `visible` and `enableWhen`, so a broken binding is seen, but leaves a popup closed, so it cannot open a modal that blocks the editor.
- **Controls emit no command.** A checkbox, combo, number or radio writes the bound field the moment ImGui reports a change (`PanelBindingWriter`); the model reads it in its next `Update`. A disabled control writes nothing.
- **Open state and requests.** A section's `openBind` and a tab's `selectedBind` are written whenever the field reads otherwise (a failed read writes nothing) and never drive the widget. A tab that is not drawn writes nothing, so a model clears its own copy when its panel closes. `selectRequestBind` is a request: a tab drawn while it reads true is selected and writes it false, so one made while the panel is closed is answered when the tab first draws.
- **Popups and dropdowns.** A `PanelPopup` is a modal that opens on the rising edge of its condition and closes when it reads false, one frame after a click that clears it. ImGui never closes a modal on Esc, so the interpreter does, on Esc or Android's Back (`Widgets/EditorLayout/CLAUDE.md`, "The editor in an APK"), only with a `closeCommand`: a dialog that asks something names one. A `PanelDropdown` is ImGui state with no model bool.
- **Input.** A bound field that is not a `String` reads fine and ignores the edit. A field with a `commitCommand` is still written at every change, so that command is the model's "save now"; with a `submitCommand` too, Enter submits.
- **Tables.** With `scrollRows`, a clipped row is not drawn and the control API does not find it.
- **Menus** draw only where a menu bar or a popup is current, else `?`, because the interpreter cannot see the caller's `BeginMenuBar` otherwise. A `PanelMenu` with a `category` lists, after its explicit children, the `inMenu` rows of that `EditorCommandCategory` the host offers. `Prepare` resolves them once (`IsEditorCommandAvailable` may allocate), so a host change needs a new `Prepare`; such a menu with nothing to list is not drawn. The chord text comes from `PanelChordTextRegistry`, installed by the host: the format knows no hotkey map.
- **Row `align="Center"`** uses the width the children took the frame before, so the first frame draws at the start.
- **Slots.** A `PanelSlot` calls the drawer registered under its name in `PanelSlots` (the global one unless the caller passes its own), inside the element's id scope; an unknown name draws `?`.

## The widget and the models

`AssetPanelWidget` (`<widget type="AssetPanelWidget" asset="FileChangesPanel"/>`) reads the asset through `PanelAssetHolder`, checking its command and model names. A bad reload shows a banner above the last good asset; a first load that failed opens the window with the banner alone.

- **Title.** With `titleBind` the title is made again only when the text changes; the id after `###` never does, so the saved layout and the control API's lookup hold. ImGui keeps the window's `Name` of its first title, so a test reads `GetWindowTitle()`.
- **Fade.** A closing `Docked` or `Floating` window is already closed to commands and models (`src/Widgets/Feedback/CLAUDE.md`, "Motion").
- **Window kinds** are described in `PanelAsset.h`. A `Dialogs` host shows no reload banner. An app with its own `config/WidgetsConfig.xml` lists the dialog assets itself.
- **Models.** A `<source>` with a `model` is one `IPanelModel` (created by class name) in the widget's own `PanelDataSources`; its hooks are the contracts of `IPanelModel.h` (`OnFocusGained` is where a model takes the undo target, `Widgets/EditorLayout/CLAUDE.md`, "Undo targets"). A reload keeps the instance whose source name and model class did not change, so its state survives an edit of the file. **The reload is deferred** to `Update` or the end of the running command: applying the panel's own file inside a model's command could drop the model that is running.
- **Commands.** The asset's `command` toggles the panel; any other `EditorCommandEvent` reaches the models' `RunCommand` **only while the panel is open** (the first that returns true takes it). A button names a row of the command table (`EditorCommands.cpp`) or a command of the active app's `AppEditorTools` (`<prefix>.<name>`). Names are checked against the registry of that moment (again when it changes), which is empty while the scenes are edited, so an app's panel shows its banner until an app that registers the command is active. An app's command is run by `AppCommandRunner` (`AppPanel/CLAUDE.md`, "App commands"), which ignores the `argument`.
- **Models of an app** are `BE_CLASS` models found by name like the engine's (example: `.claude/rules/games-editor-tools.md`).

**Bars.** An asset with `window="Bar"` (menu bar, toolbars) has no window: its `Update` runs the models and keeps it registered in `PanelBarsRegistry` under the config name, and the C++ window that holds the bar calls `PanelBarsRegistry::Draw("<config name>")` inside its own `BeginMenuBar` or a child. The `open` flag is forced true and `command` ignored. The widget is listed **before** that window in `WidgetsConfig.xml`, so its models update first. A name nobody registered draws nothing; a bad reload is one error line above the bar.

**Editor host.** A model that needs the layout widget's per-user state asks `EditorLayoutHostRegistry` for the `IEditorLayoutHost` in each call and never holds it.

**The registry of panels.** An asset that read once joins `PanelControlRegistry` (`PanelControl.h`), through which `editor_panels` and `editor_panel_set` read and write the fields the asset names (`.claude/rules/control-editor-api.md`).

A new panel is a file `config/panels/<Name>Panel.xml`, a model class when it needs data or commands, its commands in the table, and one `<widget>` line in `config/WidgetsConfig.xml`.
