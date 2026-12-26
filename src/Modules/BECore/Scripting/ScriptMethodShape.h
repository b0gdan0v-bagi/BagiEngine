#pragma once

#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Reflection/TypeRegistry.h>

namespace BECore {

    /// What a call of a method by a script needs of its caller, from the types of its parameters and of its result
    struct ScriptMethodShape {
        /// Every type of the signature, the fields of its structs too, is one a call carries
        bool carried = true;
        /// A parameter is a struct or a list, which the caller's `IScriptValues` reads
        bool takesTables = false;
        /// The result is a struct or a list, which an `ISerializer` of the caller takes
        bool givesTable = false;
        /// The signature holds a link to a node or to a component
        bool needsLinks = false;
    };

    /**
     * @brief The shape of a `callable` method: a walk of the whole type graph of its signature, so a recursive struct ends
     *
     * Carried are bools, numbers (a `NodeId` too), texts, enums, math values, links, and structs, lists and `Optional`s of these.
     * A struct is a type @p registry knows. A result that holds a link with a `const` pointee is not carried: what a script holds
     * may change what it names. It allocates, so a caller keeps the answer.
     */
    [[nodiscard]] ScriptMethodShape ScriptShapeOf(const MethodDesc& method, const TypeRegistry& registry);

}  // namespace BECore
