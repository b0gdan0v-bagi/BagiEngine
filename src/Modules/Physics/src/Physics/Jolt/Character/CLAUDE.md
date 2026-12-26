# Characters of the 3D world

`CharacterControllerComponent` (`../../Components/`, whose header says what the fields mean) on Jolt's `CharacterVirtual`. A character is no rigid body: it is moved by casts of its shape, once a step, and the rest of the world meets the inner body below.

A script calls `Jump`, `GetVelocity`, `GetGroundState` (the name of the value), `GetGroundNormal` and `GetGroundNode` on the component, and **walks it by writing the field `moveVelocity`**: no method is marked for that, as the write already reaches the world. `WalkTo`, `StopWalk` and `GetWalkState` walk it to a point ("Walk").

## What it is made of

- **Shape, offset, layer and mask are a collider's:** the first enabled one of the node that is no sensor. It has a collider record as any other, whose `character` is set in place of an `owner`, so its shape is made, remade and scaled as a body's and placed in the space of the node. Every other collider of the node, and every collider below it down to the next body, takes no part and says so: none of them may join a body above.
- **No character** is one error and the same `content_validate` finding (`CheckCharacter3D()`): a further controller of a node that has one, no transform, no collider that is no sensor, a mesh or a terrain, a `RigidBodyComponent` on the node, a body above that is not static, an uneven or non-positive scale, a place too far, a 2D scene (logged by the step of the 2D world, the only one that runs there). A size the shape cannot take is the collider's error. A disabled controller or collider takes the character out in silence.
- A `CharacterVirtual` holds its system, so it goes before the system, and at once when its component or its collider leaves. Its id is from the world's own counter (`CharacterID::sNextCharacterID()` is the process's and would order contacts by history).

## The step

After the joints and before the Jolt step, characters in their order: take the shape and the writes of the node, set the velocity as `CharacterVirtual.h` describes above `ExtendedUpdate`, `ExtendedUpdate`, write the position.

- Writes from outside are found by comparing, as for a body: a moved node or parent is a teleport that keeps the velocity, a turn only turns.
- Since it moves before the bodies do, a platform is ridden by its velocity, not by where it gets to in the step.
- A vertical speed that the step could not follow at all is dropped, so a jump ends at a ceiling and a character wedged between steep slopes does not gather speed.
- It pushes dynamic bodies with impulses of at most `maxPushForce` and weighs `mass` on what it stands on.
- The ground node is read at the end of the step and held, since a sub shape id does not survive a reshape of its body.
- `GetVelocity()` is what the step reached, not what was asked.
- Layers: a `ShapeFilter` reads the `ColliderTag3D` of the leaf shapes, each layer in the other's mask.

## What meets it

A `CharacterVirtual` is nothing to the physics system, so it carries an **inner body**: kinematic, in the moving layer, of the tagged shape of its collider, put where the character is after every move. Sensors, queries (`ignoreBody` takes the character's node), the debug draw's bounds, contacts and their actions therefore see it under its collider, and the body side of each names the character's node. Characters block each other through these bodies.

- **The owner of a body is a node** (`ColliderTag3D.h`): a reader of the user data takes no component from it.
- **No contact against static or kinematic bodies:** Jolt pairs no kinematic body with them. The ground state says what it stands on.
- **A hit counts the other body's motion only:** the inner body is set to its place and has no velocity.
- **Jolt wakes nothing left behind** by a body that is set to its place, so what is in touch is woken when the character moves, is reshaped or leaves (`WakePhysicsPartners()`).
- **Its ends are the world's to report** (`KeepPhysicsPairsOf()`), before the body is destroyed or reshaped.
- It counts towards `maxBodies`. With no room there is one error, and the character still moves but nothing meets it.

## Walk

`WalkTo()` (`PhysicsWalk3D`) takes a path (`../Navigation/CLAUDE.md`) for the size of the character's shape and its padding, its `stepHeight`, `maxSlope`, layer and mask, and the step follows it. The walk is in the character record and in no field, so content and state dumps hold none of it.

- **While Walking the walk's horizontal velocity takes the place of `moveVelocity`**, so a game's script that writes it every frame does not turn the walk aside; the field is not written. A game stops a walk by `StopWalk()`, not by writing a velocity. Jumping, gravity and the ground's velocity are as ever; nothing turns the node.
- It goes no farther than the next point in a step, and is Arrived where the search would have ended: within reach of the target and about its height.
- **One that gets no nearer for a while of game time** finds its path anew from where it stands, so a wall put across the way is gone round; after a few times, or with no path, it is Stuck. A teleport is found the same way.
- A walk ends with the character (disabled, refused, its world dropped) and with a load of a state dump. An origin shift moves its points.
- The control method `walk_to` (`../../PhysicsWalkControl.h`) waits for a walk over frames. It tells its own walk from one a script began in its place by the walk's serial, and leaves no walk of its own behind when it gives up.
- Following a path allocates nothing on the engine's side; finding one, in `WalkTo()` or anew in the step, is not a per-frame call.
