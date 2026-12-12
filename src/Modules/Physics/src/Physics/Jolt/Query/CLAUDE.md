# Queries of the 3D world

`PhysicsWorld3D::RayCast` and `RayCastAll`; what they take and answer: `../../PhysicsQueries3D.h`. Game code reaches the world with `scene.FindSystem<PhysicsWorld3D>()`.

- **A query reads the world as the last step left it.** Without a built world (before the first step, after it was dropped, in a scene simulated in 2D) it answers nothing. A body moved or a collider written since is met where and as it was; a collider or body removed or switched off since is never reported.
- **A tag may name nobody.** A removed collider's shape stays in its body until the next step, so `RemoveCollider` clears `ColliderTag3D::collider`, and a disabled collider keeps its shape that long too. Every reader of a tag checks for both as it needs.
- **Layers:** a hit is a collider whose layer is among `layers`. The collider's mask is not asked, a query having no layer of its own. A query gives no name a bit (`PhysicsLayers::FindMask`, never `GetBit` or `GetMask`): the bits of a world are for its colliders.
- **Sensors are never hit:** their shapes are outside the bodies.
- One hit per collider, its nearest; of equally near ones the lower (body id, sub shape id) first.
- A ray that starts inside a convex shape hits it at distance 0, with the normal against the ray. A mesh is one-sided.
- A segment of no length, or with an end that is not a number or lies beyond `PhysicsLimits::kMaxQueryMetres`, meets nothing.
- **No heap allocation** once the output vector and the world's scratch list have grown. The scratch list is in the world state, so queries belong to the main thread, as the scene does.
