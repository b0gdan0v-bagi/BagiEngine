#pragma once

#include <BECore/Reflection/NodeId.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class IComponent;
    class SceneNode;

    /// The nodes and components the scripts of one `ScriptHost` may reach: what the links of a call are found in and handed out by
    class IScriptLinks {
    public:
        /// The node @p id names while a script may reach it, else null
        [[nodiscard]] virtual SceneNode* FindNode(NodeId id) = 0;

        /// The id a script holds for @p node, which a later `FindNode` finds; empty for a node a script may not reach
        [[nodiscard]] virtual Optional<NodeId> HandOutNode(SceneNode& node) = 0;

        /// The object value of @p component; empty for one a script may not reach
        [[nodiscard]] virtual Optional<ScriptHandle> HandOutComponent(IComponent& component) = 0;

    protected:
        IScriptLinks() = default;
        ~IScriptLinks() = default;
        IScriptLinks(const IScriptLinks&) = default;
        IScriptLinks& operator=(const IScriptLinks&) = default;
        IScriptLinks(IScriptLinks&&) = default;
        IScriptLinks& operator=(IScriptLinks&&) = default;
    };

}  // namespace BECore
