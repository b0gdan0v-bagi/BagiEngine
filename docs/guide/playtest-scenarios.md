# Playtest scenarios

A scenario is a short script of a play: what to click or press, and what has to be on the screen after it. The editor runs it for you and says which step failed. Use one to check that a change did not break the game.

## Record one

1. Open your project in the editor and stop the game if it plays.
2. Run the command **Scenarios** (Find, Ctrl+P, or the App menu).
3. Type a name in the field and press **Record**. The editor starts its own play.
4. Play in the Viewport: click, type, press keys.
5. Press **Stop recording**. The editor writes `scenarios/<name>.jsonl` and stops the play.

A scenario of the same name is replaced. The file holds what you did and how long you waited, and fails if the game logs an error. It does not yet say what has to be on the screen: add `expect` lines by hand, or ask your coding agent to. A gamepad and a button held down in the game world are not recorded.

## Write one

A scenario is a file `scenarios/<name>.jsonl` in the folder of your project. The name takes letters, digits, `_` and `-`. Every line is one JSON object. The first line is a header, each next line is one step.

<!-- illustration: the names of the app, the button and the label are made up -->
```jsonl
{"scenario": 1, "app": "MyGame", "title": "The button shows the label"}
{"method": "ui_click", "params": {"name": "Start"}}
{"method": "ui_tree", "within": 2, "expect": {"find": [{"where": {"name": "Score"}, "equal": {"text": "0"}}], "logNoErrors": true}}
```

- `app` is the `name` of your `project.xml`, so a scenario is not played against the wrong project.
- `within` gives the game that many seconds to get there. Without it the answer has to be right at once.
- `find` looks for an element by its name, wherever it sits on the screen.

You can also ask your coding agent to write it: "Connect your coding agent" ([agent-setup.md](agent-setup.md)) sets that up.

## Walk to a node

A game with a 3D hero can walk it to a place in one step, round walls, instead of pressing keys for a counted time. The hero needs a character controller and a capsule collider, and the floor and walls have to be static bodies. A scenario line names the hero and the node to reach:

<!-- illustration: the names of the hero and the shop are made up -->
```jsonl
{"method": "walk_to", "params": {"node": "Hero", "target": "Shop"}, "expect": {"equal": {"arrived": true}}}
```

The step fails when there is no way to the node. Give the hero a moment to stand first, with a `step` line. When your coding agent walks the hero with this call, a recording keeps it as one line; a walk you do by the keys is recorded as keys.

## Run it

1. Open your project in the editor.
2. Run the command **Scenarios** (Find, Ctrl+P, or the App menu). The panel lists every scenario of the project.
3. Press the play button of a row, or **Run all**. The editor starts its own play, does the steps and stops it. Press **Stop** to end a run early.
4. Read the **Last result** column: `passed` or `failed`. A row that cannot run says why in **Note**.

A run is refused while your game is already playing: stop it first. A scenario starts from empty test values, so your own saves are not touched.

## Read a failure

Under the list the panel shows, for each failed scenario, the line of the file, the call, what it expected and what it got. Errors of the game's log are listed below them. Fix the game, or fix the scenario if the game is right, and run it again.

A file you edited outside the editor appears once you click into the panel.
