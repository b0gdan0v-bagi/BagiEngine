# Queries of the 3D world

`PhysicsWorld3D::RayCast`, `RayCastAll`, `ShapeCast` and `Overlap`; what they take and answer: `../../PhysicsQueries3D.h`. App code reaches the world with `scene.FindSystem<PhysicsWorld3D>()`.

A script reaches it as a scene system, `self:sceneSystem("PhysicsWorld3D")`, and calls the same four (and `FindPath()`, `../Navigation/CLAUDE.md`). **The fields of `PhysicsQueryShape`, `PhysicsQueryFilter` and `PhysicsQueryHit` are the keys of its tables**, so a rename breaks scripts.

- **A query reads the world as the last step left it.** Without a built world (before the first step, after it was dropped, in a scene simulated in 2D) it answers nothing. A body moved or a collider written since is met where and as it was; a collider or body removed or switched off since is never reported.
- **A tag may name nobody.** A removed collider's shape stays in its body until the next step, so `RemoveCollider` clears `ColliderTag3D::collider`, and a disabled collider keeps its shape that long too. Every reader of a tag checks for both as it needs.
- **Layers:** a hit is a collider whose layer is among `layers`. The collider's mask is not asked, a query having no layer of its own. A query gives no name a bit (`PhysicsLayers::FindMask`, never `GetBit` or `GetMask`): the bits of a world are for its colliders.
- **Sensors are never hit:** their shapes are outside the bodies.
- One hit per collider, its nearest (of an overlap: its deepest contact); of equally near ones the lower (body id, sub shape id) first, so the hits of an overlap, all at distance 0, come in that order.
- A ray that starts inside a convex shape hits it at distance 0, with the normal against the ray. A shape cast that starts in overlap with a convex shape hits it at distance 0 whichever way it goes, the normal leading out.
- **A mesh is one-sided** for every query: a cast that comes at a triangle from behind, or an overlap whose centre is behind it, passes.
- A segment of no length (for a shape that is what `Overlap` asks), or a point that is not a number or lies beyond `PhysicsLimits::kMaxQueryMetres`, meets nothing.
- **No heap allocation** once the output vector and the world's scratch list have grown: the queried Jolt shape lives on the stack (`SetEmbedded`), never `new`. The scratch list is in the world state, so queries belong to the main thread, as the scene does.

## Pick

`PhysicsWorld3D` offers its colliders to the pick of a scene simulated in 3D (`SceneSystem::FindPickShape()`; who takes what: `BECore/Scene/Spatial/CLAUDE.md`, "Picking"). Unlike a query:

- **The body is where its node is now**, composed from the components, so a paused or edited scene is picked as it is seen. With a built world the shape is the record's, as the last step left it, so nothing is cooked, and a collider added, reshaped or moved within its body shows after the next step; without one it is the preview the debug draw shares (`../PhysicsColliderShapes3D.h`).
- Sensors are offered, and marked so. A disabled collider, one with no enabled body and one a build would refuse take no part.
