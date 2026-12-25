# World streaming

A large world is cut into pieces that are loaded ahead of a focus and dropped behind it.

## Pieces and places

A `WorldPiece` is a node file (the reference of `<node ref>`), the place it stands at and a radius. Places are `Vec3d` counted from the zero the scene started with, as `Scene/Origin` keeps them: an origin shift changes no piece, and tens of kilometres cost no precision.

## The component

`WorldStreamingComponent` holds the list and drives it in the scene update, so nothing streams while the scenes are edited or paused.

- **The focus** is the node of `focus`, else the first shown 3D camera. With neither, what is loaded stays.
- **A shown piece** is a generated child of the component's node, named `<name in the file> <index>`, so no save writes it. Its position is `Scene::ToScene(place)` at the moment of the insert; the turn and the scale of the file stay. The component's node and the nodes above it therefore have no transform (`content_validate` says so).
- **A piece goes** `Waiting` (wanted, nothing started: where a step before the read belongs) → `Reading` (a few at a time) → `Shown`. Dropped, a read is abandoned and a shown node leaves by `RemoveNodeLater` (`Removing` until it is out). A removed component drops everything.
- **Holes:** a broken piece is one error and is not tried again while its entry lasts. A piece that the focus stands in and that is not shown is one warning.
- **No hole allowed:** `LoadNow()` shows every wanted piece before it returns. On the control service's manual clock every update does, since a replay must not depend on how fast the machine reads.
- **The list:** one that only grew keeps what is loaded, so an app may extend a corridor as it goes; any other change drops all and starts over.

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
- **On the main thread:** `MakeNode` makes the node from that and logs the findings, reading no file.
- **An XML file that nests a cooked one** (a project over a cooked package) is expanded again in `MakeNode`: the elements of a cooked file come from its node. The task keeps every file it met for that.
- The file system is read on the worker without a lock, so nothing may mount or unmount on it; the engine's is mounted at start.
- Dropping the request abandons it: the task holds its own reference and writes only into the request.
