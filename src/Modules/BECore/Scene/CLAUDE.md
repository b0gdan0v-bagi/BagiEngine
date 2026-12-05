# Scene Module Guidelines

## Overview

Scene graph: `SceneManager` → `Scene` → `SceneNode` → `IComponent`. Everything is reflected and loaded from `config/SceneConfig.xml` (the editor: `.claude/rules/widgets-module.md`).

| Class | Role |
|-------|------|
| `SceneManager` | Built by `LoadSceneManagerFromConfig()` (`SceneLoader.h`: `SceneConfig` with its node references expanded, see "Node files") in `CoreManager::OnApplicationInit`. Holds `_scenes`; the first one is active after `Initialize()`; `UpdateAll()` / `DrawAll()` drive the active scene. It is the only writer of `Scene::IsActive()` |
| `Scene` | `FACTORY_BASE`. Owns a runtime root node (`"Root"`) and the serialized `_nodes`; optional view size `viewWidth` / `viewHeight` and `viewVariants` (see "View size"). `Update()`: "Gotchas"; `Draw()` runs `SceneDrawSystem` ("Draw order"). `PrepareForSave()` copies the live hierarchy back into `_nodes` without generated top-level nodes |
| `SceneConfigWriter` | A live scene into its `SceneConfig` file (`SaveSceneToConfig`): the editor's Save and `scene_save` ("Saving") |
| `SceneNode` | `FACTORY_BASE`, XML element `node`: `_name`, `_layer` (attribute `layer`, default 0), `_components`, children. `FindTransform()` / `FindRect()` answer with no lookup while the node has a scene, so nothing deserializes into such a node. **`IsGenerated()`** (never in a file): true for a node made at run time; Save and `DuplicateNode` skip it with its subtree, since its maker makes it again (`SceneNode.h`) |
| `NodeBox` | `NodeBox.h`: a node's box in scene space (position in the parent's space when written); code reaches a node's size, pivot and corners through it. The size and pivot are the `RectComponent`'s (without one: none), and a write of them never adds a component, so loaded content keeps its form |
| `ScenePick` | Picks by a point or a box, selection outlines: the viewport and `scene_pick` |
| `IComponent` | `FACTORY_BASE` and `SubscriptionHolder` (`Events/CLAUDE.md`); `GetNode()`, and `GetScene()`, which is the node's scene ("Component lifecycle") |
| `SceneNodeFiles` / `SceneLoader` | `SceneNodeFiles`: the expansion of `<node ref>` and the node loaders. `SceneLoader`: `LoadSceneManager(configRoot, loader)` builds the `SceneManager` from the expanded copy. `SceneNodeInstance`: one node to and from XML |

## XML shape

```xml
<SceneManager><scenes><scene type="Scene" name="MainScene"><nodes>
  <node name="YellowQuad"><components>
    <component type="TransformComponent" x="167.3" y="107.7"/>
    <component type="RectComponent" width="42.5" height="71.7"/>
    <component type="QuadRendererComponent"/>
  </components></node>
</nodes></scene></scenes></SceneManager>
```

`type` is the component class name; fields lose the underscore. A `<node type>` makes a `SceneNode` subclass through its factory (unknown: an error and a plain node). A sleeping component has `enabled="false"` ("Component lifecycle"). A game's `SceneConfig.xml` wins.

**Nested nodes:** a node can hold `<children><node name layer>..</node></children>` after its `<components>`, to any depth, in file order, wired like a top-level node (`OnAttached` once). `<node ref>` is a top-level element only: not inside `<children>`.

## Node files

