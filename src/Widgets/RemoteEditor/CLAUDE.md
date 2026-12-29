# Remote editor: the scene of another process

Editor code (`BE_WITH_EDITOR`) for editing an app the editor reaches over the control API. All but `RemoteSceneView` and `RemoteViewportView` is data and logic with no ImGui. The data classes know no transport: results of control methods go in as text, property visits and writes come out. Everything read is a peer's: a wrong shape is left out, every recursion is bounded, and nothing is interned (the editor's pool never frees).

| File | Holds |
|------|-------|
| `RemoteSchema` | `schema`: types by name with their parent chain, fields, attributes and value types; factories |
| `RemoteTree` | `scene_tree`: nodes under their parents (the answer is flat; a parent is found by the path) |
| `RemoteComponent` | one `scene_get` answer with all fields; `Walk` visits it |
| `RemoteFieldWalker` | the visit itself |
| `RemotePendingWrites` | edits not yet seen in read data |
| `RemoteSession` | the link: connects, keeps the data above current, sends the writes |
| `RemotePicture` | the last `screenshot` frame as RGBA ("The picture") |
| `RemoteCallError` | why the program did not give what was asked, each of the peer's texts cut to one short line so that it pushes nothing out of a panel |
| `RemoteSessionRegistry` | how a panel finds the editor's one session |
| `RemoteSessionWidget` | owns that session ("The widget and the panel") |
| `RemoteLinkStatus` | the state of the link in a sentence |
| `RemoteSceneView` | the Scene Editor's content in remote mode ("The Scene Editor") |
| `RemoteViewportView` | the Viewport's content in remote mode ("The Viewport") |
| `RemoteSaveLine` | what became of the last save in a sentence |
| `AttachPanelModel` | the Attach panel (`config/panels/AttachPanel.xml`) |
| `RemoteHierarchySource` | the session's tree and selection as the hierarchy panel reads them: read-only, rows named to ImGui by path (`.claude/rules/widgets-module.md`, "Scene Editor Conventions") |

`Load` of the three data classes rebuilds only for another text, so polling an unchanged scene costs a compare; a rebuild invalidates every pointer into the object. A walk allocates nothing in a steady state.

## The walk

The aim is that the local inspector's visitor (`ImGuiPropertyVisitor`) draws a remote component as it draws a local one, so the walker mirrors `PropVisit` call for call (`Reflection/PropertyVisitorDispatch.h`): a change of the dispatch, of a `VisitProperties` or of a wire shape (`Reflection/CLAUDE.md`, "JSON shapes of the reflection pair") is a change here.

The schema cannot say two things, and the walker holds them itself: an `opaque` object of numbers is a colour or a math type, told by its member names; a field whose local visit is a stub (`UICanvasComponent.variants`) is passed over by name. A new such type or stub needs its entry.

Read-only or absent remotely, because a write cannot do it (`scene_set` writes one leaf):

- a list or a map allows no add or remove;
- the presence of an `Optional` and the alternative of a `Variant`;
- `value`, `any`, unknown kinds and any other `opaque` value: a read-only text.

No edit is taken below a `readonly` or `hidden` field.

## Pending writes

An edit overrides the received value until a read **sent after** the write was answered arrives: a read sent earlier may still carry the old value. The caller numbers its requests in the order sent, and releases by component (`scene_get`) or for the layers (`scene_tree`). Only the selected node's components are read, so a change of selection drops the accepted field writes.

One unsent write per target, a newer value replacing it, and at most one in flight. A text is held until the caller says no item is active: the visitor reports every keystroke, and a half typed name would be refused (`interning`: a name field of the app takes only a text it already knows). A refusal drops that write's override and is kept for the panel until the next edit.

## The session

`RemoteSession` is polled once a frame on the main thread (`Poll(now)`) over an `IRoomTransport` of its factory. The default, `MakeRemoteTransport`, is the desktop socket with room for the longest answer a control server sends, and null where there are no sockets (the web build too), which `Attach` reports.

