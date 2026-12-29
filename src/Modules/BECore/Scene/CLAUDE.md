# Scene Module Guidelines

## Overview

Scene graph: `SceneManager` → `Scene` → `SceneNode` → `IComponent`, reflected and loaded from `config/SceneConfig.xml`:

`<SceneManager><scenes><scene type="Scene" name><nodes><node name layer><components><component type/></components><children/></node></nodes></scene></scenes></SceneManager>`

`type` is the component class name, its attributes the fields without the underscore.

- `SceneManager` is the only writer of `Scene::IsActive()`; its first scene is active after `Initialize()`.
- **`SceneNode::IsGenerated()`** (never in a file): a node made at run time. Save and `DuplicateNode` skip it with its subtree, since its maker makes it again.
- Code reaches a node's box, size and pivot through `NodeBox.h`.

## Node files

- **Reference:** `<node ref="nodes/MahjongHud"/>` where a node stands: a path relative to the `config` mount point, without `config/` and `.xml`.
- **Node file:** its document element is one inline-style `<node>`, not a reference; its `<children>` may hold references (nesting, cycles and limits: `Overrides/CLAUDE.md`, "Nesting"). The file's node replaces the reference in place, so the order of references is the scene, draw and input order.
- **Overrides of an instance** ride on the reference (`Overrides/CLAUDE.md`); a migration that rewrites components treats those too.
- **Where the file is found:** the layers of `config` from the top; the first with `<ref>.xml` or `<ref>.bin` wins whatever the extension, and both in one layer drop the reference with an error (`Config/CLAUDE.md`, "Binary configs").
- **Errors never stop an app:** a bad reference, override or node file is one `LOG_ERROR`; the app loads without it, a save keeps it.
- **Limits** of size and depth, what they cut and which saves are then refused: `Config/CLAUDE.md`, "Content file limits".
- **The expansion is done on a copy:** `ConfigManager`'s cached document keeps its references (`LoadSceneDocument`).
- A node file made from a live node: `NodeFileEdit/CLAUDE.md`.
- A large world loaded and dropped in pieces of node files around a focus: `Streaming/CLAUDE.md`.

## Saving

