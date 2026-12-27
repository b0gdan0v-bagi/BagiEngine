# Config and reflection

You will follow one field from the C++ class that declares it to the XML file, the editor's inspector and the control API, and see that the three views are one declaration. Then you will give an app a config file of its own, see what the log says about a typo, and change a config file while the app runs.

You need the build from [Run the demo](run-the-demo.md) and the example of [A tween and a timeline](tween-and-timeline.md): its folder `docs/guide/examples/tween/` is the one scene this page uses. Reading the C++ needs no tools; you type no C++ into the engine.

## What reflection is here

You mark a class and its fields. The build then writes the code that reads the fields from XML, writes them back, shows them in the inspector, finds them by name and describes them to tools. You write the field once; nothing else has to be kept equal by hand. One marked field gives:

- the **XML attribute** of its name, read at load and written by Save;
- a **row in the editor's inspector**, with the slider limits of its `range` and the hint of its `tooltip`;
- **`get_property` and `set_property`** of the control API, and `scene_get` and `scene_set` for a component of a node: the same name, the same limits;
- an entry in the **schema** (`describe_type`, `schema`): the tools and the agents that edit your files read the field list from the engine, not from a copy.

## The marks

The demo's `DemoTweenComponent` from the tween page is a small class that carries them all:

<!-- source: tools/demo/src/Demo/Components/DemoTweenComponent.h -->
```cpp
class DemoTweenComponent : public IComponent {
    BE_CLASS(DemoTweenComponent, ICON = move)
...
    BE_REFLECT_FIELD BE_FIELD_ATTRS(range(-1280, 1280), tooltip("How far to the right the far end is, in scene units")) float _offsetX = 0.0f;
...
    BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0.1, 30), step(0.1), tooltip("Seconds of one way")) float _duration = 1.0f;
...
    BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The curve of one way")) EaseType _ease = EaseType::SineInOut;
```

From `tools/demo/src/Demo/Components/DemoTweenComponent.h`. What each mark does:

