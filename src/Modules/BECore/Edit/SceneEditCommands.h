#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Format/Format.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <type_traits>

namespace BECore {

    class IComponent;
    class UICanvasComponent;
    class UIElement;

    /// What applying commands did to a scene, for whoever shows it (SceneEditAppliedEvent)
    struct SceneEditEffect {
        uint64_t node = 0;
        bool treeChanged = false;
    };

    /// A command of a SceneEditHistory but the change of a component's fields (ComponentEditCommand): it finds what it names in the scene it is given
    class SceneEditCommand : public IEditCommand {
    public:
        /// Brings what the command names in @p scene to @p side; false, with nothing changed, when it is not there to be brought
        [[nodiscard]] virtual bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) = 0;

        /// Appends to @p into the node files that data held for bringing something back was read from: that data is stale once one of them changes
        virtual void AppendHeldSources(Vector<PoolString>& /*into*/) const {}
    };

    /// A node that one side of the command has and the other has not: an addition or a removal
    class SceneNodePresenceCommand : public SceneEditCommand {
    public:
        /// Of @p node, which is in the scene now. @p presentAfter says it was added; false that applying `After` removes it
        SceneNodePresenceCommand(const SceneNode& node, bool presentAfter) : _node(node.GetRuntimeId()), _name(node.GetName()), _presentAfter(presentAfter) {}

        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override;

        /// The node, under the name it had when the command was made
        void Describe(EditDescription& into) const override;

        void AppendHeldSources(Vector<PoolString>& into) const override {
            _snapshot.AppendSourceRefs(into);
        }

    private:
        uint64_t _node;
        PoolString _name;
        bool _presentAfter;
        /// Taken at each removal, so what comes back is the node as it left
        NodeSnapshot _snapshot;
    };

    /// A component that one side of the command has and the other has not
    class SceneComponentPresenceCommand : public SceneEditCommand {
    public:
        /// Of @p component, which is attached to a node now. @p presentAfter as in SceneNodePresenceCommand
        SceneComponentPresenceCommand(const IComponent& component, bool presentAfter);

        [[nodiscard]] const ComponentAddress& GetAddress() const {
            return _address;
        }

        /// False that applying `After` takes the component away
        [[nodiscard]] bool IsPresentAfter() const {
            return _presentAfter;
        }

        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override;

        void Describe(EditDescription& into) const override;

        void AppendHeldSources(Vector<PoolString>& into) const override {
            _snapshot.AppendSourceRefs(into);
        }

    private:
        ComponentAddress _address;
        bool _presentAfter;
        ComponentSnapshot _snapshot;
    };

    /// A component that has another place among those of its node
    class SceneComponentMoveCommand : public SceneEditCommand {
    public:
        /// Of @p component, which has moved already; @p before is the place it had among all components of its node
        SceneComponentMoveCommand(const IComponent& component, size_t before);

        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override;

        [[nodiscard]] bool HasNoChange() const override {
            return _before == _after.index;
        }

        void Describe(EditDescription& into) const override;

    private:
        ComponentAddress _after;
        size_t _before;
    };

    class SceneNodeMoveCommand : public SceneEditCommand {
    public:
        SceneNodeMoveCommand(uint64_t node, const NodePlace& before, const NodePlace& after) : _node(node), _before(before), _after(after) {}

        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override;

        [[nodiscard]] bool HasNoChange() const override {
            return _before == _after;
        }

        void Describe(EditDescription& into) const override;

    private:
        uint64_t _node;
        NodePlace _before;
        NodePlace _after;
    };

    /// An id references name a node by, given to a node that had none
    class SceneNodeIdCommand : public SceneEditCommand {
    public:
        SceneNodeIdCommand(uint64_t node, PoolString id, bool isInstanceId) : _node(node), _id(id), _isInstanceId(isInstanceId) {}

        /// Leaves @p effect alone: the field edit of the same step says what to select, not the node it names
        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override;

    private:
        uint64_t _node;
        PoolString _id;
        bool _isInstanceId;
    };

    /// A value of a node that is written through @p Set
    template <typename TValue, void (SceneNode::*Set)(TValue)>
    class SceneNodeValueCommand : public SceneEditCommand {
    public:
        SceneNodeValueCommand(uint64_t node, TValue before, TValue after) : _node(node), _before(before), _after(after) {}

        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override {
            SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), _node);
            if (node == nullptr) {
                return false;
            }
            (node->*Set)(side == EditSide::Before ? _before : _after);
            effect.node = _node;
            return true;
        }

        [[nodiscard]] bool Absorb(IEditCommand& newer) override {
            auto* const other = dynamic_cast<SceneNodeValueCommand*>(&newer);
            if (other == nullptr || other->_node != _node) {
                return false;
            }
            _after = other->_after;
            return true;
        }

        [[nodiscard]] bool HasNoChange() const override {
            return _before == _after;
        }

        /// One change, of `name` or of `layer`
        void Describe(EditDescription& into) const override {
            into.node = _node;
            if constexpr (std::is_same_v<TValue, PoolString>) {
                into.changes.push_back({"name", _before.ToStringView(), _after.ToStringView()});
            } else {
                _texts[0] = "{}"_format(_before);
                _texts[1] = "{}"_format(_after);
                into.changes.push_back({"layer", _texts[0], _texts[1]});
            }
        }

    private:
        uint64_t _node;
        TValue _before;
        TValue _after;
        mutable Array<String, 2> _texts;  ///< what the views of a description of a number look at
    };

    using SceneNodeNameCommand = SceneNodeValueCommand<PoolString, &SceneNode::SetName>;
    using SceneNodeLayerCommand = SceneNodeValueCommand<int32_t, &SceneNode::SetLayer>;

    /**
     * @brief An element of the element tree of a canvas that one side of the command has and the other has not: of `elements`, or of the `children`
     * or `components` of an element below it
     */
    class CanvasListElementCommand : public SceneEditCommand {
    public:
        /**
         * @brief Of the list at @p path of @p canvas, which is attached to a node
         * @param presentAfter As in SceneNodePresenceCommand
         * @param saved What the removal saved, when @p presentAfter is false
         */
        CanvasListElementCommand(const IComponent& canvas, PropertyPath path, size_t at, bool presentAfter, Vector<uint8_t> saved);

        /// Of the canvas
        [[nodiscard]] const ComponentAddress& GetAddress() const {
            return _address;
        }

        [[nodiscard]] bool Apply(Scene& scene, EditSide side, SceneEditEffect& effect) override;

        /// The canvas and the element's place in its list
        void Describe(EditDescription& into) const override;

        void AppendHeldSources(Vector<PoolString>& into) const override {
            into.insert(into.end(), _sources.begin(), _sources.end());
        }

    private:
        ComponentAddress _address;
        PropertyPath _path;
        size_t _at;
        bool _presentAfter;
        /// Taken at each removal
        Vector<uint8_t> _saved;
        Vector<PoolString> _sources;  // the node files `_saved` may come from
    };

    /// Whether @p path names a list of the element tree of a canvas, whose changes no field change of ComponentEditState covers
    [[nodiscard]] bool IsCanvasTreeList(const PropertyPath& path);

    /// The authored element of @p canvas whose list the tree path @p path ends at; null for `elements` itself and for a position past a list
    [[nodiscard]] UIElement* FindCanvasListOwner(UICanvasComponent& canvas, const PropertyPath& path);
    [[nodiscard]] const UIElement* FindCanvasListOwner(const UICanvasComponent& canvas, const PropertyPath& path);

    /// Tells @p canvas and the element concerned that the tree list at @p path has another number of elements
    void NotifyCanvasListChanged(UICanvasComponent& canvas, const PropertyPath& path);

    /// The component at @p address in @p scene; null when the node is gone or holds something else at that place
    [[nodiscard]] IComponent* FindComponentAt(Scene& scene, const ComponentAddress& address);

    /// The address of @p component, which is attached to a node
    [[nodiscard]] ComponentAddress AddressOf(const IComponent& component);

    /// Applies one command a SceneEditHistory holds, of either kind, to @p scene; false when it no longer resolves
    [[nodiscard]] bool ApplySceneEditCommand(Scene& scene, IEditCommand& command, EditSide side, SceneEditEffect& effect);

}  // namespace BECore
