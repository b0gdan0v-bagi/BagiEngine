# Feedback

What the editor says back to its user. Editor only (`.claude/rules/widgets-module.md`).

| File | What |
|------|------|
| `ToastEvents.h` | `ToastLevel` and `EditorToastEvent{level, text}`, with which any editor code asks for a toast |
| `ToastList.{h,cpp}` | the toasts that live now: bounded, merged, ageing, fading; no ImGui |
| `ToastFeed.{h,cpp}` | what fills the list from events and the control journal; no ImGui |
| `ToastOverlay.{h,cpp}` | the toasts on screen; ImGui |
| `EditorProgress.{h,cpp}` | `EditorProgressRegistry`: the sources of the status bar's progress strip; no ImGui |
| `AgentChanges.{h,cpp}` | the cards of what agents changed and the person has not decided on, with Keep and Revert; no ImGui |
| `AgentChangesView.{h,cpp}` | those cards on screen; ImGui |
| `AgentChangesControl.{h,cpp}` | `editor_changes` and `editor_change_settle`, the same list for a control client (`.claude/rules/control-editor-api.md`) |
| `ProjectHistorySession.{h,cpp}` | when the open project's restore points are made, and the restore under the running editor; no ImGui |
| `ProjectRestoreFollow.{h,cpp}` | what takes the restored files into the running editor; no ImGui |
| `ProjectHistoryControl.{h,cpp}` | `project_history` and `project_restore` (`.claude/rules/control-editor-api.md`) |
| `ActivityPanelModel.{h,cpp}` | the model of the Activity panel (`config/panels/ActivityPanel.xml`): the control journal as rows; no ImGui |
| `UIMotion.{h,cpp}` | what moves by the frame's time: `Fade`, `HoverBlendTable`, the durations; no ImGui |
| `TouchHighlights.{h,cpp}` | the flashes and the "who changed it" marks of what control API clients touched; no ImGui |
| `TouchFlashDraw.{h,cpp}` | the fill of a flash over an item or a rect, the "changed: <client>" line and the edge bar of a row; ImGui |
| `ControlClientLabel.{h,cpp}` | what the editor calls a control client, one rule for the Activity panel and the marks; no ImGui |

## Toasts

- **Sources.** `EditorToastEvent`; `ConfigChangedEvent` with the cause saved (every `SaveConfig`, whoever calls it), reloaded or added (`Config/CLAUDE.md`, "Hot reload and `ConfigChangedEvent`"); `ConfigReloadFailedEvent`; the connects and disconnects of the control journal (`.claude/rules/control-activity.md`). An edit in place (`NotifyConfigChanged`) says nothing: panels send it while the user types.
- **A failed save is the caller's to tell**: the manager sends no event for it. The scene's save and a config's emit an error toast themselves.
- The journal is read by `ToastFeed::Update` from the first entry it has not seen, and only when its version moved. What it held before `Connect` is old news, so a switch of the run mode repeats nothing. A local client has no connect entry, hence no toast. The connect toast never names the client: the connect is told before the client's `client_hello`, so the name shows in the Activity rows and the marks.
- **A repeat is one toast** with a counter: same level and text. It moves to the newest place, so a busy source cannot push itself out, and its life starts again without a second fade-in.
- A feed with nothing new, and a list whose texts it has held before, allocate nothing; a new toast may.

## On screen

- `EditorLayoutWidget` owns the overlay and draws it after its host window, so there is no widget line to add to a `WidgetsConfig.xml`. Without that widget no toast is shown.
- One window above the status bar, begun only while a toast lives: no input, no focus, no docking, nothing in `imgui.ini`. It is moved to the front of the display order every frame, so a floating window cannot cover it.
- A card is **one line**: the first of its text, drawn unformatted (it may hold client text) and cut with an ellipsis.
- The toasts age by `io.DeltaTime`, so on the manual clock only a `step` moves them.
- Tests: `ToastListTest` (the list and the feed), `ToastOverlayTest` (a context with no backend). The look is not covered.

## Progress strip

