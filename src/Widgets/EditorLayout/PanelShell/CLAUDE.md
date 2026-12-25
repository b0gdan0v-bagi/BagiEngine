# PanelShell: the panels and their places

The editor's panels as a person finds them: which panels there are and where each one stands. Editor only, part of `EditorLayout`. No class here calls ImGui.

## The catalogue

`PanelCatalog` lists every panel a person can open, and the panels list themselves, so a new panel file needs no second table. What a tab shows of a panel asset are its attributes `tab`, `icon`, `place` and `pin` (`BECore/Widgets/PanelAssets/CLAUDE.md`); `MakePanelCatalogEntry` turns an asset into an entry.

- **Listed:** an `AssetPanelWidget` of a `Docked` or `Floating` asset whose `command` the host offers, the Scene Editor (`MakeSceneEditorCatalogEntry`, a C++ window), and a document's panel, which has no command and is listed only while it lives.
- **Not listed:** dialog hosts, bars, chat windows, asset inspector windows and the Viewport, which is the middle of the editor and no panel beside it.
- An entry means "available in this host": nothing lists a panel the host cannot run.

## Places

`PanelShellModel` holds the place, pin and open flag of every panel, the sizes, the chat column and the last preset, per user in `panels.json`. It touches no window: the caller tells it what the screen shows (`Note`, every frame) and carries out what it answers before the next call.

- **One on the left.** A panel that turns open on the left, or whose window is moved there, closes the other left one. Under the viewport panels are tabs, and one that opens there comes to the front; a window of its own is just a window.
- **A move by the person** is a change of the place a window stands at between two frames, and becomes the panel's place. A window that merely stands elsewhere than the model says is no move, so a preset does not lose to a window not yet moved.
- **Press** (a tab or the panel's command): a closed panel opens at its place, a covered one comes to the front, one in front closes; a window of its own that is open closes.
- **Stored against shown.** The first word about a panel, and the one after a preset or reset, sets the screen by the stored flag; after that the screen is stored. A panel nothing is stored of stays as its asset says. A panel that comes and goes by itself (`PanelSighting::kept` false) keeps its own open flag.
- **A panel this run does not have** (another host, a closed document, an app's removed panel) keeps its stored state.
- **The rail** (`GetRail`): the pinned panels of this run by pin, then the other open ones in the order they opened.
- **Presets** are the workspaces of `WorkspaceCatalog`: the first `Left` slot is the left column, every other slot but the viewport is under it, and what the ready state lists as closed is closed. These places become the panels' own. The start layout is the `Chat` preset with default places, pins and sizes, so an app's panel that no workspace names stays as it is.