- **Reference:** `<node ref="nodes/MahjongHud"/>` in `<nodes>`: a path relative to the `config` mount point, without `config/` and `.xml`: segments of `[A-Za-z0-9_-]` separated by `/` (`IsValidNodeRef`).
- **Node file:** its document element is one `<node>` like an inline one; it is no reference, so no nesting and no cycle. The reference is replaced by a copy of it in place: the order of the references is the scene, draw and input order.
- **Overrides of an instance** ride on the reference and are merged into the file's node before the copy (`ApplyNodeOverrides`):
  ```xml
  <node ref="nodes/MahjongSeatPlate" name="SeatEast" layer="3"><components>
    <component type="TransformComponent" x="40"/></components></node>
  ```
  `name` and `layer` (`kNodeOverrideAttributes`) replace the node's; any other attribute but `ref` is an error. The one child is `<components>` of `<component type>`, each merged into the file's component of that type: an attribute replaces or adds, child elements replace the file's of that name whole. **A field is overridden whole in either spelling** (`color="1,2,3,4"` or `<color .../>`); both in one override, or a `type` the file lacks or a repeated one, is an error. A migration that rewrites components must treat a reference's `<component>` elements too.
- **Where the file is found:** `MakeFileSystemNodeLoader` walks the layers of `config` from the top; the first with `<ref>.xml` or `<ref>.bin` wins whatever the extension, and both in one layer drop the reference with an error. A `.bin` is a stamped `SceneNode` (`Config/CLAUDE.md`, "Binary configs").
- **Errors never stop a game:** a bad reference, override or node file is one `LOG_ERROR`; the element is dropped, the rest loads.
- **The expansion is done on a copy:** the cached document of `ConfigManager` keeps its references. To read the **file**: `LoadSceneDocument`.
- **A cooked `SceneConfig.bin`** is read as it is (`LoadSceneManagerFromBinary`; `Config/CLAUDE.md`, "Binary configs").
- **`sourceRef`:** `SceneNode::GetSourceRef()` names the node file of an instance.
- **Runtime instantiation:** `Scene::InstantiateNode(reference, loader, parent, index)` (`Scene.h`) expands as the load does and wires the node as `Initialize` does.

## Saving

- **A save edits the file's `<scene>`** (`PatchSceneElement`) only where it differs from the live scene: order, spelling, explicit defaults and comments stay (one directly above a node goes with the node). New elements take the normal form, and so does the whole element, with a warning, when the edited one would not load as the live scene.
- **An instance is saved as `<node ref>`** with the overrides that differ (`BuildNodeReference`: the file without overrides is the baseline, both compared field by field, the result loaded back and refused unless it equals the live node). A node that gained, lost or reordered a component, differs in its type or in a field the overrides lack, **has authored children** (generated ones do not count), whose file is gone or changed, or saved without a loader, is written inline with one warning: its data is kept, the link is not. A nested node is always written inline, `<children>` recursively. An authored node under a generated parent is not written and is noted.
- **The normal form** of a node (`AppendNodeElement`: Save, `DuplicateNode`) takes its own fields from the virtual `SceneNode::Serialize`, so a new reflected field needs nothing in the writer. **Only what differs from the defaults is written** (a node or component field equal to a fresh object's, `name` excepted; a scene attribute equal to a default `Scene`'s). Nor a field the component does not save (`IComponent::IsFieldSaved`): `texturePath` / `srcRect` of a sprite with a `spriteId`, which the library gives at each attach.

## Node file documents

`NodeFileDocument`: a node file edited as data, for the `doc_*` methods (`.claude/rules/control-document-api.md`), over `XmlFileDocument` (`BECore/Widgets/`). A save patches the file as "Saving" does, and a file changed on disk is read again with the unsaved fields moved onto it (`PatchNodeElement`).

## Editing the tree

`Scene::MoveNode` reparents and reorders (components and their local values stay), `DuplicateNode` deep-copies a subtree after the original, `InsertNode` wires a node never in a scene (`DeserializeNode`); what each refuses: `Scene.h`. `SceneNode::InsertComponent(component, index)` attaches an initialized component (`DeserializeComponent`) without `Initialize()`, replacing nothing (undo: `Edit/CLAUDE.md`).

## Component lifecycle

