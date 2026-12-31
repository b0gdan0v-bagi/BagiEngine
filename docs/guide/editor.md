# The editor

[Run the demo](run-the-demo.md) opened the editor, changed one field and saved. This page goes through the rest of it: what each panel is for, one small task that uses four of them, the keys worth knowing, what a change does to the files, how the editor differs in a browser, and the Todo tab. It takes about fifteen minutes.

Start, `--editor`, `Ctrl+Shift+E`, the hierarchy, the inspector, Save and `--content-overlay` are on that page and are not repeated here. Start the editor the way its section 6 does, with an overlay, so that nothing you do on this page touches the repository:

<!-- command -->
```bash
build/macos-debug/bin/BagiDemo --catalog --editor --content-overlay=$HOME/bagi-scratch
```

## 1. What the editor is

The editor is the same engine with panels drawn over the scene. It starts with the **Viewport** in the middle and the column of your agent's chats on the right. Every other panel is a tab away.

One row of buttons runs along the top. The **menu button** at the left (three lines) holds every menu, from `File` to `View`; the menus named on this page are there. Beside it stands the **scene button**, which says the name of the open scene (with `*` while it has unsaved changes), then **Undo** and the Save button, then the search field, **Find a file, node or scene** (section 4), and on the right the play buttons, **+** for a new chat and **Agent**.

The list under the scene button has the scenes of the app, with the open one and the one the app starts with marked, a button per row to open one and a button to delete one, and a name field with **Create** for a new scene ([The editor app](editor-app.md), section 4). Only the open scene holds unsaved changes, so before another one is opened the editor asks: **Save**, **Discard** or **Cancel**. Stop the app first: a play keeps what the app did out of the scenes. `Scene > Scenes`, and the same row in the search, open the list too.

The tabs stand at the left edge. **Scene**, **Files**, **App**, **Generate**, **Console**, **Profiler** and **Todo** are pinned there from the start, and any other panel that is open has a tab while it is open. Press a tab to open its panel and press it again to close it. When the panel is behind another one, the press brings it to the front instead.

The last button under the tabs is **All**. It lists every panel in groups, each with a line on what it does, a mark on the open ones and a pin. The search field at the top has the keyboard: type a few letters and click a row. The panel opens at its place, or comes to the front when it is open already, and the list closes. A pin keeps a tab for the panel, after the others; a second click takes it away (an open panel keeps its tab until you close it). The Viewport and an app's own debug panels are in the list without a pin, and the chats are not in it. `View > All Panels` opens the list too, and `Escape` or a click outside closes it.

![The All list over the editor: the panels in groups, each with a line on what it does and a pin, and a mark at the open ones](img/editor-all.png)

A panel opens at its own place. The column on the left and the one on the right hold one panel at a time. The place under the Viewport holds several as tabs, such as the Console and the Profiler. Some panels, such as Export and History, are floating windows. Drag a panel's tab to pull it out as a window, or to drop it among the tabs of another place, and drag a border to change a size. A panel that you see also has small buttons at the right end of its line of tabs, or in its title bar when it floats: they move it to the left, under the Viewport, to the right or into a window of its own, and pin it while it has no pin. A button also reaches a place where nothing stands, which a drag cannot. The engine remembers the places, the open panels and the sizes between runs, in a folder of your own (not in the repository). `View > Reset to Defaults` brings back the layout the app starts with, its places, pins and sizes, and `View > Save Layout As...` keeps your own under a name. The menus also group the panels by what they are for (Scene, Assets, App, Agents, Build, Tools) and put a check mark at the open ones. In the Phone layout (`View > Layout`) there is one panel at a time, with no tabs, no **All** and no buttons on a panel.

