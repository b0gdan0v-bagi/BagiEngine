# PanelShell: the panels and their places

The editor's panels as a person finds them: which panels there are, where each one stands and the dock that shows it. Editor only, part of `EditorLayout`. Of the classes here `PanelDock`, `PanelRail`, `PanelHeader` and `PanelAll` call ImGui.

## The catalogue

`PanelCatalog` lists every panel a person can open, and the panels list themselves, so a new panel file needs no second table. What a tab shows of a panel asset are its attributes `description`, `tab`, `icon`, `place` and `pin` (`BECore/Widgets/PanelAssets/CLAUDE.md`); `MakePanelCatalogEntry` turns an asset into an entry.

- **Listed:** an `AssetPanelWidget` of a `Docked` or `Floating` asset whose `command` the host offers, the Scene Editor (`MakeSceneEditorCatalogEntry`, a C++ window), and a document's panel, which has no command and is listed only while it lives.
- **Not listed:** dialog hosts, bars, chat windows, asset inspector windows and the Viewport, which is the middle of the editor and no panel beside it.
- An entry means "available in this host": nothing lists a panel the host cannot run.

## Places

`PanelShellModel` holds the place, pin and open flag of every panel, the sizes, the chat column and the last preset, per user in `panels.json`. It touches no window: the caller tells it what the screen shows (`Note`, every frame) and carries out what it answers before the next call.

