# PanelAssets: an editor panel described as data

A panel asset is a file `config/panels/<Name>Panel.xml` that says what a simple tool panel shows (text, fields, buttons, a table of a list) and which editor command each button runs, so changing a panel is a file edit and a hot reload, not C++ and a rebuild. This folder is the pure half: the classes of the asset, the loader and validator, the registry of named sources, the reads of a bound value and the one-field visitor. It has no ImGui and is compiled in every build, because a reader of untrusted XML must be testable and fuzzable everywhere (`FuzzPanelAsset`). **What is not here:** the interpreter that draws an asset, the widget that hosts it, the model interface and the hand-written drawers (`PanelInterpreter`, `AssetPanelWidget`, `IPanelModel`, `PanelSlots`) are the editor's, in `src/Widgets/PanelAssets/` (its `CLAUDE.md`).

A model (C++) owns the logic and the data: it registers a reflected object under a name and handles the commands. The asset says how it looks and what it is bound to. A button never calls code: it emits `EditorCommandEvent{command, argument}`, and the model that owns that command subscribes (`EditorCommandEvent::argument` is a `String`, empty for a button with no argument).

## The asset format

```xml
<PanelAsset id="FileChanges" title="File changes" command="view.fileChanges" open="false" width="640" height="320">
  <sources>
    <source name="files" model="FileChangesPanelModel"/>
  </sources>
  <elements>
    <element type="PanelEmptyState" id="notRunning" icon="file-diff" text="The file watcher is not running" visible="!files.running"/>
    <element type="PanelRow" id="toolbar" visible="files.running">
      <elements>
        <element type="PanelButton" id="applyAll" text="Apply all" command="fileChanges.applyAll" enableWhen="files.hasPending"/>
      </elements>
    </element>
    <element type="PanelTable" id="pending" source="files.pending" visible="files.hasPending">
      <columns>
        <column type="Text" id="path" field="path"/>
        <column type="Button" id="apply" icon="check" command="fileChanges.apply" argument="path"/>
      </columns>
    </element>
  </elements>
</PanelAsset>
```

The meaning of each element's and column's fields is its class comment in `PanelElements.h` and `PanelColumn.h`; here is what they do not say and what crosses elements. The element `type`s:

