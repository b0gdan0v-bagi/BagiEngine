# World streaming

A large world is cut into pieces that are loaded ahead of a focus and dropped behind it.

## Pieces and places

A `WorldPiece` is a node file (the reference of `<node ref>`), the place it stands at and a radius. Places are `Vec3d` counted from the zero the scene started with, as `Scene/Origin` keeps them: an origin shift changes no piece, and tens of kilometres cost no precision.

## The component

`WorldStreamingComponent` holds the list and drives it in the scene update, so nothing streams while the scenes are edited or paused.

- **The focus** is the node of `focus`, else the first shown 3D camera. With neither, what is loaded stays.
- **A shown piece** is a generated child of the component's node, named `<name in the file> <index>`, so no save writes it. Its position is `Scene::ToScene(place)` at the moment of the insert; the turn and the scale of the file stay. The component's node and the nodes above it therefore have no transform (`content_validate` says so).
- **A piece goes** `Waiting` (wanted, nothing started) → `Downloading` (only on a web page that misses its node files: "On a web page") → `Reading` (a few at a time) → `Making` (its nodes, in no scene) → `Preparing` (its assets are on the way) → `Uploading` (its models are, and what its components make ahead) → `Ready` → `Adding` ("Over several frames") → `Shown`. Dropped before `Adding`, it is abandoned; a node in the scene leaves by `RemoveNodeLater` (`Removing` until it is out). A removed component drops everything at once, and `LoadNow()` on it, from a `stop` of a child too, makes nothing.
- **Holes:** a broken piece is one error and is not tried again while its entry lasts. A piece with a file that did not download is one error too, and is tried again once it has been dropped and is wanted anew. A piece that the focus stands in and that is not shown is one warning.
- **No hole allowed:** `LoadNow()` shows every wanted piece before it returns, its assets loaded on the main thread, with no bound of nodes, its attach and its first draw making whatever was not prepared. On the control service's manual clock every update does, since a replay must not depend on how fast the machine reads. Neither blocks on a download: on a web page a piece whose files are not there is asked for and shown by a later update, and `IsSettled()` is false until then.
- **`scene_get`** answers the loaded and the failed pieces, how many are pending and what their assets take (`live`).
- **The list:** one that only grew keeps what is loaded, so an app may extend a corridor as it goes; any other change drops all and starts over. A component of a piece may change it as it attaches: the next update takes that in, so a piece weighed in this one may be shown before the budget is asked about it.

## Over several frames

One update makes, attaches or removes at most `nodesPerFrame` nodes, counted together. A child of a piece's node goes whole, with all below it, so a child larger than the bound has an update of its own.

- **In:** the node of the piece goes in withheld (`SceneNode::IsDrawn()`), then its children one `InsertNode` each, and it is shown after the last. Withholding is apart from the `visible` flag, which the piece's own components and scripts may write at any time and keep. An XML file is read into nodes a child at a time too; a cooked one comes whole in one update.
- **So a component of a piece may look up as it attaches only its own subtree and the piece's node,** and one of the piece's node finds no children of the file then. A piece that needs more waits for its first update. The hidden children already update and collide.
- **References between the parts** are checked once, after the last: the component holds `Scene::ReferenceCheckHold` while a piece is partly in (one goes in at a time), which holds the check of every other insert of the scene too.
- **A piece never stays half in,** or the hold would last as long. Without a focus it still goes in (no other piece starts). A disabled component, which nothing updates, takes it back, removes at once what was already leaving and releases the assets of both, also when a component of the piece disabled it as it attached; enabled again, it streams the piece anew. `LoadNow()` on a disabled component still shows every wanted piece.
- **Out:** the node is withheld, its children leave within the bound, the node last. A piece dropped half way in leaves the same way.
- **The order of going in is not promised.** A piece does not wait for a nearer one that is still read, downloaded or preparing, so the children of the component's node stand in the order the pieces got ready (on one layer that is also their draw order). Of the pieces ready at once the nearest goes first.

## Assets

A piece goes into the scene only when what it loads at the attach is cached, so the insert reads no file.

