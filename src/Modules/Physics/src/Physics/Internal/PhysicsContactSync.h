#pragma once

#include <box2d/id.h>

namespace BECore {

    struct PhysicsWorld2DState;

    // Box2D reports the end of what was destroyed with the next step, when its id names nothing any more: who a shape was is kept before it goes

    /// Before @p shape, which is valid, is destroyed
    void KeepPhysicsShape(PhysicsWorld2DState& state, b2ShapeId shape);
    /// Before @p chain, which is valid, is destroyed
    void KeepPhysicsChain(PhysicsWorld2DState& state, b2ChainId chain);
    /// Before @p body, which is valid, is destroyed with its shapes
    void KeepPhysicsBodyShapes(PhysicsWorld2DState& state, b2BodyId body);

    /// After a step: the contacts Box2D saw in it replace those of the state, and what was kept of destroyed shapes is let go
    void ReadPhysicsContacts(PhysicsWorld2DState& state);

    /// Lets go of the contacts and of what was kept, with the world they are of
    void ClearPhysicsContacts(PhysicsWorld2DState& state);

    /// Sends the contacts of the last step: a PhysicsContactEvent to each collider that reports them, and the ActionEvents the colliders name.
    /// A handler of either may change the scene, drop the world and step it
    void SendPhysicsContacts(const PhysicsWorld2DState& state);

}  // namespace BECore