The chats have the top of the column on the right, and a panel you move there stands under them. **Agent** in the toolbar (also `Agents > Agent Column`) hides and shows it, and a hidden chat goes on running. **+** starts a [chat](#chats). A browser has no chats, no Todo panel and no Generate panel.

Some tasks need several panels at once. The search (`Ctrl+K`) has a row for each set: `Workspace: Scene`, `UI`, `Animation`, `Profiling`, `Agents` and `Chat`. A set opens its panels at their places and closes the other docked ones; `Profiling`, for example, opens the Scene Editor, the Console and the Profiler.

If you used an older version of the editor, which had workspace buttons at the top: your arrangement of them is not carried over (a note says so once, and the file `workspaces.json` stays in your folder), and a layout saved by that version is refused with a note instead of being loaded.

An app can add sets of its own, in a file `EditorWorkspaces.xml` of its `config` folder. Each name gets a button on the toolbar and a row `Workspace: <name>` in the search. This one is called `Lab`:

<!-- source: docs/guide/examples/editor/config/EditorWorkspaces.xml -->
```xml
<root>
    <workspaces>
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
    </workspaces>
</root>
```

A `panel` is the id of a panel (an agent reads them in `places` of `editor_panels`), an app's own too. Its `slot` says where it goes: `Left` and `Right` are the columns, which show one panel at a time; `CenterBottom` is the place under the Viewport, where panels are tabs; `Window` floats it; `Center` is the Viewport. Of two panels in a column, the one without `open="false"` is shown (`front="true"` picks between two), and you swap them with their tabs. Under the chats the right column shows its panel; with no chat column (`chat="false"`, or when you hide it) the panel has the whole column.

`pins` are the tabs at the left edge, in order, and a panel the set leaves closed is always pinned. `leftWidth`, `rightWidth`, `centerBottomHeight` and `rightBottomHeight` are shares of the window. What a set does not say, a size, the pins or `chat`, stays as you have it.

To have the editor start in a set, and give it again with `View > Reset to Defaults`, name it in `EditorConfig.xml` of the same folder:

<!-- source: docs/guide/examples/editor/config/EditorConfig.xml -->
```xml
<root layout="Auto" workspace="Lab"/>
```

Two more attributes help an app whose editor is its whole window. `layoutFolder="Lab"` keeps what you arrange in it apart from the editors of your other apps, which share one layout otherwise. `startDocument="map/first"`, for an app with documents of its own (the kind, then the name), opens that document at the first start and the one you had open last at every later one.

A layout you have changed is kept until you take the set or reset. The editor reads both files when it starts. A mistake in them is one line in the log, and the rest works.

## 2. A tour of the panels

| Panel | Where | What it is for | What it writes |
|-------|-------|----------------|----------------|
| **Scene Editor** | tab **Scene**, on the left, with the hierarchy and the inspector | the tree of the scene and the components of the picked node | the `<scene>` of `SceneConfig.xml`, on Save |
| **Viewport** | middle | the scene as the app draws it; over it one toolbar row: the move, rotate, scale and collider tools, `World` / `Local`, `Snap`, `Overlays`, `Clicks` (where a click goes, while the app plays) and a `...` menu with the size of the picture, **Save picture** and the view. A narrow Viewport moves the end of the row into that menu | nothing |
| **Files** | tab **Files**, on the left | the content files as one tree of folders, with a search, chips by kind and the chosen file under it, where you edit a config or the sprites of a picture | a config's own file or the app's sprite library, on Save; **New** makes a file (below), and it can rename and delete a file |
| **Asset window** | opens on a double click in the Files panel, floating; one for each file | the path, the kind and the real file, the saved content files and scripts that name it, and below them what the kind of file has: a config's fields, a picture, a sound, a font, a UI screen, a 3D model | nothing; a config's window writes that config's file, on Save |
| **Particle Editor** | on the left; `Scene` menu | the effect of the picked node's `ParticleEmitterComponent` as rows, with a live preview in the viewport and a list of presets | the scene's effect on Save of the Scene Editor; a preset of your own goes into the app's file `AppParticlePresets.xml` |
| **Chat** windows | the column on the right; none until you press **+** (New chat) in the toolbar or use `Agents` menu, New Chat... | a shell or an agent such as Claude Code, which edits the content of the app through the MCP server (below) | nothing itself; the agent's edits are changes of the scene, unsaved until you ask it to save |
| **MCP** | on the left; `Agents` menu, MCP | the editor's MCP server (on and off), who holds a token for it, and the text that connects an agent (below) | the preference Autostart MCP |
| **Console** | tab **Console**, under the Viewport; `Ctrl+Shift+L` | the log, with filters, and a command line | nothing |
| **App** | tab **App**, on the left; `Ctrl+Shift+G` | the state, the actions and the fields that the running app offers | nothing |

**New** in the **Files** panel makes a file. Pick its kind in the list. A shape or a sound takes a name, and draws or synthesizes a placeholder. The kinds below the line are content files at their defaults: a screen, a material, a node file, a config. Such a kind takes a path (a file of which there is only one has it filled in), and a material also takes a shader. A kind that is made some other way is greyed out, and its tooltip says how. A file that is there already is not offered. The new file is selected, and its window opens.

The **Files** panel shows the content files as one tree of folders, and each folder says how many files it holds. The chips above the tree (**All**, **Configs**, **Sprites**, **Sounds**, **Models** and the other kinds) leave one kind and say how many files there are of it. The search leaves the files whose path holds every word you typed, with their folders open. The line above the tree says where you are: press a part of it to go to that folder. The button at its right end closes every folder and clears the search. With **Sprites** chosen, one more button shows the pictures as a grid.

With no search and the **All** chip, two short lists stand above the tree when they have something to show. **Changed by agent** holds the files that an agent changed through the control API and that you have not yet [kept or reverted](#what-an-agent-changed), and each of them has a mark on its row. **Recent** holds the three files you chose last, also after a restart. A file with unsaved changes has a small dot after its name.

Click a file to choose it. Its name, its folder and what it holds appear under the tree. Drag the line above them to share the height, and close them with the cross. **Open in window**, or a double click on the file, opens a window about that file. The window, and **Used by** under the tree, list the saved content files and scripts that name it, with the line, and **Check again** looks again after you saved something. Dock several windows side by side to compare files. A double click on the scene file shows the Scene Editor instead.

**A config** shows its fields under the tree, and you edit it right there. The **Configs** chip lists every config the engine has loaded, as typed fields, or as its XML tree when the engine has no type for it. **Save** writes what you changed into the config's file and **Reload** reads the file again. Some files show something else first, such as the scene file, a node file or the sprite library's file: their fields are in a section **As config** at the bottom, closed until you open it. In the search, `Files: Show Configs` opens Files with the chip set.

**A picture** shows itself, then **On this scene**: the nodes of the open scene that draw it. A click on one selects the node and leaves Files as it is. Under that are the sprites cut from the picture. Pick one, or **Add** one, and set its name, its texture and its rectangle: drag on the picture or type the numbers. **Slice sheet** cuts a whole sheet at once, and **Atlas** packs a group of sprites into one picture. **Save** above the list writes the sprite library. The library's own file, `TextureLibrary.xml`, shows every sprite of the app; `Files: Show Sprites` in the search opens it.

The window of a config edits it as Files does under the tree, and it is the same edit: what you change in one shows in the other, and closing the window keeps it, unsaved. It has its own Save and Reload. Where it cannot edit, for example the sprite library's file, a line says why.

The other windows only show their file, and show it again when it changes on disk:

- **A texture:** the picture, its size, and a table of the sprites that use it. You edit them under the file in Files.
- **A sound:** its length, rate and channels, with Play and Stop. A line says so when the bus it plays on is muted.
- **A font:** the family and a sample text, which you can change, at a few sizes, drawn as the app draws text.
- **A 3D model** (`.glb`): what the file holds, the warnings of its import, its clips to play and scrub, and the model itself, which a drag turns ([An animated 3D model](animated-model.md)).
- **A UI screen** (`.ui.xml` or `.ui.html`): the screen as a canvas with the default settings draws it, with the variables, the strings and the theme the editor has now. **Portrait** turns it from 1280 x 720 to 720 x 1280. It is never shown larger than that, and nothing on it can be clicked. A region that only a running app publishes is not there, so an element placed in one lies in its parent.

A node file (a prefab) has a window of its own too. On the left is the tree of the nodes of the file; on the right, the node you picked: its name, its layer, and its components, with the same fields as the Scene Editor shows, a position and a turn in three dimensions included. A checkbox on each component that can be switched off turns it on and off. A change is written to the file's document when you let go of the field, as one step, so `Ctrl+Z` takes back the whole drag or the whole typed text; **Save** writes the file. It is the same document that a control client edits, and closing the window keeps your changes, unsaved. Adding, removing or renaming a node or a component, and adding or removing an item of a list, are not done here: a line says so and nothing is changed. A field of a node that comes from another node file is kept in this file as an override; one that an override cannot say is refused, and a line tells you to edit that node file. If the file is deleted while the window holds changes, the window stays and Save fails until the file is back.

Any other file has a window with no more than the common part.

**Save picture** in the `...` menu of the viewport's toolbar, or `F9`, saves the picture of the viewport as a PNG, for a bug report or a post. The file has the size that the size picker of the same menu gives the picture. It holds what the app draws: no grid, handles, outlines or physics overlay, and not your own zoom or pan. It goes into the folder `Bagi Captures` in your Pictures folder, with the date and time in its name, and a note says the name. A run with no window on your screen, or with `BAGI_EDITOR_DIR` set, writes into `captures` of the editor's folder instead, so that a script never fills your pictures.

The Files panel is also the place to drag a file onto the viewport: that adds a node made from it. The App panel shows the actions and the state of a running app that can be controlled, and what it marks for the panel (`BE_REFLECT_FIELD`, `BE_FUNCTION`). Before Play it says `No app is active`. While the demo plays, the panel shows `Demo` with a Reset button, an action for each other scene that switches to it (such as `switch_scene scene=BoardScene`), the state, and an empty list of fields, since the demo marks nothing.

There are more windows, and each is one menu item or one row of **All** away: the Profiler (`Ctrl+Shift+P`), Pool Strings (the engine's table of names), File changes, Shaders (below), Field Help (the texts of the tooltips), String Table and Theme Editor (the words and the colours of the screens; below), Activity (who is talking to the control API), Generate (pictures and sounds from an art service), Export, Attach (to another running app), History (`Edit` menu; section 5), Physics (below) and Preferences (`Ctrl+,`). Each has a `CLAUDE.md` next to its code, in `src/Widgets/`, for the exact rules.

You can edit a shader (a `.slang` file in `config/shaders/`) while the editor runs on a desktop: save it, and the picture follows in a few seconds, with no restart. A shader that does not build changes nothing on the screen, because the engine keeps the last good one. The Shaders window (`Assets` menu) then lists the shader, the file and line, and the error, and its button opens the file there with the command of Preferences, "Open files with".

The Theme Editor (`Assets` menu) edits the theme file of the app, `UIThemes.xml`. Pick a theme in the list and it becomes the theme of the running app; each colour token of it has a swatch and the four channels, and a change recolours the open screens at once. A token that the theme does not define itself shows the default theme's colour and is marked `(default)`: editing it defines the token in this theme. **Duplicate** adds a theme with the colours of the shown one under the name you typed. **Save** changes only what you edited, so the order and the comments of the file stay; **Revert** puts the file's colours back. If the file has `<contrast text="text" on="plate" min="4.5"/>` lines, the panel shows the ratio of each pair in the shown theme and marks the ones below their minimum with `Fail`; the lines belong to the app, and a file with none says so. The panel adds no token and deletes none, because the tokens are the names your screens use.

The Physics window (`App` menu) shows how many bodies the physics world of the scene has, how many are awake, its contacts and how long a step took; until the world has made its first step it says `No physics world is built`. **Pause** holds the physics alone while the rest of the app goes on, and a second click lets it run again. **Step** moves the paused physics on by one fixed step while an app plays, so you can watch a collision one step at a time. Switching to the app (`Ctrl+Shift+E`) resumes the physics.

### The MCP panel

The MCP panel (`Agents` menu, MCP) is where you connect an agent to the editor's [MCP server](agent-setup.md#connect-to-the-editor-no-python). It is not in the browser editor, which has no server.

- **The top line** says whether the server listens and where. **Start MCP** and **Stop MCP** turn it on and off; stopping ends every token given out. **Autostart** starts the server by itself when the editor starts, and is the same preference as in Preferences.
- **Clients** lists everyone who holds a token: `mcp` (the token in the file `mcp-token`, which cannot be revoked here) and one row for each token the editor gave out (`agent-1`, `terminal-1`, ...), with the time and the tool of the last call and the number of errors; point at the number to read the last error. The numbers count since the editor started. **Revoke** ends that token at once, and its program gets refusals from then on. **Show calls** opens the Console on that client's calls.
- **External agent** (closed until you open it) is only for an agent you start in a terminal of your own; a chat of the editor (**New chat**) connects by itself. It shows the text for Claude Code, OpenCode, Gemini CLI, Codex CLI, an [agent you added](agent-setup.md#add-an-agent-of-your-own) or another MCP client, with `YOUR_TOKEN` in place of the secret. **Copy setup** makes a new client (`agent-1`, `agent-2`, ...) and puts the text with its real token on the clipboard, and nowhere else: not on the screen, not in the log. Its token is in the memory of the editor only: quitting the editor or **Stop MCP** ends it (**File > Restart Editor** hands it on to the new one). What keeps working when you start the editor again is a setup that you write by hand with the token of the file `mcp-token`. The lines hold a secret: paste them into a terminal and nowhere else. A project made by the engine already carries the files that name the server, so there the two `export` lines are enough (OpenCode 2 is then started as `opencode --standalone`). Codex is the exception: no file of the project names the server for it, so after the two lines you start it with [its own line](agent-setup.md#codex).

### Chats

A chat is a real program in a window of its own: your shell, Claude Code, OpenCode, Gemini CLI, Codex CLI or an agent you added. It is how an agent works on the content of the app. On Windows the Shell chat runs PowerShell: `pwsh` when you have it, else Windows PowerShell, and `cmd.exe` on a PC with neither. The agent is not part of the editor: it is your own program, started in a pseudo-terminal, and it edits the app through the editor's [MCP server](agent-setup.md#connect-to-the-editor-no-python), so everything it does shows in the Activity window under the name of its chat. This part of the page was read from the code and its notes, not run with a logged-in account.

- **A window for each chat.** Press **+** (New chat) in the toolbar, or **Agents > New Chat...**, and pick a program in the window that opens: Shell, Claude, OpenCode, Gemini, Codex or an [agent you added](agent-setup.md#add-an-agent-of-your-own). A program the editor does not find is greyed out, and its tooltip says why. The chat opens as a window named `Claude 1`, `Claude 2`, `Shell 1`, ... in the column on the right, where the chats are tabs; a new chat shows a hidden column, and you can drag one out to float it. Before the first chat the column holds a window **Agent** with a **New chat...** button. At most eight chats are open. Closing the window ends the program, and asks first while the program runs.
- **The MCP server starts when you ask.** A chat never starts without it. With the server off, a new window shows one line and one button, **Start MCP and begin**: it starts the server and then the program. With the server on, a new window begins at once. A chat that was begun before the server was restarted offers **Restart with MCP**.
- **A token for each chat.** The chat gets its own client `terminal-1`, `terminal-2`, ... and the program reads the address and the token from its environment (a project made by the engine names the server in its own files). The token is never shown. It ends when the window closes or the chat begins again. Claude Code gets the `bagi-editor` server on its command line from the chat's own variables, so it finds the editor in any folder and asks nothing, and it learns that it runs inside the editor. In a project, in the editor app or in the demo it is also told that its task is the open content and to use the editor's tools, not to edit content files by hand or change engine code; in any other folder (a developer's checkout) it is told no more than where it runs. Codex, too, gets the server and the same text on its command line (written from its documentation, not run).
- **Show calls and Revert.** **Show calls** opens the Console on the chat's calls. **Revert** undoes the newest steps of the History window that the chat's agent made, only while nothing of yours is on top of them, and it stops at a change you kept ([What an agent changed](#what-an-agent-changed)).
- **The insert buttons** (**Node path**, **Asset path**, **Editor context**) in the top row paste the path of the selected node, of the last picked asset or the editor's context straight into the program, without Enter, so you read it there first; they are grey while there is nothing to paste or the program does not run. **File** hands the chat's title to the Todo panel as a new entry when that panel exists; it does not open the panel for you.
- **The mouse.** The wheel scrolls back through a chat's output. A program that asks for the mouse, as full-screen ones often do, gets the wheel and the clicks instead.
- **A chat stays while you try the app.** Switching to the app with `Ctrl+Shift+E` does not end a chat: its program goes on working, and it is where you left it when you return. Quitting the editor ends the programs.
- **The windows come back.** At the next start the chats you had open return as windows that have not begun: each shows a **Begin** button (**Start MCP and begin** while the server is off), and no program runs until you press it.
- **Nothing is saved until you ask.** The agent saves the scene or a content file only when you tell it to. Its scene changes are unsaved changes of the scene, and **Undo** takes them back.

**Yours and the agent's.** Violet is yours: what you selected has a violet fill and, in the hierarchy and in some lists, a bar at its left edge. Teal is an agent's: when one changes a field, the row of the node in the hierarchy and the field in the inspector get a teal bar at their right edge, and a line under the field names the agent. The side of the bar tells the two apart even without the colour. While the change waits for your decision, that line says what the field held before (`was 0`); [the next section](#what-an-agent-changed) has the rest.

### What an agent changed

What an agent changes through the editor waits until you decide about it. The changes stand in cards above the screen of every chat. Where no chat runs the agent, such as with an agent in a terminal of your own, the column on the right holds the cards in a window named **Agent**, and it goes away with the last decision (or, with changes kept without asking, when you clear their list). A column you hid with **Agent** stays hidden. The phone layout shows no cards. This part of the page was read from the code and its notes, except the card of a scene change.

- **A card** is the changes of one agent that follow one another, a line each: the node, the field and `before -> after`. A long card says how many more there are. A click on a line selects the node or shows the file.
- **Keep** takes the card off the list, and no **Revert** takes it back after that. **Revert** takes it back, and Redo brings it again.
- **Only the newest changes can be reverted.** An older card has its **Revert** greyed, and the tooltip says why: something newer is on top, yours included.
- **A card warns you before you press** when your own edit joined the agent's group (Revert takes it back too), and when the change is already saved (Revert changes what the editor holds, and Save writes it to the file).
- **A file the agent made, rewritten or deleted** can only be kept: no Undo holds it. Files the agent wrote with its own tools are not listed at all, and neither is a Luau script file, which is written at once. A restore point brings a script back (below).
- **The marks** stay while a change waits. The node's row in the hierarchy has the teal bar, the Viewport outlines the node, the inspector says what the field held, the window of a changed config or other file lists its old values, Files lists the file under **Changed by agent**, and the tabs of the Scene Editor and Files show how many wait.
- **The list lasts as long as the Undo history it is made from.** Another scene, a reload of a changed file or a restart of the editor drops cards; the content stays as it is. While the app plays, the cards list what was changed during the play, with no Revert: Stop takes that back anyway.
- **An edit the agent makes through a panel or a command** of the editor counts as yours and is not listed.

**Without asking.** Check **Keep agent changes without asking** in `Preferences > General`, or above the cards, and nothing waits: each change is kept as it appears, and is listed under **Kept without asking** until you press **Clear list**. It waits while an edit group is open and during a Play. There is no **Revert** then; Undo still takes a step back, and a restore point brings a file back, in a project folder only. An agent cannot turn this on.

An agent reads the same list with `editor_changes` and settles it with `editor_change_settle`. It can settle any card, so tell it when you want to decide yourself.

**An earlier version of the files.** With a project open, the editor keeps restore points of its files: one when it opens, one after each call of an agent that changed a file, and one after your save. Your save is any file the editor writes into the project, and one is also made before you delete or rename a file in Files. A file that cannot be read, such as one another program holds, is left out of the point: the editor says which in a notice and in the Project files tab, and a restore leaves that file as it is. Ask the agent to go back, such as with "bring back the script as it was before your change": it reads the points with `project_history` and restores one, or some of its files, with `project_restore`. You can do it yourself: in `Edit > History`, the **Project files** tab lists the points, the newest first. A row's button asks first, lists the files it would change, and restores all of them or one. The files as they were stay a point, so a restore can be taken back too. It is refused while something is unsaved, while the app plays and while the editor is attached to a running program. The points lie in `.bagi-backup/history/` of the project and are not sent with it. An app with sources of its own has no points: its earlier versions are in git.

**Replacing an asset.** An agent can put a new version of a model, picture, sound, font or height map over the old one, and what uses the file takes it. It does so without asking when the old content was made by an agent, or when you keep agent changes without asking. For any other file it asks you in its chat first. The same goes for a project without restore points. In a project folder a restore point holds the old version, so the agent or you can bring it back.

**Where the sources of assets go.** Keep the scripts and `.blend` files that make your pictures and models in a folder `sources` at the top of the project. An export leaves it out; sending the project and the restore points take it.

**What goes with your message.** An agent's chat (not the Shell) says above its screen which node or file goes with what you write: the node selected in the Scene Editor or the file selected in Files, whichever you chose last. When you type a message and press Enter, its path is added to the end of it. Press **x** beside the line to send nothing; choosing another node or file attaches it again. Nothing is added to an empty Enter, to a one-key answer of a menu or to a command that starts with `/`, `!` or `#`.

### The editors of a field

Most rows of the inspector are a number, a checkbox, a line of text or a list. Some fields get an editor that knows what they mean:

- **A transform** of a flat scene shows `x`, `y`, `rotation` in degrees, `scaleX` and `scaleY`. A node with a 3D component (a mesh, a model, a camera, a light), and one with a depth (`z`), a depth scale or a turn out of the screen's plane, shows `x`, `y`, `z`, three angles in degrees (`rotationX`, `rotationY`, `rotationZ`) and three scales. The viewport has no gizmo for a 3D node without a `RectComponent`: move it with these numbers.
- **A colour** is a swatch that opens a picker, with the four channels beside it. An edit of a colour that takes its value from the UI theme makes it a plain colour.
- **A point, a size or a rectangle** is one row of numbers that you drag. The **anchor** of a UI element is a list that opens as a grid of the nine points and Stretch.
- **A file** (a texture, a sound, a font, a 3D model) has a button before its text that opens a searchable list of the files of that kind. A texture shows its picture in the list and when you hover the button. You can also drag a file from the Files panel onto the field, or type a path (the sprite renderer's inspector only picks and takes a drop).
- **A sprite** has the same kind of button over the sprite library, with a picture of each sprite.
- **A node** has a button that opens the tree of the scene. The demo has one: `emitterNode` of the `DemoControlsComponent` on the node `Panel`. The field holds the node's name only, so the list and the button's tooltip warn you when no node, or more than one, has that name.

The same editors appear in the typed fields of a config. A field gets one by its type (a colour, a point) or by a mark in the code: `asset(Texture)`, `drawer(sprite)` or `drawer(node)` in its `BE_FIELD_ATTRS` ([Config and reflection](config-and-reflection.md)). An app adds an editor of its own with `RegisterFieldDrawer`, for a type or for a name that a field asks for; `src/Widgets/FieldDrawers/CLAUDE.md` shows how.

### Materials

A material says how something is drawn: a shader, how it is blended and the values the shader reads. It is a file whose name ends in `.material.xml`, kept under `assets` or `config`, and one file serves every object that names it.

There are two kinds. A **sprite material** is for a flat picture, and its shader is a sprite shader. The engine ships four in `assets/materials/`:

- `SpriteFlash` paints the picture over with one colour.
- `SpriteGrayscale` takes its colour away.
- `SpriteDissolve` burns it away in patches with a lit edge.
- `SpriteOutline` draws a line around what is opaque. It stays inside the picture's own rectangle, so the picture needs a transparent border.

The Vulkan, SDL GPU, WebGPU and WebGL renderers draw them. The `SDL_Renderer` backend, which headless runs use, draws the plain picture. To give one other values, copy the file into your app under a new name and set them there:

<!-- illustration: an app's own copy of a stock material with another colour -->
```xml
<Material shader="SpriteFlash">
  <parameters>
    <item name="color" x="1" y="0.2" z="0.2"/>
  </parameters>
</Material>
```

A **surface material** is for a 3D shape or model. None ships with the engine, so this one is made up:

<!-- illustration: the engine ships no surface material, this is one an app would write -->
```xml
<Material cull="None">
  <parameters>
    <item name="tint" x="0.2" y="0.6" z="0.9" w="1"/>
  </parameters>
  <textures>
    <item name="baseColor" texturePath="assets/water.png"/>
  </textures>
</Material>
```

A root with no `shader` is the engine's lit surface. `tint` is a colour written as you pick it, and whatever a file leaves out has the default.

**Assign it.** For a sprite material: pick a node with a sprite renderer, or the `UIImageComponent` of a UI element, open **material** and pick the file in its `materialPath` field. The `x` below it is this object's own strength of the effect, added to the material's, so two objects with one material can differ. On a sprite renderer a clip can animate it; on a UI element it cannot.

For a surface material: write the file, pick a node with a mesh or a model renderer, and pick the file in its `materialPath` field.

**Edit it.** Double-click the file in the Files panel. Its window has the shader, cull, blend and the two depth switches, then a widget for each value and each texture of the shader: a swatch for a colour, numbers you drag, and the two picking buttons for a texture (a file or a sprite; picking one clears the other). A sprite material reads neither cull nor the depth switches, and has no picking buttons for the picture it is drawn on, which the object gives. Whatever uses the file changes while you drag. Letting go makes one undo step, and **Save** writes the file and keeps its comments. A small button next to a value the file sets takes it out of the file, back to the default. A name that the file sets and the shader does not have is listed at the bottom, where you can remove it. A control client edits the same document, so what it writes shows in the window.

**Watch it.** Above the values the window shows the material. A sprite material is drawn flat on **Picture**: with none picked, a disc in four colours with room around it, so that an outline has somewhere to go. The four **Values** sliders are the `x y z w` of one object; try them here, they are not written to the file. A renderer that draws no materials shows the plain picture and says so. (Seen in an editor with a hidden window on a Mac: the outline on the disc, and the first slider burning the dissolve material away. Not observed: picking a picture.)

For a surface material it draws a shape, chosen in **Shape**: a sphere, a cube, a flat square that faces you, or `Model`, which asks you to pick a model file. Drag the picture to turn it. It follows every change, unsaved ones too. It is lit by the light of the active scene, so you see the colours as that scene would, without shadows. The shape is not part of the file. (Seen in a headless editor: the window of a file like the one above, with its widgets. Seen in an editor with a hidden window on a Mac: the sphere, the cube and the square in the colour of `tint`, and a drag that turns the cube. Not observed: assigning a file to a node, picking a model, the picture during a drag of a value, and dragging, picking and saving the values, which are read from the code and its tests.)

## 3. A small task: make the fountain stronger

The demo's fountain of sparks makes 40 sparks a second. You will raise it, look at what the engine says, find the sprite it draws, and save.

1. **Find the node.** Press the **Scene** tab on the left to open the Scene Editor. In the hierarchy open `Root`, then `Particles`, and click `Fountain`. The inspector shows three components: `TransformComponent`, `RectComponent` and `ParticleEmitterComponent`.
2. **Open the emitter.** Click the arrow of `ParticleEmitterComponent`, then the arrow of `effect`. The fields of the effect are rows: `looping`, `rate` (40), `burstCount`, `maxParticles` and so on. Scroll down: `spriteId` says which sprite each spark is.
3. **Change a number.** Double-click `rate`, type `120` and press Enter. The Scene Editor shows `(unsaved changes)` next to Save. Nothing moves yet: the editor edits the scene, and no app is running, so the fountain is still and the label under the slider of the scene's panel has no number.
4. **See it move.** Press **Play**, a button of the toolbar (also `App > Play / Stop`). The app starts on the scene as you have it now: the fountain sprays and the label reads `Emission: 120 / s`. You did not touch the slider. The demo's panel reads the emitter every frame and shows what it finds, which is the point of [the page on input actions](input-actions.md): a widget holds no state of its own. The viewport gets a frame in the warning colour and shows the mark `Playing: changes are discarded at Stop`. The pause button (`F6`) holds the app and adds a `Paused` mark, `F7` steps one frame while it is held, `F6` again lets it run, and the speed button of the toolbar (it reads the speed in force, `1x` at first) opens the speeds from `0.1x` to `4x`. A button of these that is greyed out says in its tooltip what it needs. Now press **Stop** (filled, where Play was). The scene is as it was when you pressed Play: your `120` is still there, still unsaved. (Not observed: the headless run that this page was written from holds the clock itself, so the pause, the step, the speed and the spray are read from the code.)
5. **Find the sprite.** Press `Ctrl+P` (`Cmd+P` on a Mac), type `sprites` and run **Files: Show Sprites**. Files takes the place of the Scene Editor on the left, with `TextureLibrary.xml` chosen in the tree and its sprites under it. Drag the line above the file's name up to give them more room. Click `DemoSpark`, the sprite of step 2, which you find by scrolling the list. Below the list are its texture, a preview of the texture with the sprite's rectangle outlined, and the numbers of that rectangle. Files and the inspector are two views of two files: the inspector edits the scene, the library edits what a sprite id means.
6. **Open the Console.** Press `Ctrl+Shift+L` (`Cmd+Shift+L` on a Mac). The Console, a window with the log, opens under the Viewport. The four toggles at its top filter by level, the combo by category, and the box by text: type `Control` and two lines are left, the control port and the client that connected. At the foot is a command line that runs a method of the control API: type `ping` and Enter, then `status`.

   ![The Console: two log lines are left by the filter Control, and the command line has answered ping and status](img/editor-console.png)

   The same Console is how you read what the engine did: the lines of the log have the file and the line of the code that wrote them, on the right.
7. **Ask what is unsaved.** Type `editor_state` in the command line. It answers `"anyDirty":true`, and a row for the scene says `"dirty":true`: that row is the same flag as the words next to Save.
8. **Save.** Press `Ctrl+S` (`Cmd+S` on a Mac), which saves the scene whatever panel is open, or press the **Scene** tab and click Save. A note `Scene saved` appears, and the Console has a line `Saved config 'SceneConfig' to ...`, with the path of the file it wrote, which is in your overlay. Type `editor_state` once more: `"anyDirty":false`.
9. **Check the file.** `$HOME/bagi-scratch/config/SceneConfig.xml` has `rate="120"` on the fountain's effect, and `git status` shows nothing. Delete the folder to start from the demo again.

When it is done: the Hierarchy, the Inspector, Files and the Console each showed one thing of the same node, and only the Scene Editor wrote a file.

### A particle effect with presets

The inspector shows an effect as a long list of rows. The **Particle Editor** shows the same effect of the picked node next to a preview, and keeps a few ready effects to start from.

1. **Open it.** Pick `Fountain` as in the task above, then choose `Scene > Particle Editor`, which opens on the left in place of the panel that is there. The panel names the node and shows the buttons **Pause**, **Restart** and **Burst**. The fountain sprays in the viewport at once, though no app is running: the panel steps the emitter itself, and the viewport outlines where the sparks are born, the cone they fly in and how far they can reach at most.
2. **Apply a preset.** In **Presets** press the button of the row `Sparks`. The whole effect is replaced by a burst of 30 sparks, and the preview starts over. It is one step of the undo history, named `Apply particle preset Sparks`. The seed is replaced too, because a preset is a complete effect and half of one would be a mix nobody named.
3. **Change a field.** Under **Emission** drag `burstCount` to 60. Sparks is a one-shot burst, so the viewport shows the new count only after **Restart** or **Burst** (a looping effect shows a change at once). A drag of several frames is one undo step.
4. **Undo.** Press `Ctrl+Z` twice: the count goes back to 30, then the fountain is as it was.
5. **Save your own.** Redo twice, type `My sparks` in the box above **Save as preset** and press the button. The preset is listed with `App` in the origin column. It is written into the file `AppParticlePresets.xml` in the app's `config` folder (in the overlay, when the editor runs with one), never into the engine's file; an app preset of the engine's name wins over it. Names are 1 to 48 letters, digits, spaces, `_` or `-`; the button stays disabled for any other text.

The effect itself is saved with the scene, as before (`Ctrl+S`): a preset is only a copy to start from. (Not observed: this was written from the code and its tests, not from a window.)

## 4. Commands and hotkeys

Everything the editor can do is a **command**: a menu item, a button, a key and a row of the search all send the same one. `Ctrl+,` opens Preferences, whose second tab lists every hotkey and lets you rebind it.

**The search.** Press `Ctrl+K` or `Ctrl+P` (`Cmd` on a Mac), or click the field at the top. One list finds the panels, the scenes, the files, the nodes of the open scene and the commands, and each row says which it is. Type a few letters of what you want, pick with the arrows and press Enter, or click: a panel opens, a scene is opened, a file is shown in **Files**, a node is selected in the **Scene** panel and a command runs, with its chord written beside it. With nothing typed the list has what you chose before, the files you opened last, the scenes and the commands. A long list of files or nodes is cut, and a line says how many more there are: type more. A command that cannot run now is not listed, and one that ends your session, such as Quit, is never what a plain Enter runs: press the down arrow first.

If you bind `Ctrl+K` to a command of your own, it runs that one and `Ctrl+P` stays the search.

Moving and pinning a panel are commands too, and each takes the id of a panel: `view.movePanelLeft`, `view.movePanelBottom`, `view.movePanelRight`, `view.movePanelWindow`, `view.pinPanel` and `view.unpinPanel`. So an agent does with them what you do with the buttons, and reads where each panel stands in `places` of `editor_panels`.

The chords worth knowing:

| Chord | Does |
|-------|------|
| `Ctrl+Shift+E` | switch the app and the editor ([Run the demo](run-the-demo.md), section 2) |
| `Ctrl+S` | save the scene |
| `Ctrl+Shift+S` | save the config chosen in Files, or the one of the config window you work in |
| `Ctrl+Z`, `Ctrl+Shift+Z` | undo and redo a change of the scene, of a config or of a dragged sprite rectangle (section 5); in a text field they take back your typing. They cannot be rebound |
| `Ctrl+K`, `Ctrl+P` | the search: panels, scenes, files, nodes and commands |
| `Ctrl+Shift+L`, `Ctrl+Shift+G`, `Ctrl+Shift+P` | the Console, the App panel, the Profiler |
| `F6`, `F7` | while the app plays: pause or resume it, step one paused frame |
| `F8` | where a click on the viewport goes while the app plays: to the app (`Clicks: App`) or to the editor (`Clicks: Editor`) |
| `F9` | save the picture of the viewport as a PNG (section 2) |
| `Alt+Left`, `Alt+Right` | the previous and the next node you selected |

Play and Stop have no chord of their own; Preferences can give them one. On a Mac, `Ctrl` in this table is `Cmd`, except in `Ctrl+Shift+E` and `Ctrl+Shift+P`, which are the real Ctrl key. A hotkey needs `Ctrl` or `Alt`, or is an F key, so typing in a text field never runs a command. In the hierarchy, `F2` renames the node, `Delete` or `Backspace` deletes the selection, `Ctrl+D` duplicates it and `Ctrl+F` goes to the search; in the viewport (while clicks are the editor's) `W`, `E`, `R` and `C` pick the move, rotate, scale and collider handles, `X` turns them between the axes of the world and of the node, and `F` frames the selection. These keys work while the Viewport or the Scene Editor has the focus, so they work right after you click a node. With nothing to frame, `F` resets the view and says so. `Delete` or `Backspace` deletes every selected node when the Viewport has the focus, or right after you click a node in it. That is one step that undo takes back, and the root and locked nodes stay. In the hierarchy list the same key deletes every selected node too, and so does **Delete** in the right-click menu of a selected row. To select several, hold `Ctrl` (`Cmd` on a Mac) and click a row or a node in the viewport to add it or take it out, or hold `Shift` to add it. The eye and the lock of a row appear while the pointer is on it, and stay while the node is hidden or locked.

**Leaving with unsaved changes.** File > Quit, File > Restart Editor, closing the window and the switch to Play (`Ctrl+Shift+E`) ask first while something is not saved: the scene, a config, the sprite library, a node file, a screen. The dialog names what it is and has **Save**, which saves all of it and then goes on, **Discard** (**Don't Save** at the switch, where the changes of the scene go on into Play) and **Cancel**. When something cannot be saved, for example the scene while it plays, the dialog stays and says so. Over the control API, `editor_command` with `file.quit`, `file.restart` or `mode.toggle` is refused while something is not saved, until it says `discard`, and shows no dialog. The call `quit` is different: it ends the program at once and drops what is not saved. (Seen for File > Quit in a headless editor; closing a window was not observed.)

While the app plays, the **Clicks** button of the viewport's toolbar says who gets a click on the picture, and a press on it or `F8` flips that. With `Clicks: Editor` a click picks the node under it (the top one; click the same spot again for the one below it, and after the lowest you are back at the top). With `Clicks: App` the app gets the click as a window would give it (for example the demo's `Burst` button), and the tools and `Snap` are off. Hold `Alt` to use the other one for a single click. While no app runs every click is the editor's, so there is no such button.

To move a node, drag it by its body with the move tool (`W`), or by the handle in the middle of the selection. Dragging a node that is not selected selects it on the way; dragging a selected one moves the whole selection, as one step that undo takes back. A locked node does not move. A press that does not move changes nothing, whatever `Snap` says.

**Save the moment of a playing app** with `App > Save State` and go back to it with `App > Load State`, to try the same thing several times. Both use the file `quicksave.state.xml` in the editor's own folder; a command can name another file, which is how an agent keeps several moments. A short notice says done and how many things the file does not hold, and the log names each. While no app plays, the notice says why nothing happened. What a file holds and what it does not: [Save the moment and return to it](control-api.md#save-the-moment-and-return-to-it). (Not observed in a window: the two commands were run through the control API.)

The collider handles (`C`, or the fourth tool button of the viewport's toolbar) show the box, sphere and capsule colliders of the selected node as outlines. Drag a handle to resize one: a box and a capsule grow on both sides of their middle, and `Shift` keeps the shape of a box that you drag by a corner. With `Position` checked under `Snap` the size goes in its steps (`Ctrl` held at the press flips that), and `Esc` takes the drag back. A size of 0 means "as large as the node", and it stays 0 until you drag it. Polygon and chain colliders have no handles, and a locked node shows none. Where there is nothing to drag, a line in the corner of the picture says why.

## 5. What a change does

- **A scene change** (the inspector, the hierarchy, the handles of the viewport) shows at once and is **not on disk** until Save. Save edits the scene in its file where the one in the editor differs from it, and keeps the rest as written ([Run the demo](run-the-demo.md), section 5).
- **While the app plays** you can still change the scene, to try a value. **Stop** brings every scene back as it was at Play, so those changes, and what the app did, are gone. Save of the scene is disabled until then (the chord says to press Stop first), and the undo steps you had before Play are there again after it.
- **Undo** takes a change of the scene, of a config, of a node file open in its window or a rectangle dragged over a sprite's picture back, and redo makes it again: the two chords, or the `Edit` menu. They act on one document, so that one press never changes two: on a config if you worked on it in Files or in its window last, on a node file if you worked in its window last, on the sprites if you worked on them in Files last, on the scene if it was the Scene Editor or the Viewport. A node file's steps are those of its window: a field you let go of, a checkbox, a layer. Other windows and menus leave that choice as it is. `Edit > History` names what it lists, shows its steps, the oldest first, marks where you are and what is undone, and a row's button goes there. One gesture is one step: a drag of a number or of a handle, a typed name. In the scene a step can be a field or a checkbox of a component, a Reset, a component added or removed, a node added, deleted, duplicated, moved, renamed or put on another layer, a Revert of what an instance of a node file overrides ([A prefab and its overrides](prefab.md)), a move, a turn or a resize in the viewport, a resize of a collider, and `Use on selected` of the Generate window. In a config it can be a field, the `enabled` box, a change of `type`, or, in the XML tree, a value you confirmed with Enter. A control client's write to an authored node (`scene_set`, `scene_set_node`) is a step like an inspector edit; a write to a generated node, or to one below it, is no step and does not mark the scene unsaved. Undo back to what you saved and `(unsaved changes)` goes away.
- **What undo does not take back:** an edit of a sprite other than a dragged rectangle (and such an edit forgets the drags before it), an edit in Field Help or the App panel; a file that was written (by a Save, or the sprite or sound that Generate made); the hide and lock switches of the hierarchy; anything in an attached program. A deleted node or component comes back as a loaded scene would make it, so what the app kept in it outside its saved fields starts anew. The scene's steps belong to the active scene: another scene starts with none. They also go when a node file changed on disk and the editor built instances of it again. A config's steps stay over its Save, and go when you choose another config while this one has nothing unsaved and no window of it is open, press Reload or the file changes on disk. A node file's steps stay over its Save, and go when the file changes on disk. A node or a component added or removed in a node file is not a step, because the window does not do it. Only the latest steps are kept.
- **A config change**, made in Files or in a config's window, is kept in the editor until its Save. Save writes only what you changed into the loaded document, so the comments and the values you did not touch stay as they were. If the file changes on disk under it, the editor drops your unsaved edits and says `changed on disk`; [Config and reflection](config-and-reflection.md) tells how the engine reloads a config.
- **A file changed by another program** (your text editor, git) is noticed by the engine on a desktop, which watches the content folders. The File changes window (`Assets` menu) has a Rescan button: it lists the files that differ from what the engine knows, and Apply all takes them.
- **The sprite library** has a Save of its own, above the list of sprites.
- **Save them all** with the button after Undo in the toolbar, or with `File > Save All` (in the search too). The button says `Saved` while nothing waits, `Save` for one file and `Save 3` for three, and its tooltip names the files. `Ctrl+S` still saves the scene alone. While the app plays the scene and its node files are left out, and the tooltip says to stop first. A file that two editors hold unsaved changes of is saved by neither. A note names what stayed unsaved.
- The Saves (the scene, the open config, a node file, the library) each have a flag of their own, and `editor_state` lists them.

## 6. In a browser

The same editor runs in a web page when the app is built for it with the editor ([the web build](web-build.md) tells how the page is made). The live demo that the [README](../../README.md) links is the app, and the editor is a build of its own.

What is different. The writer built the page (`web-editor`) and drove it in a headless Chromium on a Mac, so what a line calls seen was seen; the rest is read from the code and its notes (`src/Widgets/EditorLayout/CLAUDE.md`, "The editor in a browser") and **not observed**.

- **There are no chats and no MCP panel in a page.** The page cannot start a program or serve a socket, so it offers no button for that and has no chat column, and the search does not list `Workspace: Chat` and `Workspace: Agents`.
- **A notice opens with the page**: a window titled `Your edits are kept in this browser` says that what you change is kept in this browser for this page, that a reload brings it back, that File > Export Changes downloads what you saved as a zip for `tools/webedit/apply_edits.py`, that File > Discard My Edits drops it and brings back the content the page came with, that deleting or renaming an asset is not possible yet, and that the editor's preferences, hotkeys and layouts are kept too and Discard My Edits leaves them. When the browser refuses to store the edits, it says `Nothing is kept` instead, and that those settings start over too. Seen: the window with this text, closed with its `OK` button. Not observed: the `Nothing is kept` text.
- **Where an edit lives.** Every save of an editor lands in a folder of the page's file system above the content the page came with, and the page keeps that folder in this browser (IndexedDB), one per app and per page address. Seen: a file written below that folder was still there after a reload, and gone after the page's discard call (what File > Discard My Edits runs) reloaded the page; the menu item and its confirmation window reloaded the page too. Not observed: a save made with the panels; the desktop tests cover that the writers use the folder.
- **The editor's own settings.** Preferences, hotkeys, the places of the panels, named layouts and the layout of the windows (`imgui.ini`) are kept the same way, one set per app and page address, and are there after a reload. They are no edit of the content: Export Changes leaves them out and Discard My Edits keeps them. Seen: a preference (the grid over the viewport) and a panel border moved with the mouse were there after a reload, and again after File > Discard My Edits. Not observed: hotkeys, the places of the panels and named layouts.
- **Leaving with unsaved changes.** While the scene, a config, the sprite library, a node file or a screen has unsaved changes, the browser asks before it closes the tab, goes Back or reloads, also while you play after an edit of the scene. It shows its own wording, and only after you have clicked in the page. After a Save there is nothing to ask about. Seen, with a change of the scene made and saved through the control API: closing the tab, Back and reload each raised the browser's question, and the editor went on running after the answer to stay; after the save, and after a confirmed Discard My Edits, the page reloaded without a question. Not observed: the other kinds of unsaved change, an app in play, and the words a browser shows.
- **Taking the edits out of the browser.** File > Export Changes downloads a zip of every file the editor saved in this page, with the app's name, the commits and content version of the build **your edits were made on** (not always the build the page is now) and a checksum of each file. `python3 tools/webedit/apply_edits.py <zip>` run in the app's checkout puts those files into the app's content folder, and refuses with nothing written when a file changed on both sides (`--dry-run` shows the plan first). Only saved changes are in the zip: what the panels still hold unsaved is not, and a deleted or renamed asset cannot be made in a page, so it is never exported. Until you export, an edit stays in this browser: clearing the site's data, or another browser, loses it. Seen: the page's export call, made from a script on a page of the editor build, downloaded a zip that the tool's own reader accepted, with the app's name, the commits of the page's manifest, the page's content version, the file as saved and no deleted file; an export with nothing saved was refused with a message and downloaded nothing; the zip a page downloaded was applied by `apply_edits.py` to a fresh temporary git checkout: the file arrived, and a second run found it unchanged. Not observed: the menu item, the message that reports the result, the browser's own download window, and a zip applied to a checkout of a real app.
- **Two builds.** The page notes which build your edits were made on (the commits it was built from and its content version) in a small record kept with them, written with the first save that reaches the browser's storage. When you open a page of another build than that record (a newer deploy of the same app and address), the notice is replaced by a window titled `Your edits are from another build`, which says that the files of your edits still win over the new content. It has three buttons: **Export Changes** (the same as the menu item; the window stays open), **Discard My Edits** (closes it and asks the usual confirmation) and **Keep Editing**. The page never drops your edits by itself. Keep Editing leaves the record as it is, so the export keeps naming the older build until you discard; `apply_edits.py` then compares your files with that build, which is how it tells your change from the newer deploy's. A page that finds edits but no record (they were made before pages wrote one) shows a window titled `Your edits may be from another build` instead, and its export names the page's own build, which may be wrong: check the result before you apply it. Seen, with a script on a page of the editor build whose `manifest.json` was served with other commits after a reload: the record was stored with the first flush and read back after a reload as the same build; on the page of the other build the page said `changed` with a text that names the first seven digits of both builds, the export named the older build, and the discard left an empty layer recorded on the new one. Not observed: the window and its buttons (they are drawn on the canvas), a real deploy, and the window for edits with no record.
- **The app waits for Play**, as in the desktop editor: until then the scene stands as its file has it. Not observed.
- **The same layout**, without the chat column: the Viewport at the start, the tabs on the left and **All** under them, which lists the panels that a page offers. In a page that is not wide, drag the border of the Scene Editor if its Inspector is cut off. Not observed in a page.
- **Hidden:** Generate, Export, File changes, Shaders and the Profiler's Chrome trace, because each needs a program or a folder that a page does not have. Save State and Load State are hidden too: they were not tried in a page. Attach is hidden as well: a page opens no link to another program. The `...` menu of the viewport has no **Save picture**, because a file that a page writes is gone at the next reload. Preferences has no "Open files with".
- **The keys.** `Ctrl` or `Cmd` with `S`, `P`, `,` and the other chords of the table above work, and the page stops the browser's own reaction to them (so `Cmd+S` does not open the browser's save dialog). On a Mac page `Cmd` is the editor's `Ctrl`: in the run, a press of `Control+S` did nothing, and the Save button worked. `Ctrl+C`, `V` and `X` are left to the browser, because it allows the clipboard only after a gesture of yours. `Ctrl+W`, `T`, `N` and `Q` belong to the browser and cannot be hotkeys.
- **File > Quit** ends the app and leaves the page stopped until you reload it. A phone is not a target.

## 7. The Todo tab

The Todo window (the **Todo** tab on the left, or `Agents` menu, `Todo`; closed until you open it) is the editor's way to the todo store of the project, without an agent and without a chat. It has three tabs.

- **New entry** is the form. Write a title and a text, pick an area and tags, and press **Send**. The **Context** box shows what goes with the entry: the node and the asset you have selected, the scene, the app, the commit of the engine's checkout, the path of the last viewport picture and the end of the log. Switch **Attach context** off to send none of it. The entry goes into the inbox of the area.
- **Entries** lists the open entries of the store with a search and filters, among them **Mine** and **About here** (the entries filed with the node or the asset you have selected). Click a row to see its card and its history. The tab only reads: it changes nothing in the store.
- **Workers** shows the todo loop's workers, only where the engine's checkout has the tools for it (`tools/todo/worker.py`); a downloaded editor does not show the tab.

**Waiting entries.** What you send is written to your editor's folder first and goes to the store from there. While the store does not answer, or answers no, the entry waits in the list under the form, and nothing is lost when you close the editor. A refused entry shows the store's words and can be taken back into the form. A refused entry you take back stays in the list until the edited one is sent. When the store refuses your sign-in, the entries keep waiting and the tab offers **Sign in** again. An entry written for another store is not sent by itself: **Send now** sends it to the store you are signed in to.

**Signing in.** The tab needs your own sign-in, and the editor does it itself, so you need no Python:

1. Press **Sign in**. If you already used `todo.py login` on this machine, that sign-in is taken at once and you are done. Otherwise the person who runs the store gives you its address, for example `https://todo.example.org`: open **Advanced** and type it into the field (the editor fills it in when it knows the store), then press **Sign in**.
2. The tab shows a short code and the address of a page, and opens the page in your browser when it is the store's own. Check that the code on the page is the one in the tab, and allow it there.
3. The tab notices the allowance within a few seconds and says `Signed in as <your name>`. **Cancel** stops the wait; so does closing the window. The **Open dashboard** button of the Entries tab appears once you are signed in. A code that is not allowed in time expires, and you press **Sign in** again.

The token the store gives is kept in the file `todo-login.json` in the editor's folder, which only you can read; the tab never shows it. Delete the file to sign out.

The writer could not try this against a real store: the steps are written from the code and the notes of the folder (`src/Widgets/Todo/CLAUDE.md`), and are not observed. The Todo window is not in the editor in a browser yet.

## What you did

You looked at what each panel is for, changed a number in one panel and found the effect in two others, saved, and asked the engine what was unsaved. You know where the chords are and what a change does before Save and after it.

Next: [The web build](web-build.md) builds the demo for a browser and serves it on your machine.