1. Deserialization creates the component through `AbstractFactory<IComponent>` and calls `Initialize()` (the reflection hook: runs even when there is no node yet).
2. `Scene::Initialize()` → `SceneNode::WireToScene()` sets the node and calls `OnAttached()`. `AddComponent` does the same at runtime.
3. Do node-dependent setup in `OnAttached()`: event subscriptions, resource lookups, sibling components via `GetNode().GetComponent<T>()`. This runs for the components of **every** scene, so subscribe with `SubscribeInScene` (Gotchas).

**Detached** (before step 2, after `RemoveComponent` or a replacement by `AddComponent`, once the node died): `TryGetNode()` / `TryGetScene()` are null, `GetNode()` / `GetScene()` assert and `SubscribeInScene` joins no update list. What can run then (a destructor, a held component's public method or `UIInput` handler, a handler after it removed itself) asks the `Try` pair. A dying scene leaves the nodes of its tree, but a node `RemoveChild()` took out still names it: do not hold one longer than the scene.

**Sleeping** (`IComponent::IsEnabled()` false: the saved, hidden field `enabled`). At run time `SetEnabled()` writes it, also for `scene_set`, and calls `OnEnabledChanged()` on a change; a load calls no hook.
- Off: both update lists, `SubscribeInScene` handlers, the draw pass (`OnDraw()`, the quad or sprite, the clip of a `ClipRectComponent`), mouse input. Read at each call: no list is rebuilt.
- On: `Initialize()`, `OnAttached()`, `OnPropertyWritten()`, plain `Subscribe` handlers (one that cares asks `IsEnabled()`), calls of code.
- `TransformComponent` and `RectComponent` have `CanBeDisabled()` false: others read their fields.

## Draw order

Drawing is not an event. `Scene::Draw()` hands the pass to `SceneDrawSystem`, a loop over the scene's `SceneDrawList` (`SceneDrawList.h`): one entry per drawing component of a visible node, in draw order. It is rebuilt only when `IsDrawListValid()` is false; a steady frame only loops. The system draws the quad and the sprite from their fields, every other component through `IComponent::OnDraw()`. `HasOnDraw()` is asked once per rebuild: false leaves a component out (default true). A custom `OnDraw()` needs no flush.

- **Culling:** a quad or sprite whose box cannot reach the render output is skipped, its clip push too; `OnDraw()` is never culled (`.claude/rules/rendering-module.md`, "Texture Pipeline").
- A lower layer is drawn first (default 0, negative = background). On one layer: scene order, parent before children, later siblings on top. A child does not inherit its parent's layer.
- **Draw groups** (`IComponent::IsDrawGroup()`: `SortingGroupComponent`): the subtree is one block at the node's own layer and scene order. In it: the node, then those below by layer (counted in the block: a negative one is a shadow pass under its layer 0), `SetDrawKey()` of the group's child they hang from, scene order. Groups nest. With a group, a rank asked while stale orders the whole tree anew.
- **Run-time node state**, never saved or copied: `SetDrawKey()` and `SetVisible(false)`: the subtree is not drawn, so takes no pointer input (a canvas asks `IsVisibleInTree()`) and is not picked; it keeps its ranks and still updates. The editor flag `Hidden` (`SceneNode.h`), a switch of its own, draws the same way.
- **Override `OnDraw()`, never subscribe to draw.** Only the active scene draws. `OnDraw()` only reads state and issues renderer calls: it must not add or remove nodes or components, call `SetLayer()`, `SetDrawKey()` or `SetVisible()`, or change the editor flags: the list holds raw pointers and is stale after such a change (Debug asserts).
- **A node's layer changes only through `SceneNode::SetLayer()`**, which makes the list and the ranks stale: a direct write to the reflected `_layer` (reflection) shows only after a rebuild that nothing triggers.
- `Scene::GetDrawRank(node)` is a node's place in this order, from which `GetInputOrder(component)` makes the key of every `UIInput` handler (`Input/CLAUDE.md`); `GetDrawPass()` counts the `Draw()` calls, so a target takes input only for a node that drew; a `ClipRectComponent`'s clip is pushed around the entries that name its node as clip owner.

**Rotation and flip** (renderer side: `.claude/rules/rendering-module.md`): turn and scale are about the pivot of the box (`RectComponent`), **normalized in the box**; a `Contain` sprite is fitted in the unscaled box and goes with it. A mirroring scale and the sprite's `_flipX` / `_flipY` undo each other. Hit shapes taken from the node's box follow it (`Input/CLAUDE.md`). Text, particle areas, `World` canvases and clips take the upright rect: scaled, not turned.

## Transform hierarchy

A `TransformComponent` holds a position, a rotation (`Quat`) and a scale against the nearest ancestor node that has one (a node without passes through; none: the scene). The position is the top left corner of the unturned, unscaled box, counted from the parent's box corner; rotation and scale act about the pivot of the node's `RectComponent`, and the nodes below follow both. In a file position and scale are flat attributes (an override replaces a child element whole), the rotation is the child `<rotation x y z w/>`. The accessors are local; scene values come from `NodeBox.h` or `GetWorldPlacement()`.

- **Seen in 2D** as the XY projection of the world matrix: an upright rect (scaled, not turned), a turn and mirror flags. An uneven scale above a turn shears, which only `GetWorld2D()` says. A scale of zero leaves no area: quad, sprite, text and node shapes show and hit nothing.
- **Cached** per transform and composed at the first read after a change, parents first: a steady frame composes nothing (`Scene::GetWorldResolves()`). A **flat** node (only a move above, no scale, a turn about Z) stays clean when it moves or turns.
- **Invalidated**, with all below, by a changing setter of the transform or the rect, their `Initialize()` and `OnPropertyWritten()`, adding, inserting or removing either, and a node entering, leaving or moving in the tree. A write by reflection that calls no hook leaves the old place.
- **Invariant:** below a stale transform all are stale, so a write to a stale one walks nothing. A transform that is added is stale over clean ones, so that walk goes past it.
- A component without a node or a scene composes at every read: a load writes fields directly. A node `RemoveChild()` took out is measured from the top of its own subtree.

## Object model

The components are the truth: reflection, the XML and the inspector build on `SceneNode` + `IComponent`. Each subsystem keeps a dense list derived from them and rebuilt only when its key moved (`SceneUpdateList`, `SceneDrawList`, the particle pools).

- It is **not** a pure ECS: most fields have no setter hooks, so a stored copy would be refreshed every frame. A write by name (`scene_set`/`doc_set`, list edit, undo) calls `IComponent::OnPropertyWritten(field)`.

## View size

A scene says how big its picture is in scene units: `<scene type="Scene" name="GameScene" viewWidth="840" viewHeight="800">`. Everything in the scene is in these units, and the engine fits the view to the render output:

- `Scene::Draw()` picks the active view (below) for the renderer's output size and sets `ViewTransform::Fit(...)` (one uniform scale, the view centered, bars on the free sides) with `IRenderer::SetViewTransform()` for the draw pass only.
- Without a view size (both 0, the default) the transform is the identity: one unit is one output pixel.
- Mouse positions arrive in output pixels; a handler maps them with `GetScene().ScreenToSceneX/Y` (the last draw's transform) before comparing with scene geometry.

**View variants.** A scene may declare other view sizes for other shapes of output, so a game lays itself out for portrait too:

```xml
<scene type="Scene" name="T" viewWidth="1280" viewHeight="720"><viewVariants>
  <view name="Portrait" when="orientation:portrait" width="720" height="1280"/>
</viewVariants><nodes>...
```

- `when` is a `UIVariantCondition` (`UI/CLAUDE.md`) over `{0, 0, outputWidth, outputHeight}` in **output pixels**; the first variant that holds and has a positive finite size wins, else the default view. A malformed `when` is one logged error and drops that variant.
- **Decided in `Draw()`, announced in `Update()`:** `GetActiveView()` is right inside `OnDraw()` (without a renderer: the default view). `Update()` sends `SceneEvents::SceneViewChangedEvent {scene, view}` once per change, before the fixed updates (`Draw()` never: it must not run handlers that change the scene).
- `GetViewWidth()` / `GetViewHeight()` are the **active** view's (the default's before the first draw).
- **A tool's override** of the pick: `SetViewOverride()` (`Scene.h`; the editor's use: `UI/CLAUDE.md`, "Editor preview").