`SaveSceneToConfig` (the editor's Save and `scene_save`).

- **A save does not write over somebody else's change.** A scene keeps the `<scene>` it was loaded from or last saved as (`Scene::GetSourceElement()`; none, so no check, for one made in code, new or cooked). The save is refused when `ConfigManager::CheckSave` refuses the file or that element differs, after a reload too; a change of another scene is kept. `SceneSaveMode::Overwrite` is the deliberate way past. A reload of one scene takes the new element only when the kept object holds all of its fields.
- **A save edits the file's `<scene>`** only where it differs from the live scene: order, spelling, explicit defaults and comments stay (one directly above a node goes with the node). New elements take the normal form, and so does the whole element, with a warning, when the edited one would not load as the live scene. A list of factory objects, a canvas's `elements` too, is edited element by element even when one was added or removed.
- **An instance is saved as `<node ref>`** wherever it stands, with the overrides that differ (patches where they can say it, else whole fields). It is written inline with one warning (data kept, link not) when no override can state the difference (a type, an own field, the order of components or children), its file cannot be used, or there is no loader. An authored node under a generated parent is not written and is noted; the editor's Save also toasts the count (`CountAuthoredNodesLeftOut`).
- **While the scenes are edited** a save leaves out what only a draw wrote (`Edit/CLAUDE.md`, "What a draw writes"); a changed node file counts once its instances took it in ("A changed node file" there).
- **Only what differs from the defaults is written** in the normal form (`name` excepted), and never a field the component does not save (`IComponent::IsFieldSaved`). A node's own fields come from the virtual `SceneNode::Serialize`, so a new reflected field needs no writer change. A canvas leaves defaults out inside its elements and their components too (`IComponent::DropNestedDefaults`).

## The scene list

- **`SceneConfig.xml` is the list** of a C++ app and of a data app alike; `project.xml` has `startScene` and no scenes. A C++ app loads a new scene at its next start, and code that switches by a name constant must learn the name.

## Node file documents

`NodeFileDocument` is a node file edited as data for the `doc_*` methods (`.claude/rules/control-document-api.md`), over `XmlFileDocument`; the two headers hold the methods. Nested instances are expanded for a request and kept as `<node ref>` when saved. A save patches the file as "Saving" does; a change on disk of it or of a file it nests is read, the unsaved fields moved onto it (an unsaved removal or move is not, and an edit that may belong to a sibling is added beside it), and it reaches edited scenes (`Edit/CLAUDE.md`, "A changed node file").

## Layout import

`scene_import_layout` (`SceneControlImport.h`, the writes in `SceneLayoutApply.h`) turns a layout `.glb` (`Model/CLAUDE.md`, "Layouts") into authored nodes with model, camera and light components below one layout root, as one history step; an import of the same file again matches by name and removes nothing. The method's rules: `.claude/rules/control-scene-api.md`.

## Component lifecycle

1. Deserialization creates the component and calls `Initialize()` (the reflection hook: runs even when there is no node yet).
2. `Scene::Initialize()` sets the node and calls `OnAttached()`, as `AddComponent` does at runtime. A child made or inserted there is wired once, and adding or removing children there skips none of the others.
3. Do node-dependent setup (subscriptions, lookups, sibling components) in `OnAttached()`. It runs for the components of **every** scene, so subscribe with `SubscribeInScene` ("Gotchas").

**Detached** (before step 2, after removal or replacement, once the node died): `TryGetNode()` / `TryGetScene()` are null and `SubscribeInScene` joins no update list. What can run then asks the `Try` pair. A node `RemoveChild()` took out still names its scene: do not outlive it.

**Leaving** the live tree (removal, replacement, a removed subtree, scene death; not a move) calls `OnDetached()` while node and scene still answer. Nothing calls it outside that tree. While a subtree is told, the scene refuses `InsertNode`, `InstantiateNode`, `CopyNode`, `DuplicateNode` and `MoveNode` with a `LOG_ERROR`: a `stop` that asks a component for new nodes gets none.

**Deferred removal** (`Scene::RemoveNodeLater`): for code that cannot know what walks the tree or a list above it (a script). The subtree is marked (`IsPendingRemoval()`) and hidden at once, and leaves in `Scene::Update()` at its start and after each pass, so a body removed in a fixed step is gone before the simulation; a nested `Update()` removes nothing. Until then its components still run unless they ask the mark. A scene that is not updated (paused, inactive) keeps them.

**Run state:** what a component holds outside reflected fields is in a state dump only through `SaveRunState()` / `ReadRunState()` / `StartRunState()` / `ApplyRunState()` (`Dump/CLAUDE.md`, "Run state").

**Per-scene state** of a module outside `BECore` is a `SceneSystem` (`Scene::GetOrMakeSystem<T>()`), which outlives the `OnDetached()` calls of a dying scene. One with `BE_CLASS` that answers `GetScriptObject()` with itself is open to scripts, its reflected fields and `BE_FUNCTION` methods (`self:sceneSystem`). `ReportProblems()` (`ComponentProblems.h`) tells `content_validate` what is wrong with a component, in node files too, where nothing is attached; a bounded number goes through its `Require...()`, which refuse infinity.

**Sleeping** (`enabled="false"`, the saved, hidden field). At run time `SetEnabled()` writes it, also for `scene_set`, and calls `OnEnabledChanged()` on a change; a load calls no hook.
- Off: the update lists, `SubscribeInScene` handlers, the draw pass (`OnDraw()`, quad, sprite, clip), mouse input. Read at each call: no list is rebuilt.
- On: `Initialize()`, `OnAttached()`, `OnPropertyWritten()`, plain `Subscribe` handlers (one that cares asks `IsEnabled()`), calls of code.
- `TransformComponent` and `RectComponent` have `CanBeDisabled()` false: others read their fields.

## Draw order

`Scene::Draw()` runs the 3D (`Spatial/CLAUDE.md`), then `SceneDrawSystem` over the scene's `SceneDrawList`, rebuilt only when stale. It draws the quad and the sprite from their fields, any other component through `IComponent::OnDraw()`.

- A quad of `shape` `Ellipse` is geometry (`SceneEllipseMesh`) built through `GetWorld2D()`, so every transform takes one path; culling and picking still take the box.
- A quad or sprite whose box cannot reach the render output is culled; `OnDraw()` is never culled.
- A lower layer is drawn first (negative = background). On one layer: scene order, parent before children, later siblings on top. A child does not inherit its parent's layer.
- **Draw groups** (`SortingGroupComponent`): the subtree is one block at the node's own layer and scene order. In it: the node, then those below by layer (a negative one is a shadow pass under its layer 0), `SetDrawKey()` of the group's child they hang from, scene order. Groups nest.
- **Run-time node state**, never saved or copied: `SetDrawKey()` and `SetVisible(false)`: the subtree is not drawn, takes no pointer input and is not picked; it keeps its ranks and still updates. The editor flag `Hidden` draws the same way, and so does a streamed piece that is not whole, apart from the flag (`IsDrawn()`).
- **Override `OnDraw()`, never subscribe to draw.** Only the active scene draws. `OnDraw()` only reads state and issues renderer calls: it must not add or remove nodes or components, call `SetLayer()`, `SetDrawKey()` or `SetVisible()`, or change the editor flags: the list holds raw pointers and is stale after such a change (Debug asserts).
- **A node's layer changes only through `SceneNode::SetLayer()`**: a write to the reflected `_layer` shows only after a rebuild that nothing triggers.
- The input order of 2D targets comes from this order (`GetInputOrder()`, `Input/CLAUDE.md`), and only a node that drew takes input.

**Rotation and flip** (`.claude/rules/rendering-module.md`): turn and scale are about the pivot of the box, **normalized in the box**. Hit shapes follow it (`Input/CLAUDE.md`); text, particle areas, `World` canvases and clips take the upright rect: scaled, not turned.

## Transform hierarchy

A `TransformComponent` holds a position, a rotation (`Quat`) and a scale against the nearest ancestor node that has one. In a file position and scale are flat attributes, the rotation is the child `<rotation x y z w/>`. Accessors are local; scene values: `NodeBox.h`, `GetWorldPlacement()`. Origin, pivot, caching and invalidation: `TransformComponent.h`; a write of the fields by reflection needs `OnPropertyWritten()`.

- **Far from zero** a scene can move its origin (`Origin/CLAUDE.md`).
- **Seen in 2D** as the XY projection of the world matrix: an upright rect, a turn and mirror flags. An uneven scale above a turn shears, which only `GetWorld2D()` says. A scale of zero leaves no area: quad, sprite, text and node shapes show and hit nothing.

## Object model

The components are the truth: reflection, the XML and the inspector build on `SceneNode` + `IComponent`. A node keeps one component of a class, but any number of a class whose `IComponent::AllowsSeveral()` is true (`ScriptComponent`); ask that, never the name. Each subsystem keeps a dense list derived from them and rebuilt only when its key moved (`SceneUpdateList`, `SceneDrawList`, the particle pools).

It is **not** a pure ECS: most fields have no setter hooks, so a stored copy would be refreshed every frame. A write by name (`scene_set`/`doc_set`, list edit, undo) calls `IComponent::OnPropertyWritten(field)`; the inspector's generic editor calls it, with no name, only where `WantsInspectorWrites()` is true.

Nodes and the pooled component types are made and freed on the main thread only: their pools are single-thread (`Memory/CLAUDE.md`, "Pools").

## Object references

A field that names another object is a reference of `Reflection/ObjectRef.h`: a text, never a pointer. `Get(from)` looks the target up at every call (`from` is the node of the component that holds it), so a removed, restored or duplicated node needs no fix-up, and the answer is null when there is none.

- **Ids** are two node fields, left out of a file when empty. `refId` is the id in the text that wrote the node element; `instanceId`, on an instance only, is its id in the text that wrote the `<node ref>`. An id is non-empty and holds no `/`.
- **Text:** `id` or `id/id/...`; a component reference names its node the same way and takes the node's component of the field's exact class. An asset reference is the virtual path.
- **Scopes** are lexical: an instance, or the top of the tree. In scope S an id names S itself by its `refId`, and below S, not inside a deeper instance, a plain node by `refId` and an instance by `instanceId` (its `refId` is inner). The first segment is looked up in the nearest scope at or above the owner, then outward; the nearest scope that has it wins, with no backtracking. Each further segment is looked up in the instance the one before found.
- **The id index** (`SceneReferences.h`) is per scene, built at the first lookup after an id-bearing subtree left or moved, or an id changed; an attached subtree is added to what stands, so a run of copies builds it once. Ids of a node in a scene are written through `SetRefId` / `SetInstanceId`; a tree in no scene is walked from its top.
- **A load and an insert** (`Scene::Initialize`, `InsertNode`, so `InstantiateNode` and `DuplicateNode` too) link all the new nodes, check their references (`FindReferenceProblems`) and only then attach, so every id is found from the first `OnAttached`. A target may not be attached yet (no scene, components with no node): read it, add and take out nothing. Whoever puts nodes in one at a time (undo, a Stop, a changed node file, a streamed piece) holds a `Scene::ReferenceCheckHold`, which checks them together at its end, those marked for removal by then left out.
- **Hard and soft.** A hard reference that names nothing is one `LOG_ERROR` with the node, the field path and the text, and so is an id written twice in one scope. A hard asset is loaded then and held (`AssetRef::Get()`). A load does not look at a soft reference (`content_validate` reports one that names nothing); `SoftAssetRef::Request()` loads in the background. A dormant one (`ReferenceInfo::dormant`: kept data that nothing reads) is repointed by a copy and checked by nothing.
- **A copy** (`DuplicateNode`) gets free ids derived from those of the original (`<id>-2`) in the scope the two share, and its references into the original point into the copy. Ids below an instance stay: the copy of the instance is their scope. `CopyNode` numbers them from the id without its `-<n>`, else copies of copies grow them without bound, and lets its caller refuse a text (`CopiedTextIntern`): the pool never frees.
- **`MakeReferenceText`** is how an edit makes a text: it gives the missing ids (random, never from an app's seeded generator, so an edit does not move a replay) and answers nothing when the text would not resolve back.
- **A move** keeps no reference by itself: `NodeFileEdit/CLAUDE.md`, "A move".

## View size

A scene says how big its picture is in scene units (`<scene viewWidth="840" viewHeight="800">`). `Scene::Draw()` fits that view to the render output (one uniform scale, centered, bars on the free sides) for the draw pass only; without a view size (the default) one unit is one output pixel. Mouse positions arrive in output pixels: a handler maps them with `GetScene().ScreenToSceneX/Y` (the last draw's transform) before comparing with scene geometry.

**View variants** lay a scene out for other shapes of output: `<viewVariants><view name="Portrait" when="orientation:portrait" width="720" height="1280"/></viewVariants>` before `<nodes>`.

- `when` is a `UIVariantCondition` (`UI/CLAUDE.md`) over the output in **output pixels**; the first variant that holds and has a positive finite size wins, else the default view. A malformed `when` is one logged error and drops that variant.
- **Decided in `Draw()`, announced in `Update()`** (`SceneViewChangedEvent`, once per change, before the fixed updates): `Draw()` must not run handlers that change the scene.
- `GetViewWidth()` / `GetViewHeight()` are the **active** view's (the default's before the first draw).
- A tool forces a variant with `SetViewOverride()` (the editor's use: `UI/CLAUDE.md`, "Editor preview").

## 2D camera

`Camera2DComponent` moves and magnifies the 2D picture. The world position of its node is the scene point shown at the center of the view (the output for a scene without a view size), and `zoom` magnifies about that point, so a camera at the view center with zoom 1 changes nothing. The node's own rotation and scale are not read. The first camera that is shown (enabled, on a visible node the editor does not hide) in the order they were attached wins.

- **One mapping.** The camera and then the fit of the view make the one `ViewTransform` of `Draw()`, so drawing, culling, clips, particles, pointer targets, picks, `click_at` in scene units and gizmos follow it. `GetCameraTransform()` is the camera alone; `SetCamera2DIgnored()` is a tool's way to draw without it.
- **In screen space** stay the `Screen` and `SceneView` canvases (`extendToOutput` too), which set a transform of their own. `World` canvases follow the camera.
- **While the scenes are edited** the editor viewport draws without the camera: the scene shows as authored, and a gizmo drag of the camera node does not move the view under the pointer.
- The 3D pass has its own camera (`Spatial/CLAUDE.md`).

## Adding a component

1. Class in `Components/` (or an app module's) deriving `IComponent`, reflected as `.claude/rules/reflection-module.md` says. One quad and one sprite renderer per node count.
2. Subscribe in `OnAttached()` ("Component lifecycle"). `SubscribeInScene` in `Initialize()` joins the list when added at runtime but takes the channel path when read from a file.
3. A component that loads an asset as it attaches names it in `CollectAssets()`, so that a streamed piece loads it first (`Streaming/CLAUDE.md`, "Assets").
4. A public method is `BE_FUNCTION` (open to scripts) or `BE_CPP_ONLY("reason")` (ctest `BagiComponentApi`).
5. What is made from a field and not read on use: `WantsInspectorWrites()` with `OnPropertyWritten()`. Run-time state outside the fields: `SaveRunState()`. Else a row in `CI/scripts/check_component_rules.py` says why not (ctest `BagiComponentRules`).

## Gotchas

- **Update events are lists, input events are global.** `SubscribeInScene` of `SceneUpdateEvent`, `SceneFixedUpdateEvent` or `SceneSimulationEvent` registers in a list of the scene (`SceneUpdateList.h`) that `Scene::Update()` runs when the scene was active at its start. Last registered first, so the components of a node that allow several register anew, the last of the node first, when one joins or moves (inside a pass: after it) and run in node order. A handler may add and remove nodes and components: an added one runs from the next pass. A fixed step is the fixed pass, then the simulation pass. `MouseButtonDownEvent` and `ActionEvent` are global: `SubscribeInScene` filters them by `IsActive()`, plain `Subscribe` makes an inactive scene react.
- A component that reads a model owned by its `IApp` does nothing unless `AppManager::GetActive()` is that app.
- Do not keep `SceneNode*` / `IComponent*` across scene edits; hold `IntrusivePtr` or look up again.