- **What a piece loads** is what each component of its node names in `IComponent::CollectAssets()` and what its `AssetRef` fields name (`CollectHardAssets`), so a terrain's height map is one; then, round by round, what the loaded resources name in `IResource::CollectAssets()` (the textures of a material, the sprites of a skeleton). A load that no `CollectAssets()` names holds the main thread. An asset that fails does not stop the piece: its component tries it again as it attaches.
- **Models** that its model renderers and scatters draw are then uploaded before it goes in (`SceneSpatialSystem::PrepareModel()`), so its first draw decodes no image; a model only a collider names is not. A dropped piece gives them up before it releases its group, or the renderer's side would keep them cached.
- **What a component makes of its assets** in its attach or first draw is made ahead where it has `IComponent::PrepareAttach()` (a terrain: its heights and meshes, its collider: the shape): the components of a piece are asked every update, with the place they will stand at, until all are ready.
- **Release:** each piece holds its assets in an asset group of its own, released once its node has left the tree, so what no other piece and no handle holds leaves the cache. A removed or disabled component releases at once, so pieces still in the tree then keep their assets cached until an eviction.
- **Budget** (`budgetMB`): the pieces are admitted nearest first while the union of their assets fits (`StreamingPlan::Admit`); a held piece counts as `unloadMargin` nearer, and the piece the focus is inside is admitted whatever it takes. A piece weighs nothing until its assets were there once, and is then asked about before it is shown: the first approach loads more than the budget, and what it left out is not loaded again.
- **Not counted:** what the renderer makes of a model, the heights, chunk meshes and collider shape made of a terrain's height map (the file is what counts), and the pixels that wait for their upload.
- **Not ahead:** the pictures of a UI screen, what a component loads other than through `ResourceManager` (a scatter's density map), and the flat pictures of scattered models, baked by the first draw.

## On a web page

A page does not carry the `streamed/` folders (`FileSystem/CLAUDE.md`, "Files a page does not carry"); elsewhere none of this runs.

- **Node files** that the index lists for a piece are downloaded before the read, a few pieces at a time, nearest first.
- **Assets:** every round of `Preparing` is downloaded before the group is asked for it, so no load starts on a missing file.
- **Release:** a piece holds its files from the download on and lets them go with its asset group.
- **Nothing else is fetched ahead,** so these stay out of `streamed/`: the pictures of a UI screen, a scatter's density map, the picture of an `EnvironmentComponent` with its `.env`, anything loaded other than through `CollectAssets()`, `AssetRef` or a loaded resource's names.

## Opened pieces

A piece is edited as an authored instance of its node file under the component's node, at its place: the world's card in the Scene Editor adds and removes one, each a history step ("Pieces in the scene", `Widgets/SceneEditor/WorldPieceEdit.h`). An agent does the same with `sceneEditor.addNodeFile`, `scene_move_node` under the world node and `scene_set` of the position.

- **Streaming takes it for the piece** (`Opened`): nothing is read, nothing is dropped, and it is neither loaded nor pending. A save keeps it as a `<node ref>`, so the scene holds it in memory from its load on; `content_validate` warns.
- **It is recognised by its file and its position** when the piece comes to be wanted, so an instance that stands or has moved elsewhere is just a node, and the piece streams beside it. Once it has left the tree the piece streams again.

## State dumps

The run state of the component names the shown pieces and every piece node in the scene. A load reads and shows the shown ones before the dump's generated nodes are matched (`Dump/CLAUDE.md`), so they take the dumped values, with no bound of nodes and no look at the budget. A piece that was partly in or partly out is not made: its dumped node is removed, and it streams anew.

## Selection

`StreamingPlan` answers which pieces to load, keep and drop. It is pure (no scene, no engine service) and writes into the caller's buffers.

- **Distance** of a piece: from its place to the focus, or to the window of the path, whichever is smaller, minus the radius. The window is the stretch from `pathBehind` to `pathAhead` of arc length around the point of the path the focus stands at, so a piece along the way is wanted before the focus is near it.
- **Hysteresis:** loaded at `loadDistance`, dropped only beyond `loadDistance + unloadMargin`, so a focus at a border does not load and drop in turns.
- **Order:** nearest first. What the focus or the window has reached counts as equally near, and there the piece whose edge is nearer to the focus comes first, so a path is loaded from the focus outwards; then by index.
- **Where the focus stands on the path** is kept and searched only near the last answer, so a path that crosses itself or comes back does not make it jump. The whole path is searched at the start, after a path that is not the old one grown, and after a teleport (a move further than both `loadDistance` and `pathAhead`). A focus that leaves the path and walks to another stretch of it by small steps keeps the old stretch; the pieces around it are still loaded by the first rule.

## Threads

`NodeFileRead` takes one node file from disk to a node, in two halves, because nodes and pooled components are made on the main thread only (`Memory/CLAUDE.md`, "Pools").

- **On the pool:** the file is found through the content layers (`FindNodeFile`), then an XML one is parsed and expanded with its nested references, and of a cooked one only the bytes are read. No node is made and nothing is logged there: findings are kept as text. A single-thread build runs it in the cooperative queue of the frame.
- `ReadNow` does the first half on the caller's thread.
- **On the main thread:** `MakeRoot` and `MakeChild` make the nodes from that and log the findings, reading no file.
- **An XML file that nests a cooked one** (a project over a cooked package) is expanded again in `MakeRoot`: the elements of a cooked file come from its node. The task keeps every file it met for that.
- A mount or an unmount beside the read is safe (`FileSystem/CLAUDE.md`, "Threads"); a name unmounted meanwhile is read as unmounted, so its file may be found through a content root or not at all.
- Dropping the request abandons it: the task holds its own reference and writes only into the request.
