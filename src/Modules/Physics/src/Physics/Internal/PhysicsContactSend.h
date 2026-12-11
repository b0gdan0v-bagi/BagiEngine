#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <Physics/PhysicsContacts.h>

namespace BECore {

    /// The contacts of the last step by kind: what both worlds keep and what they send
    using PhysicsContactArrays = Array<Vector<PhysicsContact>, EnumUtils<PhysicsContactKind>::Count()>;

    /// Sends @p contacts: a PhysicsContactEvent to each collider that reports them, and the ActionEvents the colliders name; ends first, then begins, then hits.
    /// A handler of either may change the scene, drop the world and step it, so @p current is asked before each send and the rest is dropped when it says false
    void SendPhysicsContacts(const PhysicsContactArrays& contacts, FunctionRef<bool()> current);

}  // namespace BECore
