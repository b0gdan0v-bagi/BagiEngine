#pragma once

#include <BECore/Animation/Easing.h>
#include <BECore/Board/ItemPlacement.h>
#include <BECore/Board/ItemStatesComponent.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

namespace BECore {

    /// What states write into one place of an instance: whether a node is visible, a number or a color that blends, or a value that switches
    CORE_ENUM(ItemStateTargetKind, uint8_t, Visibility, Number, Switch, Color)

    /// The view states of one prefab (ItemStatesComponent), resolved and checked against an instance as it was made
    class ItemStatePlan {
    public:
        /// Reads @p data against @p root; each override that cannot be applied is one LOG_ERROR naming @p prefab. The instance is left as it was
        ItemStatePlan(SceneNode& root, const ItemStatesComponent& data, PoolString prefab);

        [[nodiscard]] bool HasState(PoolString name) const;

    private:
        friend class ItemStateRun;

        /// One thing of an instance that states write, however many of them do
        struct Target {
            PoolString node;
            PoolString component;
            PoolString property;
            ItemStateTargetKind kind = ItemStateTargetKind::Visibility;
            PropertyPath path;              // of a number and a switch
            CompiledProperty<Color> color;  // of a color
            String field;                   // the field of the component the property is in
            bool visibleAtRest = true;      // of a visibility
        };

        struct Value {
            PropertyValue plain;  // of a visibility, a number and a switch
            Color color;
        };

        struct Change {
            uint32_t target = 0;
            Value to;
        };

        struct State {
            PoolString name;
            float duration = 0.0f;
            EaseType ease = EaseType::Linear;
            Vec3 offset;
            float scale = 1.0f;
            Vector<Change> changes;
        };

        void AddOverride(SceneNode& root, const ItemStateOverride& data, State& state, String& problem);
        [[nodiscard]] Optional<uint32_t> FindTarget(PoolString node, PoolString component, PoolString property) const;

        Vector<Target> _targets;
        Vector<State> _states;
    };

    /**
     * @brief How far one instance of a prefab is in each of its states, and what that writes into it
     *
     * Made when the instance is new, so that what it reads then is what Restore() gives back.
     */
    class ItemStateRun {
    public:
        /// @p plan outlives the run
        ItemStateRun(const ItemStatePlan& plan, SceneNode& root);

        /// The states to be in are those named in either list; one with no duration is reached or left at once
        void Want(Span<const PoolString> view, Span<const PoolString> marks);

        /// Ends every transition
        void Snap();

        /// Moves every transition on by @p seconds
        void Step(float seconds);

        /// True while no transition runs
        [[nodiscard]] bool IsSettled() const;

        /// Writes the properties whose value the states changed since the last write, each followed by OnPropertyWritten()
        void Write();

        /// Leaves every state at once and gives the instance the values it was made with
        void Restore();

        /// False when the states, or the list of hidden nodes, want @p node invisible
        [[nodiscard]] bool IsShown(const SceneNode& node) const;

        /// Calls @p visit with every node whose visibility the states have a say in
        template <typename TVisit>
        void ForEachVisibilityNode(TVisit&& visit) const {
            for (size_t i = 0; i < _bound.size(); ++i) {
                if (_plan->_targets[i].kind == ItemStateTargetKind::Visibility && _bound[i].node) {
                    visit(*_bound[i].node);
                }
            }
        }

        /// @p placement with the offsets and the scales of the states the instance is in
        [[nodiscard]] ItemPlacement ChangePlacement(ItemPlacement placement) const;

    private:
        static constexpr int32_t kAuthored = -1;

        /// A target as found in this instance
        struct Bound {
            IntrusivePtr<SceneNode> node;  // null when the instance has not got it
            IntrusivePtr<IComponent> component;
            ItemStatePlan::Value authored;
            double number = 0.0;        // of a number: what is written now
            Color color;                // of a color: what is written now
            int32_t state = kAuthored;  // of a number and a switch: whose value is written now; a number: kAuthored while it is the authored one
        };

        struct Progress {
            float at = 0.0f;  // 0 out of the state, 1 in it
            bool wanted = false;

            [[nodiscard]] float Goal() const {
                return wanted ? 1.0f : 0.0f;
            }
            [[nodiscard]] bool IsActive() const {
                return wanted || at > 0.0f;
            }
        };

        /// Write() of the target at @p index, a property
        void WriteValue(uint32_t index);

        const ItemStatePlan* _plan;
        Vector<Bound> _bound;        // by target of the plan
        Vector<Progress> _progress;  // by state of the plan
    };

}  // namespace BECore