| State | Meaning |
|-------|---------|
| `Detached` | no link. Every other state is remote mode |
| `Connecting` | the first connection of an `Attach` is being made or read |
| `Attached` | this connection has read the schema and the tree. The only state that sends writes and reads components: every other one is read-only |
| `Lost` | the link ended. What was read stays; the state lasts through the retries, until a new connection has read the schema and the tree |

- **Polling.** On open `status`, `schema` and `scene_tree`; then the tree again, and the selected node's components as one `batch` of `scene_get` with `continueOnError`, each on its interval (`RemoteSessionTiming`). At most one request of each kind is unanswered. Answers are matched by id; pushes and unreadable messages are dropped. `no_scene` is an empty tree.
- **Selection** is a node path, kept while the tree lists it. An answer about an earlier selection is dropped.
- **Writes** go out in the order of `GetWrites()`, one unanswered per target. A new connection drops what is pending: it was edited for what answered before. Edits never sent are then said by `RemoteLinkStatus` until the next edit; one sent and not answered counts as accepted, since the program may hold it.
- **A loss** is retried with a doubling wait, which starts over once attached. An outage is one Info line of the session's and no warning (QA reads warnings as findings); the transport adds an Info line per connection that ends. A peer that answers `unknown_method` to what the session reads with is `Lost` and not retried; to a write it is a refusal like any other.
- **Stalled** (`IsStalled`) is not a loss: requests wait and nothing is answered, as with a hidden browser tab or another client's deferred call holding the program's queue.
- A poll with nothing due, or with answers that repeat the last ones, allocates nothing in the session (the desktop transport allocates per message).

Tests drive it over `tests/BECore/FakeControlEndpoint.h`: the real methods over a scene (`screenshot` alone is a stand-in), behind a transport in memory that answers on `Serve()`.

## Pick and save

- `RequestPick` takes a point of the picture and asks `scene_pick`; the hit becomes the selection and `TakeReveal` hands it to the view once. A choice made by `Select` or `ClearSelection` after the pick wins over its answer; a tree that drops the selected node does not.
- A hit may be a node newer than the tree: the tree is read at once, and the first read sent after the answer selects it or gives it up.
- A refusal (`not_screen_view`: the program runs its editor) is `GetPickError` until a pick works.
- `RequestSave` sends `scene_save` only when no write is unsent (a held text too) or unanswered, so the file holds what was edited before it. A link that ends first leaves `Unconfirmed` and nothing is resent: the program may have written, and a later resend could write over another client's changes.
- `HasUnsavedWrites` counts this session's accepted writes against what a save that worked held; the program has no dirty flag to ask. It lasts over a reconnect, and `Detach` forgets it.

## The picture

Whoever shows the program's screen calls `RequestPicture` in each frame it does, so a hidden panel costs the program nothing: a poll sends `screenshot` only while `Attached`, when asked since the poll before, with one unanswered and the next one `kPictureInterval` after the answer.

- The longer side asked for stops at `kMaxRemotePictureSide`: the frame is decoded on the main thread.
- `RemotePicture` decodes only a `png_base64` that differs from the one of the frame; its revision is the key of a texture.
- The frame stays through `Lost` and a reconnect; `Detach` and a new `Attach` drop it.
- A refusal (`capture_failed`: a renderer that cannot read its output back) is the picture's error, retried after `kPictureRetry`; `unknown_method` is not asked again on that connection. Neither ends the session.
- On a program with the manual clock each `screenshot` runs a frame of zero seconds, so a watched app draws while nobody steps it; its state does not move.

## The widget and the panel