- `BE_CLASS(Name)` makes the class known by that name: the XML says `type="DemoTweenComponent"`, and the control API says the same. The options after it are optional: `ICON = move` is the icon of the component in the editor.
- `BE_REFLECT_FIELD`, on the same line as the field, makes it a part of the class's data. A field without it is not saved, not shown and not found by name.
- `BE_FIELD_ATTRS(...)` is what you tell the tools about the field: `range(min, max)` limits the value (the inspector's slider, and a write over the control API outside it is refused), `step(s)` is the slider's step, `tooltip("...")` is the hint. There are also the flags `readonly`, `hidden` and `required`. `asset(<Kind>)` says that a text names a content file of that kind, and `drawer(<name>)` asks the inspector for a special editor ([The editor](editor.md), "The editors of a field").
- **The name drops the underscore.** A private member is `_offsetX`, and its name in the file and in the control API is `offsetX`. The file of the tween page has `offsetX="640"` and no `_offsetX`.
- A field may be a number, a `bool`, a text (`String`, `PoolString`), an enum declared with `CORE_ENUM` (the file holds its value's name, `ease="QuadInOut"`), another reflected class, or a `Vector` or `HashMap` of these. The other containers (`Optional`, `Variant`, the fixed ones, the other maps) follow their own rules, and a few have none: the table is in `.claude/rules/reflection-module.md` ("Serialization").

After you add or change a `BE_CLASS` or a field, run the configure step again. The generator runs there, and the sources of the build are found by a glob, so a new file needs it too:

<!-- command -->
```bash
cmake --preset macos-debug
cmake --build --preset macos-debug
```

The generated code for the class lands in `build/macos-debug/Generated/DemoTweenComponent.gen.hpp`. Never edit it: the next configure writes it again.

## One field, three views

Take `offsetX` of the slider. In the **file** it is an attribute of the component:

<!-- source: docs/guide/examples/tween/config/SceneConfig.xml -->
```xml
<node name="Slider">
  <components>
    <component type="TransformComponent" x="160" y="170" />
    <component type="RectComponent" width="72" height="72" />
    <component type="SpriteRendererComponent" spriteId="DemoStar" />
    <component type="DemoTweenComponent" offsetX="640" duration="2" ease="QuadInOut" />
  </components>
</node>
```

In the **editor** it is a row. Start the demo with the example and `--editor`, press the **Scene** tab at the left edge, select the node `Slider` in the hierarchy and open its `DemoTweenComponent`:

<!-- command -->
```bash
mkdir -p $HOME/bagi-reflection
cp -r docs/guide/examples/tween/config $HOME/bagi-reflection/
build/macos-debug/bin/BagiDemo --editor --catalog --content-overlay=$HOME/bagi-reflection
```

![The editor with the node Slider selected: its DemoTweenComponent is open and shows the rows offsetX, offsetY, turn, duration, delay and ease; a hint over offsetX reads how far to the right the far end is, in scene units, with its type, range -1280 to 1280 and default 0](img/reflection-inspector.png)

(The picture is taken with `python3 tools/docs/guide_shots.py --only reflection-inspector`. The mouse rests on the `offsetX` row.) Each field of the class is a row, in the order of the class. The number fields with a `range` are sliders between its two ends, `ease` is a list of the values of the enum, and the hint of `offsetX` is the `tooltip` text with the type, the range and the default under it. A row that differs from the default has a small reset arrow before it.

Over the **control API** it is a path. This script starts the demo with a copy of the example, reads the field, writes it and tries a value outside its range:

<!-- illustration: a script that exists in no file; it is the Python session of tools/control (the control API calls scene_get and scene_set) -->
```python
import os
import shutil
import sys
import tempfile

sys.path.insert(0, "tools/control")
from bagi_control_client import ControlError
from bagi_session import AppSession

scratch = tempfile.mkdtemp(prefix="bagi-reflection-")  # the app writes into its overlay, so it gets a copy
overlay = os.path.join(scratch, "content")
shutil.copytree("docs/guide/examples/tween", overlay)
session = AppSession()
try:
    session.launch(exe="build/macos-debug/bin/BagiDemo", extra=["--catalog"], content_overlay=overlay)
    session.step(2)
    field = {"node": "Slider", "component": "DemoTweenComponent", "path": "offsetX"}
    print(session.call("scene_get", field)["value"])
    print(session.call("scene_set", {**field, "value": 300})["value"])
    try:
        session.call("scene_set", {"node": "Slider", "component": "DemoTweenComponent", "path": "duration", "value": 1000})
    except ControlError as error:
        print(error)
finally:
    session.close()
    shutil.rmtree(scratch, ignore_errors=True)
```

Save it as a file and run it from the root of the repository with `python3`. It prints:

<!-- illustration: the three lines the script prints -->
```text
640.0
300.0
out_of_range: path 'duration': 1000 is outside the range 0.1..30
```

The write of 300 returns the value read back, and the slider now moves 300 to the right; it starts over from its own place, as the tween page says. The write of 1000 is refused, with the range of the field, and changes nothing: the same `range` that limits the slider limits the API. `describe_type` with `{"name": "DemoTweenComponent"}` answers the whole field list, with the types, ranges and tooltips; that is what a tool or an agent reads before it edits a file.

## A config file of your own

A **config** is a file `config/<Name>.xml` of an app, read by name. The engine's own settings are such files (`ApplicationConfig.xml`, `AudioConfig.xml`), and an app adds its own. The recipe: a reflected struct, a file, one line to read it.

The struct. It is a plain reflected class: the attributes of the file's root element are its fields.

<!-- source: tests/BECore/GuideConfigExample.h -->
```cpp
CORE_ENUM(SpawnShape, uint8_t, Ring, Line, Scatter)

/// The settings of a spawner: the root attributes of `config/GuideSpawnerConfig.xml`, the file's name without `.xml` is the config's name
struct GuideSpawnerConfig : RefCounted {
    BE_CLASS(GuideSpawnerConfig)

    BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0.1, 30), step(0.1), tooltip("Seconds between two spawns")) float _interval = 1.0f;
    BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 100), tooltip("How many pieces one spawn makes")) int32_t _count = 5;
    BE_REFLECT_FIELD bool _enabled = true;
    BE_REFLECT_FIELD SpawnShape _shape = SpawnShape::Ring;
    BE_REFLECT_FIELD String _label;
};
```

From `tests/BECore/GuideConfigExample.h`. The code of this and the next two blocks is compiled into the engine's tests and run there (`GuideConfigExampleTest`), so it does what the page says. The struct is a `RefCounted`, which is the shape `MakeFromConfig` makes. The file is `docs/guide/examples/config/config/GuideSpawnerConfig.xml`:

<!-- source: docs/guide/examples/config/config/GuideSpawnerConfig.xml -->
```xml
<GuideSpawnerConfig interval="0.5" count="8" enabled="true" shape="Line" label="first wave"/>
```

The read. In an app it is one line, `MakeFromConfig<GuideSpawnerConfig>("GuideSpawnerConfig")`, which finds the file by its name, reads the fields and logs what is odd. The example spells the same steps out, down to the scope that `Value` fields of a config read under, over a manager that you pass in, so that a test can point it at a folder of its own:

<!-- source: tests/BECore/GuideConfigExample.h -->
```cpp
inline IntrusivePtr<GuideSpawnerConfig> ReadGuideSpawnerConfig(const ConfigManager& configs) {
    auto config = New<GuideSpawnerConfig>();
    if (auto deserializer = configs.CreateDeserializer(GuideSpawnerNames::config)) {
        {
            const ValueLinkScope scope(GuideSpawnerNames::config.View());
            config->Deserialize(*deserializer);
            deserializer->FinishLoad();
        }
        LogDeserializeErrors(GuideSpawnerNames::config.View(), *deserializer);
    }
    return config;
}
```

From `tests/BECore/GuideConfigExample.h`. The file is found **by name**: drop a file `GuideSpawnerConfig.xml` into the `config` folder of your app and nothing else is registered. It is read at the next start. While the engine watches the folder ([Change a config while the app runs](#change-a-config-while-the-app-runs)) it loads a new file at once. An app's file of the same name as an engine file replaces the engine's file as a whole (configs are not merged), so give your own configs names of their own. A config that the editor shows as typed rows (combos for an enum, number fields) when you choose its file in Files is registered once more for it (`src/Modules/BECore/Cook/CLAUDE.md`, "Registering a config"); without that the editor shows the file as text, and the app reads it all the same.

A typo does not fail silently. Write `inteval` for `interval` and `count="800"` for `count="8"`, and the read logs two warnings (the test pins these exact lines):

<!-- illustration: the two warnings of the read for the file with a misspelled key and a count outside its range; the time of day is whenever it runs -->
```text
[Warning] [12:00:00.000] Config 'GuideSpawnerConfig': inteval: Unknown attribute 'inteval', did you mean 'interval'?
[Warning] [12:00:00.000] Config 'GuideSpawnerConfig': count: Value 800 is outside the range [1, 100]
```

The line names the config, the place in the file and what is wrong. The app still starts: the misspelled key leaves `interval` at its default of 1, and the value outside the range is kept as read (800). To make such a line fail a run, start the app with `--strict-config`: the findings are then errors in the log. An app's test can check all of its files the same way (`ExpectConfigFilesClean`, `src/Modules/BECore/Config/CLAUDE.md`).

## Change a config while the app runs

In a Debug build and in the editor the engine watches the `config` folder. The setting is `fileWatch` of `ApplicationConfig.xml`: `Auto` (the default) watches in the editor and in Debug builds, `On` and `Off` are as written, and the web build never watches. An app started with it says `File watching: on` once in its log.

Try it on the running demo. Start it as above, with `--editor` and the copy in `$HOME/bagi-reflection`, press **Play** in the toolbar, then open `$HOME/bagi-reflection/config/SceneConfig.xml` in your editor of text, change `offsetX="640"` to `offsetX="300"` and save. Within a second or two the log has

<!-- illustration: the log line of a reload; the time of day is whenever it happens -->
```text
[Info] [12:00:00.000] [ConfigManager] Reloaded config 'SceneConfig'
```

and the corner of the editor shows a toast, `Config reloaded: SceneConfig`. The engine read the file again. **The scene that is running did not change**: `scene_get` still says `offsetX` is 640, and the star still goes to 800. The manager holds a new document, and a scene that was built from the old one keeps what it built; it reads the new file the next time the scene loads, for example at the next start. In the editor, outside Play, a scene without unsaved edits is loaded again by itself. A config that something follows, as the next section shows, does change at once.

Now break the file: delete the last `>` of `SceneConfig.xml` and save. The log has an error and the toast reads `Config reload failed: SceneConfig`:

<!-- illustration: the error of a file that does not parse; the path is the file of your copy and the time is whenever it happens -->
```text
[Error] [12:00:01.000] [ConfigManager] ReloadConfig: failed to reload 'SceneConfig' from /Users/you/bagi-reflection/config/SceneConfig.xml
```

The engine **keeps the old document** and says so; a file that does not parse is a failure and not a change, so nothing that follows the config sees it. Put the `>` back and the next save reloads. When the engine's own editor saves a config, the file changes on disk too, and the watcher would read it again: the manager remembers the hash of the text it read and acts only when the text differs, so its own save is not read twice (`src/Modules/BECore/Config/CLAUDE.md`, "Hot reload and `ConfigChangedEvent`"). If you had unsaved edits of that config in the editor, it drops them and says "changed on disk" (`src/Widgets/ConfigEditor/CLAUDE.md`).

A file that you make while the engine watches is loaded too, and the toast reads `Config added: <name>`. It must be a new name: a second file of a name that is already loaded is read only at the next start. A new file that does not parse is a failure, and the next save tries again.

### A class of your own follows the file

A reload ends in an event, `ConfigEvents::ConfigChangedEvent` with the name of the config and a cause (`Saved`, `Reloaded` for a change on disk, `Added` for a new file, `Edited`). A class that holds a config subscribes to it and reads the file again:

<!-- source: tests/BECore/GuideConfigExample.h -->
```cpp
class GuideSpawnerSettings : public SubscriptionHolder {
public:
    explicit GuideSpawnerSettings(const ConfigManager& configs) : _configs(configs), _config(ReadGuideSpawnerConfig(configs)) {
        Subscribe<ConfigEvents::ConfigChangedEvent, &GuideSpawnerSettings::OnConfigChanged>(this);
    }
...
private:
    void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event) {
        if (event.name == GuideSpawnerNames::config) {
            _config = ReadGuideSpawnerConfig(_configs);  // a node or a deserializer taken before this event is stale
        }
    }
```

From `tests/BECore/GuideConfigExample.h`. `GuideConfigExampleTest` changes the file on disk and sees the class hold the new count, writes a file that does not parse and sees the old value stay with no change event, and saves through the manager and sees one event, not two. Two traps in plain words:

- **What you took before the event is stale.** An `XmlNode` or a deserializer that you got from the manager before the event points into the old document. Read again in the handler, as above; do not keep them.
- **The event comes on the main thread**, after the manager released its lock, so the handler may call the manager and may change the app. It is not called from the thread of the file watcher.

## Balance tables from a spreadsheet

Numbers that a designer tunes (the hit points of a hero, the price of an item) are easier to keep in a spreadsheet than in XML. `tools/tables` turns the sheets into a config of the kind you wrote above, checks every cell against the reflected fields, and writes the file with a header that says who made it. So the designer edits a table, the engine reads the same XML as before, and a typo in a cell is an error with its address instead of a warning in a log. You can stop after the import: the fetch from Google Sheets and the export back are for a team that has a sheet.

The example is the tool's own test set, `tools/tables/tests/fixtures/`: a config `HeroConfig` with a list of heroes, and its sheet. Work on a copy under `$HOME`, so the repository stays as it is:

<!-- command -->
```bash
mkdir -p $HOME/bagi-tables/sheets
cp tools/tables/tests/fixtures/manifest.json $HOME/bagi-tables/tables.json
cp tools/tables/tests/fixtures/csv/Heroes.csv $HOME/bagi-tables/sheets/
```

The **manifest** says which sheet fills which list of which config. It is a file of your app, next to the sheets:

<!-- source: tools/tables/tests/fixtures/manifest.json -->
```json
{"version": 1,
 "configs": [{"file": "Heroes", "type": "HeroConfig",
              "tables": [{"field": "heroes", "sheet": "Heroes", "id": "id"}]}]}
```

`file` is the config that is written, `type` its reflected class, `field` the list of that class that the rows fill, `sheet` the sheet that holds them, and `id` the column that must be unique. The first row of a sheet names the fields (`id,name,role,level,hp,crit,boss,tags,drops,title,stats.atk,stats.def,#note`); one row is one element of the list, and the first two rows of the example are:

<!-- source: tools/tables/tests/fixtures/csv/Heroes.csv -->
```text
hero_01,Aria,Archer,12,120,0.25,FALSE,a;b;c,1;2;30,,15,7,first row
hero_02,"Brann, the Bold",Warrior,90,200,1,TRUE,boss;elite,0;99,Warden of "the" gate <1>,40,25,
```

A nested object is a dotted column (`stats.atk`), a list is one cell with its items split by `;`, and a column that starts with `#` is a note for the people and is skipped.

### Fetch the sheets

The sheet lives in Google Sheets, shared as **Anyone with the link: Viewer**; the tool needs no key and no sign-in. Its id is the part of the link between `/d/` and `/edit`. The command below is only shown, because it needs a spreadsheet of yours with a tab named `Heroes`:

<!-- command -->
```bash
python3 tools/tables/tables.py fetch --manifest $HOME/bagi-tables/tables.json --csv-dir $HOME/bagi-tables/fetched --spreadsheet YOUR_SPREADSHEET_ID
```

It downloads every sheet of the manifest into the folder, all or none, and writes the bytes as they came, so a diff of the CSV in git is the data and nothing else. For this page the same command was run against a small server on the writer's machine that handed out `Heroes.csv`, and it printed `wrote .../fetched/Heroes.csv`. The import never touches the network: the CSV folder that you commit is the copy that tests and CI read, and a fetch is a deliberate step whose diff you review.

### Import

The import needs the **schema** of the app's types, to know that `hp` is a number with a `range` and that `role` is one of three names. An app gives it through `tools/schema/export_schema.py`; the example has it as a file, so no app has to be built:

<!-- command -->
```bash
python3 tools/tables/tables.py import --manifest $HOME/bagi-tables/tables.json --csv-dir $HOME/bagi-tables/sheets --out-dir $HOME/bagi-tables/config --schema tools/tables/tests/fixtures/schema.json
```

It printed `wrote .../config/Heroes.xml`, and the file is the one the tool's tests expect. Its first lines:

<!-- source: tools/tables/tests/fixtures/expected/Heroes.xml -->
```xml
<?xml version="1.0" encoding="UTF-8"?>
<!-- GENERATED by tools/tables from the sheets: Heroes. Edit the table, not this file. body-sha256: 144caf980975abd7db6655f8408f895e4171edfdfb22d56e09fda61d1883161d -->
<HeroConfig>
  <heroes>
    <item id="hero_01" name="Aria" role="Archer" level="12" hp="120" crit="0.25" boss="false">
```

Put such a file in the `config` folder of an app and the engine reads it like any other config; the rest of this page is about keeping it true to the table.

### A bad cell

Change the `hp` of `hero_01` in `$HOME/bagi-tables/sheets/Heroes.csv` from `120` to `300` and run the import again. The field has `range(1, 200)`, the same rule that limits the slider and the control API, so the run refuses:

<!-- illustration: what the import printed for hp 300 in the first row; the exit code is 1 -->
```text
Heroes!E2 (hp): 300 is above the range [1, 200]
1 error(s), nothing written
```

The error is the sheet, the cell as a spreadsheet writes it (`E2`: column E, row 2), the column and what is wrong. Every error of a run is listed, and **nothing is written** while there is one, so a half-good config never reaches the app. Put `120` back before you go on.

### Why a hand edit is found

The second line of the generated file is a comment with the SHA-256 of everything under it. `check` reads that line, and fails when the body no longer matches it, which is what an edit of the XML by hand does:

<!-- command -->
```bash
python3 tools/tables/tables.py check --manifest $HOME/bagi-tables/tables.json --out-dir $HOME/bagi-tables/config
```

Run on the file as it was written, it printed `ok .../config/Heroes.xml`. After `hp="120"` was changed to `hp="130"` in the XML, it printed the line below and exited with 1:

<!-- illustration: the message of check for a config that was edited by hand; the path is the folder of the copy -->
```text
/Users/you/bagi-tables/config/Heroes.xml: edited by hand, its body no longer matches the hash of the header; change the table and import again
```

That is the rule: **a generated config is never edited by hand; its table is.** The hash only finds an edit, it does not guard the file. For an agent that edits files, `.claude/hooks/bagi-content-guard.py` goes further and denies a Write, Edit or MultiEdit of a file with the header `GENERATED by tools/tables`, with the reason in its answer. Put the check in an app's CI with `be_add_app_tables_check` of `cmake/BagiEngine.cmake`, and a hand-edited config fails a test that names it.

### The sheet changed, the config did not

The hash cannot see that someone changed the sheet and forgot to import. Give `check` the sheets and the schema, and it also builds in memory what the import would write now, and compares:

<!-- command -->
```bash
python3 tools/tables/tables.py check --manifest $HOME/bagi-tables/tables.json --out-dir $HOME/bagi-tables/config --csv-dir $HOME/bagi-tables/sheets --schema tools/tables/tests/fixtures/schema.json
```

With `120` changed to `150` in the sheet and no import, it exited with 1:

<!-- illustration: the message of check with the sheets for a config that is older than its sheet; the paths are the folder of the copy -->
```text
/Users/you/bagi-tables/config/Heroes.xml: stale, the sheets in /Users/you/bagi-tables/sheets give another config; run `tables.py import`
```

An app's CI passes the same two things, `CSV_DIR` and `SCHEMA`, to `be_add_app_tables_check`, and commits its schema file.

### The way back

An app that began with XML written by hand has no sheet yet. `export` reads the configs of the manifest and writes one CSV per table, in the forms the import reads:

<!-- command -->
```bash
python3 tools/tables/tables.py export --manifest $HOME/bagi-tables/tables.json --out-dir $HOME/bagi-tables/config --csv-dir $HOME/bagi-tables/exported --schema tools/tables/tests/fixtures/schema.json
```

The rule is that a value is written only when the import reads it back as the same value, so `export` refuses what it cannot write (a text with a leading space, a `;` inside a list item, an attribute that no column covers) and names the place in the XML, instead of writing a sheet that would change the config. Import `exported` and the file you get has the same bytes as the one you started with. A sheet that already exists is replaced only with `--force`: the designer's notes and the order of the columns are not in the config, and the replaced sheet loses them. The sheet it wrote for the example has no `#note` column, and writes `false` where the designer typed `FALSE`; the config is the same.

### The app reads it as it reads any config

The file the import writes is an ordinary config: the engine watches the `config` folder, and when an import writes a new `Heroes.xml` the running app reads it again and tells the classes that follow it, as the section [Change a config while the app runs](#change-a-config-while-the-app-runs) shows. Nothing in the engine knows the file came from a table.

## What you did

You followed `offsetX` from its `BE_REFLECT_FIELD` to the attribute of the scene file, the row of the inspector and the path of the control API, and saw that the `range` is one rule in all three. You read the three parts of a config of your own, a struct, a file and a read by name, and the warning of a typo. You changed a config while the app ran, and saw what the engine does for a good file (reads it, tells you, leaves the running scene alone) and for a broken one (keeps the old one and tells you), and how a class of yours follows. You made a config from a spreadsheet, saw a bad cell refused with its address, and saw why a generated file is changed in its table.

Next: [Input actions](input-actions.md), how a press becomes a named action that the app answers.
