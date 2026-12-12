# Characters of the 3D world

`CharacterControllerComponent` (`../../Components/`, whose header says what the fields mean) on Jolt's `CharacterVirtual`. A character is no body: it is moved by casts of its shape, once a step, and what it meets is read from the world.

## What it is made of

- **Shape, offset, layer and mask are a collider's:** the first enabled one of the node that is no sensor. It has a collider record as any other, whose `character` is set in place of an `owner`, so its shape is made, remade and scaled as a body's and placed in the space of the node. Every other collider of the node, and every collider below it down to the next body, takes no part and says so: none of them may join a body above.
- **No character** is one error and the same `content_validate` finding (`CheckCharacter3D()`): no transform, no collider that is no sensor, a mesh, a `RigidBodyComponent` on the node, a body above that is not static, an uneven or non-positive scale, a place too far, a 2D scene (logged by the step of the 2D world, the only one that runs there). A size the shape cannot take is the collider's error. A disabled controller or collider takes the character out in silence.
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