- An owner of an operation that spans frames registers a source and keeps the handle; the source ends with it. `StatusBar` asks every source once per frame and shows the first operation, in the order of registration, with "+N" for the others.
- **A source tells the truth while its panel is closed**, where the model's `Update` does not run: it takes the end of its operation itself. The export's polls its process there, which is also what lets a cancelled script be killed.
- Sources: `ExportPanelModel` (no fraction: the build's output has no reliable total) and `ArtGenPanelModel` (a setup action, else a run; nothing while no service is connected). Their tests are with the models' own.
- A load that blocks inside one frame has no source, since nothing can be drawn meanwhile; an asynchronous one registers its own.

## Activity panel

- "Who did what": the control journal (`.claude/rules/control-activity.md`) newest first, hidden until `view.activity`. `activity.clear` empties the journal itself, so every reader of it loses the old entries.
- A row whose call touched a node has a button (`activity.selectNode`, the node's runtime id as its argument) that selects and reveals the node in the Scene Editor (`JumpToSceneNode`, `src/Widgets/EditorLayout/SceneNodeJump.h`, shared with the search and the cards of agent changes). It shows the first node of the call; a node that is gone, or of a scene that is no longer active, is a warning toast.
- A client is shown by the name it has **now** (also in rows older than its `client_hello`), an unnamed one as `client N`, a call with no client as `engine`. Names and params are client text: the table draws them unformatted.
- An app with its own `config/WidgetsConfig.xml` adds the `AssetPanelWidget` line of `ActivityPanel`, or has no panel behind the menu item.
- Tests: `ActivityPanelModelTest`, `ActivityAssetTest` (over a service of its own, `ActivityTestModel.h`).

## Touched nodes

- `TouchHighlights` (a `Singleton`, so a panel needs no widget line) reads the touch record (`.claude/rules/control-activity.md`). `EditorLayoutWidget` connects it, advances it by `io.DeltaTime` before the panels are drawn and resets it when it dies, so without that widget nothing flashes or is marked. What the record held at the connect is old news.
- A **flash** belongs to a report and fades; a **mark** (the client who touched a field) belongs to the field and stays until it is dismissed or newer marks push it out; Activity's Clear keeps it. A report that names no field (`ui_click`) flashes and marks nothing. Calls of the Console and of a replay count like any client's.
- **Teal, and on the right.** All of it is drawn in the palette's `agent`; a marked hierarchy row (any field of the node) and a marked field of the generic inspector also have a bar at the panel's right edge. The person's selection is violet with a bar at the left (`DrawRowMark`: hierarchy rows, the first column of a panel asset's table), so the two differ without colour.
- Shown on the hierarchy row of the node, only when the row is shown (nothing is opened or scrolled), and as an outline in the viewport, in both input modes, for a node with a rect or a canvas. The viewport walks the tree only while a flash lives or a change of a node is pending.
- **Inspector.** The header of a flashing component flashes, also while collapsed. `RenderComponentInspector` takes a `ComponentTouches`: the generic inspector marks the **top-level** field (`color.r` marks `color`), with its flash over it and the line under it; a custom inspector draws a line per mark at its top, with the field's name. A component is matched by its type name and, for a type a node holds several of, by its `index` among them (`ControlTouch`), so each script has its own marks; an index is a place, so the inspector's Remove and Move drop the marks of the type, while after such a change by a client or an undo a mark stays at the place. The App panel's use of the visitor passes nothing and stays unmarked.
- **A mark goes with the user's edit** of the field: in the inspector (a custom one cannot say which field, so any edit drops the component's marks), an element's rect for a canvas's `elements`, and a committed gizmo drag for the transform fields it moved. Other panels that write a component (the Generate panel's accept) leave the mark.
- **A pending change outlasts the flash** ("Agent changes"): while it waits, the hierarchy row has the bar, the viewport outlines the node, the inspector draws what the field held in place of the "changed:" line, and a file's inspector lists its pending fields. The person's own edit of such a field drops the touch mark and not this line: the list is the history, so the line goes with Keep, Revert or an undo. Where several cards wrote one field, it says what stood before the oldest.
- Tests: `TouchHighlightsTest`, `InspectorMarksTest`; the header's flash and the look are not covered.

## Agent changes

`AgentChanges` answers "what did an agent change that I have not decided on" from the applied steps of the scene history (`BECore/Edit/CLAUDE.md`) and of the documents a client wrote (`ContentDocuments::GetClientDocuments`), so before and after cannot disagree with an undo, and nothing is stored beside the histories: whatever drops the steps (a closed document too) drops the cards, the content staying as it is.

- **A card** is a run of consecutive applied, not kept steps of one agent (`IsAgentAuthor`) in one history. Its id is made of the serials of its ends, so `Keep` and `Revert` act only on a card that is still as it was read.
- **A value is read, not filed:** a field of the scene is stored in its file form, and a row holds it as one line a person reads.
- **Rows** are what the run changed in the end: a field written back is no row, nor is what came and went inside the run, also below a removed node. A component is followed through the places the run's own additions, removals and moves give it. An element of a list is named by its place alone, so after one came or went a write below that list is a new row. A card of steps that left nothing is not listed. `CollapseAgentChanges` shortens a long card to lines.
- **A document's rows** come from what `doc_set` and the other writes named (`DocumentWrite` on the step): one value has its before and after, a put or a list edit its address alone. A scene's `doc_*` writes are steps of the scene history and are in its cards.
- **A file made, rewritten or deleted** (`ControlFileChange::PastUndo`) is a row of `GetFiles` that can only be kept: no history holds it.
- **Revert** moves the history below the card, so only the top one can be taken back; `block` says why not, as a sentence to show before the press. **Keep** marks the steps kept, which neither a card below nor a chat's Revert passes. Both dismiss the marks of the card's fields ("Touched nodes"). **Keep all** (`KeepAll`) does it for every card and file row at once: keeping cannot lose content, so there is no Revert of all, which would have to skip the blocked cards.
- **Deciding settles the file.** With the last card of a file its touch is settled (`ControlFileTouches::Settle`), for the scene the file it is saved into, so the Files panel's section and the rail's count let it go until a client touches it again. Not after a decision in a Play, whose earlier cards are set aside. A save asks for no decision of its own: a touch that only saves made (`savedOnly`) is settled by the next reading unless a card of its file waits, again not in a Play.
- **Keep without asking** (`EditorPreferences::keepAgentChanges`, read through `AgentChangeSources::autoKeep`) is the person's consent: `PanelAccess` refuses it to an agent. `Update` then keeps what appears and settles every agent's touch, also of a file no card names, and holds copies in a list of its own, since a kept step is in no card. It waits while an edit group is open or a Play runs. A kept card goes from the list when its history drops the step, the whole list with `ClearKept` or a restart.
- **In a Play** the scene history holds the steps of the Play alone, which its Stop throws away: they are listed with no Revert, and the cards of before come back at Stop.
- Files an agent wrote with its own tools are in no history and in no row, which a card says.
- **On screen** `AgentChangesView` draws the cards in each chat window and, with no chat, in the column's own window (`EditorLayout/PanelShell/CLAUDE.md`, "The chat column"). What is pressed is carried out after the last card, because `Keep` and `Revert` invalidate what `GetGroups()` returned. A file row's path is cut in the middle (`ShortenPathMiddle`) so that the name and the author stay in sight; the tooltip has it whole. A line shows a file through `AssetRevealRequestEvent`, which opens a closed Files panel.
- `EditorLayoutWidget` connects the list, updates it before the panels are drawn and resets it when it dies, as `TouchHighlights`.
- `Update` reads the cards only when a history, the active scene, an open group, a remote program, a trial or the file record moved, and reads no content file: it takes `PeekSteps`, so a change of a document's file on disk shows at the next operation on it, which drops the steps.

## Project history

The points themselves are `ProjectHistory` (`BECore/FileSystem/CLAUDE.md`, "Project folder"). `ProjectHistorySession` is the one that makes them in the editor, so the control methods and a panel restore by the same rules.

- **It is on for an open project folder with no content overlay.** An app with sources has git; an overlay takes the writes past the folder. `GetOffReason()` is what a client or a panel says.
- **A point is made** at the editor's open, around every run of an acting call of a client (`ControlService::SetActingCallWatch`: before it, what changed meanwhile, with no author; after it, with the client and the method) and after a person's save (a write of the project that no acting call made: the session watches `FileSystem::GetProjectWriteCount()`), at the next `Update` so that all files of a save are one point, and before a call writes over a file that must have a way back (`KeepNow`) or the person deletes or renames one in Files (`KeepFile`). Never per frame: each is a scan of the project.
- **A capture that fails, or leaves entries out, is told** as one line (`GetCaptureProblem()`): a warning toast when the trouble starts, the Project files tab and `project_history` (`problem`, `leftOut`) while it lasts. Every point of the session, a restore's too, is made through the one place that sets it.
- **An author is only of what the call's own code wrote.** What changes while a deferred or parked call waits, a write its effect makes a frame later included, has no author: a wrong "the person's" costs a question, a wrong "the agent's" the file.
- **A restore is refused** while something would write the undone state back or cannot take it in: a Play, an attached program, an open edit group, any unsaved document. Content newer than the editor reads, and a scene file that gives no scene, is undone again; older content is migrated, as at the open of a project.
- **What follows a restore** (`TakeInRestoredFiles`) does not wait for a file watch, which may be off: assets (`ReloadAsset` of `AssetBrowser/AssetReload.h`, the one way the editor takes in a rewritten asset), configs, the services that hold a copy of one, scripts (`script_reload`) and, when `SceneConfig` or a node file changed, the whole scene list anew with the scene history emptied. Something that holds a copy of a project file and hears no `ConfigChangedEvent` gets a line there.
- Tests: `ProjectHistoryControlTest`.

The History panel's Project files tab (`HistoryPanelModel`) reads the points again only when `Revision()` moves. It asks `FindRestoreBlock()` on every frame, which allocates nothing and so leaves out unsaved documents other than the scene: those show in the restore question, from `FindRestoreRefusal()`.

## Motion

- Besides the flashes above, three things move: a docked or floating asset panel fades in and out (`src/Widgets/PanelAssets/CLAUDE.md`), the list of the editor's search fades in, and the hover colour of a button blends (`IconButton`, `IconTextButton` and the asset panels' buttons, all through `BlendedButton` of `EditorLayout/EditorControls.h`). A new button of a panel goes through one of them.
- A disabled button and a filled one (`ScopedHoverSnap`: a `fill`, a toggle that is on) keep ImGui's colours, which change at once.
- The blend follows the hover one frame late, and an item that is not drawn for a frame starts from rest.
- Time is `io.DeltaTime`: on the manual clock only a `step` moves them, so a closed panel's window stays drawn and a hovered button unlit until the clock goes on.
- Nothing at rest is animated or allocates. Tests: `UIMotionTest`; the fill's colours, `PanelInterpreterTest`.

