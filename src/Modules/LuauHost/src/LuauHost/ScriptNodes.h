#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scripting/IScriptLinks.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <LuauHost/LuauVm.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A node as a script names it in a call: a node value, or a path from the scene root ("" the root)
    using ScriptNodeRef = Variant<uint64_t, StringView>;

    /// What answers `self:node` and the node values of a VM, which name a node by SceneNode::GetRuntimeId(); the links of the method calls of its scripts are its own
    class ILuauNodeHost : public IScriptLinks {
    public:
        using IScriptLinks::FindNode;

        /// The node of @p instance, or the node at @p path from its scene's root when one is given; empty for none and for one being removed
        [[nodiscard]] virtual std::expected<Optional<uint64_t>, ScriptError> FindNode(uint32_t instance, Optional<StringView> path) = 0;

        /// The node at @p path below @p from, @p from itself for an empty one; empty for none and for one being removed
        [[nodiscard]] virtual std::expected<Optional<uint64_t>, ScriptError> FindBelow(SceneNode& from, StringView path) = 0;

        /// The number a node value holds for @p node, which is in the live tree
        [[nodiscard]] virtual uint64_t HandOut(SceneNode& node) = 0;

        /// Holds the node with the runtime id @p node when the scene has it in its tree; a value of an id it did not find answers as one of a removed node
        virtual void HandOutById(uint64_t node) = 0;

        /// The node @p node names while it is in its scene and not being removed, else null; asked only of an id this host gave
        [[nodiscard]] virtual SceneNode* ResolveNode(uint64_t node) = 0;

        /// The object value of the component @p type of @p node, the first of the type; @p script names a ScriptComponent by its file instead. Empty for none
        [[nodiscard]] virtual std::expected<Optional<ScriptHandle>, ScriptError> ComponentOf(SceneNode& node, StringView type, Optional<StringView> script) = 0;

        /// `self:element` and `node:element`: the object value of the first UI element @p name of the canvas of @p node; empty for no canvas and for no such element
        [[nodiscard]] virtual std::expected<Optional<ScriptHandle>, ScriptError> ElementOf(SceneNode& node, StringView name) = 0;

        /// `element:component`: the object value of the component @p type of the element behind @p element, a value ElementOf() gave; empty for none
        [[nodiscard]] virtual std::expected<Optional<ScriptHandle>, ScriptError> ElementComponent(ScriptHandle element, StringView type) = 0;

        /**
         * @brief `node:call` and `node:callScript`: calls @p method of a script of the node with @p arguments of the running thread
         *
         * That of the file @p script, else the first in node order that has the function. What it returns is left on top of the thread; the count of that.
         */
        [[nodiscard]] virtual std::expected<int, ScriptError> CallScript(uint64_t node, Optional<StringView> script, StringView method, LuauArguments arguments) = 0;

        /// `node:remove()`: takes the node out of its scene at the next safe point of Scene::Update(); nothing for a node that is gone already
        [[nodiscard]] virtual std::expected<void, ScriptError> RemoveNode(uint64_t node) = 0;

        /// `self:spawn`: a node made of the node file @p file as the last child of @p parent, called @p name when one is given
        [[nodiscard]] virtual std::expected<uint64_t, ScriptError> SpawnNode(uint32_t instance, StringView file, const ScriptNodeRef& parent, Optional<StringView> name) = 0;

        /// `self:clone`: the same of a copy of the node @p source
        [[nodiscard]] virtual std::expected<uint64_t, ScriptError> CloneNode(uint32_t instance, const ScriptNodeRef& source, const ScriptNodeRef& parent, Optional<StringView> name) = 0;

    protected:
        ~ILuauNodeHost() = default;
    };

    /**
     * @brief The nodes of a scene as its scripts hold them, by SceneNode::GetRuntimeId()
     *
     * A script may keep a value longer than its node lives, and no other node ever gets its number, so the value can only turn stale.
     * A handed out node is held until a later hand out finds it gone, or Clear().
     */
    class ScriptNodes {
    public:
        /// The number a script holds for @p node, which is in the live tree
        [[nodiscard]] uint64_t HandOut(SceneNode& node);

        /// The node @p id as it was handed out, removed or not, for what a message names; null once it has been dropped
        [[nodiscard]] const SceneNode* Held(uint64_t id) const;

        /// The handed out node @p id while it is in its scene and not being removed, else null
        [[nodiscard]] SceneNode* Resolve(uint64_t id) const;

        /// Drops every node: a held one keeps its components, and through them the VM
        void Clear();

    private:
        /// How many nodes are kept before the dead ones are first looked for
        static constexpr size_t kMinPruneSize = 64;

        void Prune();

        HashMap<uint64_t, IntrusivePtr<SceneNode>> _nodes;
        size_t _pruneAt = kMinPruneSize;
    };

}  // namespace BECore
