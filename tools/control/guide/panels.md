# The fields of the editor's panels

## What a panel holds
<!-- keywords: panel, fields, inputs, buttons, editor panel -->

A panel holds fields a person types into, and buttons. `editor_commands(id=...)` of a button row lists its panel's `inputs`, and the buttons run with `editor_command` (topic `commands`).

## Reading a panel
<!-- keywords: editor_panels, read a panel, list panels, controls, readouts, state, version -->

1. `editor_panels()` lists the panels you may use: `id`, `open`, `title`. A panel for the person alone (the chats, which run any program) is not listed, nor is one that names no field.
   `places` beside it is every panel of the layout: what the rail and the list of all panels show. `editor_command(id="view.movePanelLeft", argument=<id>)` (`movePanelBottom`, `movePanelRight`, `movePanelWindow`) opens a panel there and `view.pinPanel` / `view.unpinPanel` keep or drop its tab; read `places` again to check.
2. `editor_panels(id="StringTablePanel")` reads one: `controls` (`bind`, `kind`: text, bool, number or choice, `value`, `enabled`, `shown`, `help`, `min`, `max`, `values`), `readouts` (what it shows), `state` (what its buttons depend on, such as `strings.canSave`: a bool is a boolean, a text its text, a list `true` while it holds rows), `tables` and a `version`. `editor_panels(id=..., bind="strings.dirty")` reads one binding, a table's first rows too.
## Setting a field and pressing a button
<!-- keywords: editor_panel_set, set a field, press a button, bind, value, panel_closed -->

3. `editor_panel_set(id, bind, value)` sets a control as typing in it does: a string for a text or a choice (its text, never an index), a boolean for a check box, a number for a number (clamped to `min` and `max`). The answer is the value read back and the new `version`.
4. A button runs with `editor_command`. The panel has to be open, or it is `panel_closed`; the editor never opens one for you.

## Keyboard shortcuts
<!-- keywords: rebind, hotkey, shortcut, key binding, preferences, chord -->

With the Preferences window open (`editor_command(id="view.preferences")` shows and hides it), `editor_command(id="preferences.rebind", argument="scene.save Ctrl+Alt+S")` gives a command a chord; `preferences.clear` and `preferences.reset` with a command id remove it or bring the default back. A reserved chord changes nothing. A taken one leaves the Rebind popup open in its Conflict stage until `editor_command(id="preferences.swap")` gives it over or `preferences.cancelRebind` drops it. A refusal is read in `prefs.hotkeysMessage`.

## Refused fields and waiting
<!-- keywords: control_disabled, control_hidden, enabled, since, version, wait, panel field refused -->

A field that is `enabled: false` or `shown: false` refuses the write (`control_disabled`, `control_hidden`): the message names the state to change first. `editor_panels(id=..., since=<version>)` answers at once when the version differs, else waits a few frames and answers `{changed: false}`: use it after a button whose effect comes later, such as a long row (topic `commands`, "Long rows").

## Out of reach
<!-- keywords: out of reach, table cells, panel_denied, node name, layer, string table -->

Out of reach: a table's cells, and what a panel draws by hand (the string table's rows, the fields of a config or a node in Files and in an asset window, the sprite list). The panel and the document `config:UIStrings` are two editors of one file: the panel's Save is refused while the document has unsaved edits, so save or undo one before the other. Read those with `editor_state`, `doc_open`, `doc_snapshot` and the scene tools. The scene inspector's name and layer fields are refused (`panel_denied`): a node's name and layer are set with the scene tools, inside an edit group.

## Example: adding a string key
<!-- keywords: string key, add a string, StringTablePanel, strings.keyInput, example -->

Adding a string key: `editor_command(id="view.stringTable")` if the panel is closed, `editor_panel_set(id="StringTablePanel", bind="strings.keyInput", value="menu.play")`, `editor_command(id="stringTable.addKey")`, then `editor_panels(id="StringTablePanel", bind="strings.dirty")` reads true. Save it with `editor_command(id="stringTable.save")` only when asked. A counted word: `stringTable.select` (argument: the key), then `stringTable.makePlural`, gives the key a form per plural category; the cells are no control of `editor_panels`, so write the forms with doc_set on `config:UIStrings` (topic `content`), after a Save of the panel or before an edit in it.

## Lay out the editor
<!-- keywords: layout, workspace, EditorWorkspaces, EditorConfig, arrange panels, right column, pins, reset layout -->

A project says how its editor is laid out in the file `EditorWorkspaces.xml` in its `config` folder. No tool here writes it: use your own file tool, or ask the person.

```xml
<root><workspaces>
    <item name="Lab" chat="false" leftWidth="0.2" rightWidth="0.22" centerBottomHeight="0.28" rightBottomHeight="0.5">
        <panels>
            <item panel="Viewport" slot="Center"/>
            <item panel="SceneEditor" slot="Left"/>
            <item panel="AssetBrowser" slot="Left" open="false"/>
            <item panel="Console" slot="CenterBottom" front="true"/>
            <item panel="History" slot="Right"/>
        </panels>
        <pins><item panel="SceneEditor"/><item panel="AssetBrowser"/><item panel="Console"/></pins>
    </item>
</workspaces></root>
```

- `panel` is an `id` of `places`. `slot`: `Left`, `Right`, `CenterBottom` (under the Viewport), `Window`, and `Center` for the Viewport. `Left` and `Right` show one panel at a time; `open="false"` leaves one closed, `front="true"` picks the tab in front.
- `pins` are the tabs of the rail, in order; a closed panel is always pinned. Sizes are shares of the dock. What is not said (`pins`, a size, `chat`) stays as the person has it.

To give it at a first start and at `view.resetLayout`, name it in `config/EditorConfig.xml`:

```xml
<root layout="Auto" workspace="Lab"/>
```

The files are read at start: `editor_command(id="file.restart")`, then `editor_command(id="workspace.app.Lab")` (a person who has a layout of their own keeps it until they ask) and check `editor_panels()`: `places` and `layout`.
