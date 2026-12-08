# 2D physics on Box2D v3: contacts, contact actions, joints, debug draw, editor, demo and stress scenes

- Version: 0.42.2
- Entry: physics-2d
- Date: 2026-12-07
- Bump: patch

## Added
- Contacts: `PhysicsWorld2D::GetContacts(PhysicsContactKind)` gives the dense lists of one step (begin and end touch, hit, sensor begin and end), and a collider with `reportContacts` gets a `PhysicsContactEvent`. Adapt: nothing; a game reads the lists or subscribes a collider.
- Contact actions in data: a collider names `enterAction`, `exitAction` and `hitAction` (with `hitActionMinSpeed`), run like the other actions of a node. Adapt: nothing.
- Joints: `RevoluteJointComponent`, `PrismaticJointComponent`, `DistanceJointComponent` and `WeldJointComponent`, with a 3D-ready axis. Adapt: nothing.
- Debug draw of colliders, bounds, contacts and joints (`PhysicsDebugDraw`), switched from the viewport toolbar and the control API (`physics_debug_draw`); `physics_pause` and `physics_step` pause and step a world. Adapt: nothing.
- Editor: a collider size tool in the viewport (`viewport.tool.collider`) and a Physics panel with the world's stats, pause and step. Adapt: nothing; a game that lists its own editor panels in `WidgetsConfig.xml` may add the Physics panel.
- BagiDemo switches scenes with a dropdown in every scene and has a physics scene; BagiStress measures physics in `StressPhysics`. Adapt: nothing.

## Changed
- `PhysicsWorld2D::Step` returns whether a step was simulated. Adapt: nothing; only `PhysicsWorld2DComponent` calls it.