## Built-in components (`Components/`)

| Component | Fields | Behavior |
|-----------|--------|----------|
| `TransformComponent` | `_x`, `_y`, `_z`, `_rotation`, `_scale[XYZ]` | Position in view units (pixels when the scene has no view size), turn and scale: "Transform hierarchy" |
| `RectComponent` | `_width`, `_height`, `_pivotX`, `_pivotY` | The size of the node's box and the pivot of its turn (`NodeBox`) |
| `QuadRendererComponent` | `_color`, `_blend` | `HasOnDraw()` is false: `SceneDrawSystem` fills the node's box; one quad per node counts |
| `SpriteRendererComponent` | `_spriteId`, `_texturePath`, `_srcRect`, `_fit`, `_blend`, `_flipX`, `_flipY` | Drawn as the quad is; one sprite per node counts, none without a texture. `_fit`: `SpriteFit` (`Contain` keeps the source's aspect). |
| `PointerTargetComponent` | none (base) | The base of a scene object that takes the pointer at its place in the draw order: shape and pointer callbacks (`Input/CLAUDE.md`) |
| `ClickableComponent` | `_actionName`, `_shape`, `_blocksInput` | A `PointerTargetComponent`: a press in the node's box (or its ellipse) emits `InputEvents::ActionEvent` |
| `ClipRectComponent` | none | The node's upright rect clips the node and its subtree, what they draw and what they hit (`Input/CLAUDE.md`) |
| `SortingGroupComponent` | none | The node's subtree is one block of the draw order ("Draw order") |
| `TextComponent` | `_text`, `_fontPath`, `_fontSize`, `_color`, `_align`, ... | Draws text in the node's box in `OnDraw()` (`Text/CLAUDE.md`) |
| `UICanvasComponent` | `_space`, `_visible`, `_elements`, ... | A canvas of in-game UI (`UI/CLAUDE.md`) |
| `ParticleEmitterComponent` | `_effect`, `_playOnStart`, `_burstAction` | Plays a `ParticleEffect` at the node, one `DrawGeometry` batch (`Particles/CLAUDE.md`) |
| `RenderProbeComponent`, `ChangeToRandomColorDebugComponent` | | Debug: cells of the renderer primitives; recolors the node's quad on an action |

## Adding a component

1. Class in `Components/` (or a game module's) deriving `IComponent`, reflected as `.claude/rules/reflection-module.md` says.
2. Subscribe in `OnAttached()` through `SubscribeInScene<Event, &Name::Handler>(this)`. Plain `Subscribe` is only for a handler that must run whichever scene is active; `SubscribeInScene` in `Initialize()` joins the list when added at runtime but takes the channel path when read from a file.

## Gotchas

- **Update events are lists, input events are global.** `SubscribeInScene` of `SceneUpdateEvent` / `SceneFixedUpdateEvent` registers in the scene's list (`SceneUpdateList.h`), which `Scene::Update()` runs when the scene was active at its start: no tree walk, no per-call filter. Last registered first, stable; a component leaves with its node or `RemoveComponent`, and one added to a removed node never joins. A handler may add and remove nodes and components: an added one first runs next pass, a removed one is skipped. `MouseButtonDownEvent` and `ActionEvent` are global `EventBase` events: `SubscribeInScene` filters them per call by `IsActive()`, plain `Subscribe` makes an inactive scene react.
- A component that reads a model owned by its `IGame` does nothing unless `GameManager::GetActive()` is that game.
- Do not keep `SceneNode*` / `IComponent*` across scene edits; hold `IntrusivePtr` or look up again.