- layout: `PanelSection`, `PanelRow`, `PanelChild`, `PanelSeparator`, `PanelTabs`, `PanelTab`, `PanelPopup`, `PanelDropdown`, `PanelSpacer` (free room on the line of a `PanelRow`, only its direct child);
- read-outs: `PanelText`, `PanelProgress`, `PanelEmptyState`, `PanelTable` (columns of type `Text|Button|Selectable|Input|Checkbox`), `PanelSlot` (a hand-written drawer);
- controls: `PanelField`, `PanelFields` (drawn as the inspector draws), `PanelInput`, `PanelCheckbox`, `PanelCombo`, `PanelNumber`, `PanelRadio`, `PanelButton`;
- menus (a `Bar` asset only): `PanelMenu` (its `category` makes the host list that category's commands after the explicit children), `PanelMenuItem`, `PanelMenuItems`.

### The root and the sources

- The root's attributes are the fields of `PanelAsset.h`, which also says what each `window` kind (`Docked|Floating|Dialogs|Bar`) is. A `width` / `height` of 0 is the editor's default.
- `description` (one sentence on what the panel does), `tab`, `icon`, `place` (`PanelPlace`: a column, under the viewport, a window) and `pin` are optional and say how the editor's tabs and list of panels show a `Docked` or `Floating` panel (`src/Widgets/EditorLayout/PanelShell/CLAUDE.md`). The loader checks no `icon` name: the icon table is the editor's.
- The loader does not check the name of the root element. The schema tool finds the type of a file by it, and the `Panel` suffix of the file stem keeps a panel from colliding with a real config (`ConfigManager` keys configs by the stem).
- A `source` has a `name` (`[A-Za-z_][A-Za-z0-9_]*`, unique in the asset) and a `model`, a class the editor resolves. A binding may also name a source registered in `PanelDataSources` that the asset does not list.
- The reflection writer names the items of `sources` and `columns` `<item>`, and the reader takes any tag name, so a hand-written `<source>` / `<column>` loads while the schema says `item`.

### Elements

- The factory element name is `element`, its attribute `type` the class name.
- Only `PanelSection`, `PanelRow`, `PanelChild`, `PanelPopup`, `PanelDropdown`, `PanelTabs`, `PanelTab` and `PanelMenu` hold `elements`. `PanelTabs` holds `PanelTab`s only. One popup is modal at a time, so a popup is not nested in a popup; a dropdown is never in another dropdown or a popup and holds no popup. A `PanelDropdown` with `overflow` is the menu of its `PanelRow`: its last element, in a row with no `PanelSpacer` and no `PanelPopup`, and the elements before it leave a narrow line from the end, so the most needed come first.
- A control's condition is `enableWhen`, not `enabled`: the factory writes and reads `enabled` itself on every element of a factory list, so a binding text there would make the element vanish at load.
- `PanelInput`, `PanelCheckbox`, `PanelCombo`, `PanelNumber` and `PanelRadio` write the field themselves (`PanelBindingWriter`), nothing while their `enableWhen` reads false, as a table's `Input` and `Checkbox` cells write the row's. The model reads its object again in its next `Update`; a command runs only where the file names one (an input's submit and commit, a number's commit).
- `PanelButton`, a table's `Button` and `Selectable` cells and the menu items emit a command. A button's `argument` is a literal text with no control character (it has no row); a column's `argument` is a path of the row.
- Exclusions the loader holds: a multiline input (`lines`) takes no `submitCommand`; a `PanelNumber` is at most one of `slider`, `input` and `stepper`, `slider` needs `min` < `max`, `stepFast` needs `stepper`; a `PanelCheckbox` needs `text` or `labelBind`, a `PanelRadio` and a `PanelDropdown` need `text` or `icon` (a `textBind` does not stand in: the file's text is what shows when it cannot be read); a popup needs `open` and a progress bar `bind`; a combo's row paths need `items`.
- There is no `format` on a number: a printf format chosen by an untrusted file is a hole, so the editor builds one from `decimals` and `unit`.

### Bindings and conditions

- A **binding** is `source.path`: the part before the first `.` names a source, the rest is a `PropertyPath` (`Reflection/PropertyPath.h`) of its object (`files.pending`, `files.status.text`). `PanelFields.bind` may be a source alone. A table column's paths are **relative to the row** (empty for a list of scalars).
- A **condition** (`visible`, `enableWhen`, a popup's `open`) is terms joined by `and` / `or` with no parentheses, tokens separated by blanks (an attribute writes `<` as `&lt;`). A term is `[!]source.path` or `source.path <op> literal`; the grammar is `PanelCondition.h`. A plain term is true for a bool that is true and for a text (`String`, `PoolString`) or a list, held by value, that is not empty; a number or an enum needs a compare. So a view needs no flag beside a field to say that the field holds something: an asset binds the field itself. Empty is true. An unreadable term counts as true for `visible` / `enableWhen` and false for `open`.
- An app's copy of an engine asset may still bind a `hasX` flag its view no longer has: a plain term then reads `x`, else `xText`, and warns once with the name to bind (`PanelBindingReader::ReadTruth`). No other read takes the old name.
- The load checks syntax only. Whether the source and the field exist is found when the panel reads, and a miss is shown as `?`, never an error.
- A `PanelField` binds a top-level field of a source object; a nested object is reached by the model exposing it as a source of its own.

### Limits and strings

- What the loader refuses as too large is `PanelAssetLimits.h`; the size of the file is the reader's (`ReaderLimits`). An `id` is unique in the asset (a column's per table).
- **Strings are `String`, never `PoolString`**, in every class here, in the registry and in the compiled-path cache keys: an asset is untrusted and read again at every hot reload, and the pool never frees (`Reflection/CLAUDE.md`, "Rules").

## The loader

`LoadPanelAsset` returns the asset and the `PanelIssue`s (`{where, message}`). **`issues.empty()` is the only meaning of "valid".** An asset with issues is still safe to hold and to walk, so a panel can keep drawing the last good one under a banner; `asset` is null only for a text that does not parse. No input asserts or crashes, and the list is bounded. The deserializer is strict, so an unknown attribute, a bad number, a wrong enum name and an unknown `type` are issues too. The names a file cannot verify itself (commands, models, categories) are checked only when the caller passes `PanelValidationContext` predicates; this folder includes no editor header. `CollectPanelCommands` lists the command ids an asset names, by the validator's own walk.

A failed hot reload of the file is `ConfigEvents::ConfigReloadFailedEvent` (`Config/CLAUDE.md`, "Hot reload"): the panel that shows the asset subscribes to it and to `ConfigChangedEvent`. `PanelAssetHolder` is the rule a host applies to both: `Current()` is the last asset read with no issue, a later bad file only sets `Issues()` (the host draws a banner and the last good asset below it), a first read that failed leaves `Current()` null, and `Failure()` is the reason of an unreadable reload. It is here, not in the editor folder, so the rule is tested in every build.

## Reading a bound value

`PanelDataSources` (a `Singleton`, main thread only) maps a name to a provider that gives the source's `TypedRef` **now**, so an object that appears or dies (the active app) is found again at every read; the ref is never kept. The handle of `Register` unregisters when destroyed, and a name registered again orphans the older handle. A registry may have a parent (`SetParent`), so a widget keeps its models in a registry of its own (two panels may both name a source `files`) with the global one behind it.

- `PanelBindingReader`: any status but `Ok` is a `?` in the panel, never an assert or a crash. A compiled path is cached, so a steady frame allocates nothing for a field held by value; a path through an optional, a pointer or a list position, and a `FixedString` text, allocate: bind those rarely. A list sits at a fixed path of the source.
- `PanelBindingWriter` writes one field held by value, clamped so a number never wraps; a `PoolString` (never interned: an asset is untrusted) and a const source object are refused, and a refused write changes nothing. A write emits no command, so a model that derives state from a bound field must re-read it in `Update`, never cache it.

`SingleFieldVisitor` lets one top-level field through to an inner `IPropertyVisitor`, so the inspector's own drawing draws one bound field.

`PanelControlSurface` is a panel as a caller with no ImGui sees it: it lists the controls and read-outs the asset names, reads them and writes them. **An asset names exactly what a person can edit**, so nothing else is writable. Its `Write` checks `visible` and `enableWhen` and repeats what the interpreter's controls do before `PanelBindingWriter` is reached (clamp, radio literal, never a separator or a disabled row), so a change of one is made in both. `CanPress` says whether a click now would run a command: a new element or column that runs one is added there.

## Tests and fuzzing

`FuzzPanelAsset` (`tests/Fuzz/CLAUDE.md`) holds the reader's contract against a walk of the returned tree and replays `tests/Fuzz/corpus/panel_asset/`; a new kind or field needs the walk of the target extended in the same change. A change of a field of a class that a shipped file names needs a step in `BECore/Migrate/Steps/` and a `kContentVersion` bump (`BECore/Migrate/CLAUDE.md`).