- **One per column.** A panel that turns open in the left or the right column, or whose window is moved there, closes the other one of that column. Under the viewport panels are tabs, and one that opens there comes to the front; a window of its own is just a window.
- **A tab owed to a panel** (by a workspace, a loaded layout or a command's move) is stored until its window is there and nothing is left to open, because a window that appears takes the tab of its node. So a document's panel gets it when its document opens, also after a restart; closing the panel drops it.
- **A move by the person** is a change of the place a window stands at between two frames, and becomes the panel's place. A window that merely stands elsewhere than the model says is no move, so a preset does not lose to a window not yet moved.
- **A pin** is in three layers: the person's, else the last workspace's (`appPin`), else the asset's. A new one goes after the last, so an order below stays free: a panel its workspace or asset pins takes that order back. An unpinned panel that is open keeps its tab until it closes.
- **A workspace and the pins.** Taking any workspace clears the workspace layer. One with `<pins>` lists every tab in order: the person's pins go and no asset's counts until the next workspace, also for a panel that comes later. A panel a workspace places but leaves closed is pinned after the others, the person's unpin of it cleared: its tab is how it is reached.
- **A move by a command** (`PanelShellModel::Move`) stores the place as the person's, opens the panel and brings it to the front; in a column it closes the other one there, and the next `Note` sets the screen. Where the window stands until then is no move of the person.
- **Press** (a tab or the panel's command): a closed panel opens at its place, a covered one comes to the front, one in front closes; a window of its own that is open closes.
- **Stored against shown.** The first word about a panel, and the one after a preset or reset, sets the screen by the stored flag; after that the screen is stored. A panel nothing is stored of stays as its asset says. A panel that comes and goes by itself (`PanelSighting::kept` false) keeps its own open flag.
- **A panel this run does not have** (another host, a closed document, an app's removed panel) keeps its stored state.
- **Several editors share the file** (`EditorSharedFile`). Over another one's text a save puts only what this model changed, per panel and member, and the sizes, the order, the preset and the chat one value each. The open flag a panel got at its first sighting is no choice and is left out until it changes or a command, preset, reset or layout says it.
- **A retired panel** (`kRetiredPanels`: the engine moved what it did elsewhere) is the exception: what `panels.json` or a loaded layout holds of it is dropped, and the person is told once per editor, in a toast that says where it went.
- **The rail** (`GetRail`): the pinned panels of this run by pin, then the other open ones in the order they opened.
- **Presets** are the workspaces of `WorkspaceCatalog`: each panel takes the place of its slot (`Left`, `Right`, `Window`, else under the viewport) and is open or closed as the definition says, and what the ready state lists as closed is closed. These places become the panels' own. A said `chat` sets the column; only `Chat` shows it otherwise. The start layout is the `Chat` preset with default places, pins and sizes, and every panel with a command closed, floating ones too; a panel with none (a document's) stays as it is.

## The list of all panels

`PanelList` answers what a person or an agent can open, with no ImGui: every catalogued panel, the Viewport and the debug panels of the active app (`AppEditorTools`). A row of the last two has no pin and no place; a debug panel has its open flag alone and goes with the app. It is made again only when the catalogue, the app's tools or the query moved, and reads the state of its rows at every `Update`.

## The rail

`PanelRail` draws the tabs of `GetRail` at the left edge, in a child of the editor's host window, so it is no dock node and `imgui.ini` does not know it. A paged layout has none.

- **One path for a person and an agent.** A tab emits the panel's own `command`, which a menu item, a hotkey and `editor_command` emit too. A panel with no command (a document's) is pressed on the dock (`PanelDock::Press`).
- **A covered panel is not closed by its command.** The command toggles the panel, so an open panel first asks `IEditorLayoutHost::BringCoveredPanelToFront`, which answers true behind another tab and brings it forward. A new C++ panel with a `view.*` row asks too.
- **What waits for the person** is counted on the Scene Editor's tab (the nodes) and the Files panel's (the files), from `AgentChanges`, so a closed or hidden panel still says it. The number is drawn, no item: an agent reads `editor_changes`.
- **A tab's button text is the panel's label**, which the control API finds it by; the icon is drawn over it. An asset without an icon of `IconTable` gets a stand-in.

## All

`PanelAll` is the popup of the rail's last button and of `view.allPanels`: the rows of a `PanelList` of its own, in two columns of groups. A paged layout has none and the row is a toast.

- **A press on a row never closes a panel:** a closed one is opened by its command (a document's on the dock), an open one is focused by its window name, which brings it forward from behind a tab.
- **A pin** emits `view.pinPanel` / `view.unpinPanel` and keeps the popup. The Viewport and a debug panel have none.
- **A row is a `Selectable` labelled `<title>##all`** and a pin a button `##pin.<id>`, which the control API finds them by; the icon, the line and the open mark are drawn over them.
- **Escape is read by the popup:** ImGui would only leave the search field with it.

## The header of a panel

`PanelHeader` draws a button for each place (Left, Bottom, Right, Window) a panel is not at and, while it is not pinned, a pin. A catalogued panel gets them by calling `IEditorLayoutHost::DrawPanelHeader` between the `Begin` and `End` of its window, as the asset panels and the Scene Editor do.

- **Where:** at the right end of the tab bar of a docked panel that is seen, or in the title bar of a window of its own. Closing stays ImGui's own button. None in a paged layout, on a node with a hidden tab bar or on a window `PanelCatalog` does not list.
- **A press** emits the command of the place or `view.pinPanel` with the panel's id.
- **Buttons, not tab items:** the item index of the control API gets no label of an ImGui tab item, so the tab bar only keeps the room with an empty trailing item.

## Workspaces of an app

An app adds workspaces in `config/EditorWorkspaces.xml`; the engine ships none. The file is read when the editor starts and at a mode switch; there is no hot reload. The rows and buttons they get: `src/Widgets/EditorLayout/CLAUDE.md`, "Workspaces of an app".

```xml
<root><workspaces>
    <item name="Lab" chat="false" leftWidth="0.2" centerBottomHeight="0.3">
        <panels><item panel="Experiment" slot="Left"/><item panel="Console" slot="CenterBottom" front="true"/><item panel="Viewport" slot="Center"/></panels>
        <pins><item panel="Console"/></pins>
    </item>
</workspaces></root>
```

- **Shape.** `name`: a letter, then letters, digits and `_`, taken by no other workspace in any case. A panel may say `open` and `front`; the workspace `chat`, `rightWidth`, `leftWidth`, `centerBottomHeight`, `rightBottomHeight` (shares of the dock) and `<pins>`, the whole set in order. What is not said stays as the person has it.
- **Slot words.** `Left`, `Right`, `CenterBottom`, `Window`, `Center` for the Viewport. `LeftBottom`, or `Center` on another panel, is read as `CenterBottom` and `RightBottom` as `Right`, with a warning.
- **Slots:** all `Left` panels stand in the left column and all `Right` ones in the right, and one of each is open there; a press on the tab of another swaps them. The shares a workspace says are applied when it is taken; a share it does not say, and every one of an engine's workspace, stays the person's.
- **What can be placed:** a panel of `PanelCatalog`, by its id: a panel asset needs a `command`, a document's panel none. Dialog hosts, bars, an app's debug panels and chat windows are none.
- **Closing.** A panel of the app that some declared workspace names is closed by every workspace that does not name it, the engine's too; a document's panel only by the declared ones, and an engine's workspace taken after such a one opens it again, in a column only one and only where no panel stands.
- **Problems** are one log line each and the rest works: a bad name drops the workspace, a bad slot or a repeated panel drops the panel, an id that is no panel is told once the panels are there.

## The dock shell

`PanelDock` puts the model on screen; `EditorLayoutWidget` owns it. It replaces whole-layout switching: the tree is fixed and only the windows in it move.

- **The skeleton:** the right column over the whole height, split into the chats above and the panels of the right place below, then the left column, then the part under the middle only, the Viewport in the central node. It hangs under a dock space id of its own, so a tree an older build left in `imgui.ini` is never applied.
- **Built** at a preset or reset, over a tree of a run or a loaded text that is not the skeleton, and after a move of the person took a node away (ImGui drops a node whose last window leaves): then only once the move is noted and the drag is over. Never in a steady frame.
- **The split of the right column** is made again in place, mid-drag too (`SplitColumn`): when one half is left ImGui merges it into the column node, whose id is neither half's. A tree from before the split reads the same way, which a rebuild could not: it forgets the places of chats not made yet.
- **Sizes** are the person's: a share of the dock space, stored when a splitter moves it or a loaded layout brings it, so a rebuild, an empty column and a restart keep it. Of the two halves of the right column it is their ratio. Only taking a workspace of the app sets those it says.
- **Docking:** no window splits a node or lies over the Viewport or the chats (the guard is lifted while the Viewport or a chat is dragged back), and a dragged chat cannot lie over the panels under them. A catalogued panel may be docked whatever its asset's kind; one with no stored place that opens as a window takes the next step of a cascade.
- **A column no panel stands in** takes no room and no drop: a panel gets there by a preset, a loaded layout or a move by a command.
- **A command's move** (`view.movePanel*`) re-docks an open window too, and makes the skeleton anew when the window took its node away. The pins (`view.pinPanel`, `view.unpinPanel`) touch the model alone. A paged layout, an unknown id and a panel with no place (the Viewport, a debug panel, a chat) are a toast.
- **A window of its own** that a workspace or a command made (`IsPutInWindow`), with no place in ImGui or docked until now, takes a step of the cascade and the size its asset asks for, also when the panel is listed later. One that is a window by its asset places itself, unless it is still docked (a reset after a move into a column): then it is floated the same way.
- **Reset to Defaults** (`PanelDock::Reset`) is `ResetToStart`, then the workspace of the start unless that is `Scene` or `Chat`. A first start applies that workspace alone, so a panel no workspace names stays as its asset says until a reset.
- **Chats** of `EditorChatWindows` dock into the column, those made later too; one of an earlier run stays where it was left, a preset or reset takes them all back.
- **A first start** applies the configured workspace once; `Scene` and `Chat` give the start layout. It stays due until a preset, a reset or a loaded layout has set the panels: a `panels.json` written before that (a run of a paged layout) says `startDue`. One that is there and cannot be read now is no first start, since the start layout would be merged over the person's panels once it reads: the model waits and then follows what it read (`PanelShellModel::Retry`).
- **A paged layout** (Phone): nothing is noted or built and ImGui gets no file name, because the pages' windows leave their nodes and neither file may keep that tree. On the way back the desktop layout text and the Viewport's flag return and the panels take their stored flags.
- **A declared workspace's panel** that is not in the catalogue is one warning; a document's panel is no error, and `FindPlacedPanelOpen` answers for it from the model.

## The chat column

The chats are not a place of panels: no tab covers or closes them. They have the upper half of the right column, all of it while no panel stands below; hidden, they leave the column to that panel.

- **There where chats can be made or an agent's change is pending or kept** (a maker of chats lists itself in `EditorChatWindows`, the terminal's widget while it is active; `AgentChanges::HasRows`, so an agent over MCP alone is seen where no chat can be made), and the layout has room (not a paged one). Else there is no toolbar button, `view.agent` is a toast, and the empty node takes no room.
- **Hidden** (`view.agent`; stored with the places) means the chat windows are not drawn while their programs go on. A new chat shows the column: `terminal.newChat`, the widget that made the chat (`IEditorLayoutHost::ShowChatColumn`) and the `Chat` preset.
- **With no chat** their half holds the window `Agent`: the cards of what agents changed and, where there is a maker of chats, a "New chat..." button, which starts no program by itself. It is put into the column in every frame, so it needs no place of its own. A column the person hid stays hidden when a change arrives.
- **A rebuild** keeps the place of a chat that is not drawn, which ImGui holds in no node.

## Saved layouts

A named layout is ImGui's text followed by a section ImGui skips, which holds what `panels.json` holds and the tabs in front (`AppendLayoutState`).

- **Loading** moves the windows and takes that state; a panel it does not mention keeps its own. A tab in front is put there a frame after its window appears, which takes the tab itself.
- **A layout without the section** is from before the tabs, and `EditorLayoutWidget` refuses it with one toast: its windows would land in a tree that does not mean what they were saved in.
- **The old workspaces.** A folder with `workspaces.json` and no `panels.json` is told once that the arrangement was not carried over; `panels.json` is written and the old file is left.