`RemoteSessionWidget` is listed in `config/WidgetsConfig.xml` right after `ImGuiWidget`: it polls the session with the steady clock (not the engine's, which a manual clock holds) before the panels read it. The session lasts as long as the widget, so a switch to Play mode detaches. `--attach=<address>` attaches at the start of the program only, not again at a switch back; a refused address is a logged error and the editor starts detached.

A panel asks `RemoteSessionRegistry` for the session in each call and keeps no pointer. `AttachPanelModel` only starts and ends the link and words its state; with no widget in the list it says so. The panel is `view.attach` (App menu, "Attach to a Running App..."), its buttons `remote.attach` and `remote.detach`. A browser editor offers none of them (`EditorLayout/CLAUDE.md`, "The editor in a browser").

## The Scene Editor

What remote mode does to the local editor: `.claude/rules/widgets-module.md`, "Scene Editor Conventions". `RemoteSceneView` draws what the local widget draws, from the session: the toolbar bar, a line on the link (a warning when lost or stalled, with the reason), the hierarchy, the inspector bar and the component list over `ImGuiPropertyVisitor`.

- Only a node's layer and its component fields take an edit, and only while `Attached`: the whole view is disabled otherwise, over what was read. A name would intern client text into the program's pool, and no method changes the structure.
- Typed texts are released once a frame while no ImGui item is active, also while the window is closed.
- The bars ask `ISceneEditorHost`, which answers from `Inspect`: the name is the tree's (never interned), the layer the pending one while there is one, and the last refusal is shown at the top of the inspector.
- A component header comes from the tree and its fields from the last read, matched by type and namesake, since the tree may be the newer of the two.
- Save (the toolbar's button and `scene.save`) is `RequestSave`, offered while `Attached` with an edit on its way or accepted and not saved, so a save right after an edit is not lost. A `RemoteSaveLine` under the link's line says where the program wrote, that a page's memory is lost on reload, or warns; the sentence of a save that worked is also an Info line of the log. The editor writes nothing, and `editor_state` still reports only its local documents.
- A node picked in the Viewport is taken from the session also while the window is closed, which it opens; the next draw of the hierarchy opens the rows above it and scrolls to it once, and clears a filter that hides it.

Tests: `RemoteSceneEditorTest` runs the widget and its shipped bars over the fake endpoint, beside a local scene that must not change.

## The Viewport

`ViewportWidget` hands its window to `RemoteViewportView`: the frame as large as fits with its aspect kept, greyed while the link is not `Attached`, over it a line for each of the link's trouble, the picture's error and the pick's refusal; before the first frame an empty state with the link's sentence. The picture is asked for only while the window is drawn, with the longer side of the room it has in framebuffer pixels. A left press on the frame is `RequestPick` with the point as fractions of the frame; a bar takes none, and nothing is forwarded to an app.

The view owns the texture, one per revision of the picture, and waits for the GPU before it lets one go (a new frame, the end of remote mode, the widget's death).

Tests: `RemoteViewportTest`.

## Trying it by hand

An app with its control API and an editor attached to it, two processes of any build with the editor:

```bash
build/macos-debug/bin/BagiStress --control --backend=sdl-gpu --stress-scene=ui --stress-count=6 &
build/macos-debug/bin/BagiStress --editor --attach=ws://127.0.0.1:8765
```

- **The picture needs a renderer that can read its output back:** a window of either desktop backend, `--headless` (no window to watch) or a browser page. A Vulkan window whose surface does not allow the copy answers `capture_failed`, so there is nothing to click; the editor itself shows the picture on either backend.
- **A click selects** in a program in the Play run mode only. A `web-editor` page and a desktop editor answer `not_screen_view`.

An app in a browser (a `web-debug` page), with the bridge between them (`.claude/rules/control-web-link.md`):

```bash
cmake --build --preset macos-debug --target BagiDemoCook      # the page has no shader tools: a desktop build cooks them
cmake --preset web-debug -DENGINE_WEB_SHADER_DIR=build/macos-debug/cooked/BagiDemo && cmake --build --preset web-debug --target BagiDemo
python3 tools/web/package.py build/web-debug/bin build/web-control-dist/demo --app BagiDemo
python3 tools/control/bagi_bridge.py &          # prints the query of the page
python3 tools/web/serve.py --root build/web-control-dist/demo --host 127.0.0.1 &
# open http://localhost:8080/?<the query>, then:
build/macos-debug/bin/BagiDemo --editor --attach=ws://127.0.0.1:8765
```

ctest `BagiStressAttachSmoke` (`tools/control/tests/attach_smoke.py`, registered only in a build with the editor) runs the desktop pair headless: a click on the picture, a layer step and Save in the editor's UI reach the app, whose content overlay gets the file, and a quit of the app leaves the editor read-only. By hand, `--app-exe tools/web/web_app.py` with `BAGI_WEB_DIST` runs it against a page.
