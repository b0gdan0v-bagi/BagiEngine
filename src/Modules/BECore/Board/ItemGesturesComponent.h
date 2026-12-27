#pragma once

#include <BECore/Board/BoardHit.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/ItemGesture.h>
#include <BECore/Math/Vec2.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/PointerTargetComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /**
     * @brief Turns taps, drags and hovers on the board of its node into events and actions, by the `rules` of a file
     *
     * The whole board is one pointer target at the place of its node in the draw order, so a target authored below that node is asked before it. Its
     * shape is what the board's hit test (IBoardHitTest) finds that some rule covers: a point no rule covers is not its own and goes to what is
     * below. A node without a board takes nothing. For each gesture the first rule of its kind whose `from` fits counts.
     *
     * The left button and a finger press; while one pointer presses, another takes nothing.
     *
     * - **Tap:** a release on what was pressed, an empty slot or area too, the pointer never farther than `dragThreshold` from the press. Reported as
     *   `tapped`.
     * - **Drag:** past the threshold the item pressed is grabbed (ItemBoardComponent::GrabItem()) and follows, reported as `lifted`. The release
     *   looks for the topmost answer in a zone of the rule's `to`, the item itself aside: `dropped` is reported with the item still held, so a
     *   listener that publishes its new slot at once moves it from where it was dropped, and then it is let go. Without such a target, with a grab
     *   the board refuses and with a view that took the item away it is `cancelled`.
     * - **Hover:** the item under a pointer that is no finger is marked with the rule's `state`, and unmarked when the pointer leaves it or a drag
     *   begins.
     *
     * After `tapped` and `dropped` the action of the rule is emitted as InputEvents::ActionEvent, too. A listener of any of these may publish a view,
     * remove the board or switch the scene.
     *
     * What is under way is cancelled, its marks and its grab undone, when the component falls asleep, its rules are written or UIInput holds its
     * press no longer at an update of the scene (the draw order moved).
     *
     * **A limit:** a component removed from a node that stays leaves what it had begun; remove the node.
     */
    class ItemGesturesComponent : public PointerTargetComponent {
        BE_CLASS(ItemGesturesComponent, ICON = mouse - pointer - click, CATEGORY = logic)
    public:
        static constexpr float kDefaultDragThreshold = 8.0f;

        ItemGesturesComponent() = default;
        ~ItemGesturesComponent() override = default;

        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }

    protected:
        void OnTargetAttached() override;
        void OnTargetEnabledChanged() override;
        [[nodiscard]] bool ContainsScenePoint(float sceneX, float sceneY) const override;
        bool OnPointerPress(const PointerEvent& event) override;
        void OnPointerDrag(const PointerEvent& event) override;
        void OnPointerRelease(const PointerEvent& event) override;
        bool OnPointerMove(const PointerEvent& event) override;
        void OnPointerExit(const PointerEvent& event) override;

    private:
        /// A press this target holds, a drag once it is `dragging`
        struct Press {
            IntrusivePtr<ItemBoardComponent> board;
            BoardHit hit;  // what was pressed
            Vec2 start;    // in scene units
            uint32_t which = 0;
            Optional<PoolString> tapAction;  // set when a tap rule covers what was pressed
            Optional<size_t> dragRule;       // in _rules, of the drag rule that covers it
            PoolString dragAction;           // of that rule, kept for a cancel that a write of the rules brings
            bool passed = false;             // the pointer went past the threshold
            bool dragging = false;           // the item is grabbed
        };

        /// The mark a hover has put on an item
        struct Hover {
            IntrusivePtr<ItemBoardComponent> board;
            uint32_t key = 0;
            PoolString state;
            uint32_t which = 0;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        [[nodiscard]] IntrusivePtr<ItemBoardComponent> FindBoard() const;
        /// The position in _rules of the first rule of @p gesture that covers @p hit
        [[nodiscard]] Optional<size_t> FindRule(ItemGestureKind gesture, const BoardHit& hit) const;
        /// True where a tap or a drag may start
        [[nodiscard]] bool TakesPress(const BoardHit& hit) const;
        [[nodiscard]] bool IsPastThreshold(Vec2 point) const;
        /// True when the press cannot go on: the scene was switched, the node taken out of it or the dragged item taken by a view
        [[nodiscard]] bool IsPressOutdated() const;

        void BeginDrag(Vec2 point);
        void Carry(Vec2 point) const;
        void Tap(Vec2 point);
        void Drop(Vec2 point);
        void HoverAt(Vec2 point, uint32_t which);
        void Unhover();
        /// Ends the press; a drag is let go and reported as cancelled, after which a listener may have destroyed the component
        void CancelPress();
        void RegisterActions() const;

        BE_REFLECT_FIELD Vector<ItemGestureRule> _rules;
        BE_REFLECT_FIELD float _dragThreshold = kDefaultDragThreshold;  // in scene units
        BE_EVENT_FIELD ObjectEvent<ItemGesture> _tapped;
        BE_EVENT_FIELD ObjectEvent<ItemGesture> _lifted;
        BE_EVENT_FIELD ObjectEvent<ItemGesture> _dropped;
        BE_EVENT_FIELD ObjectEvent<ItemGesture> _cancelled;

        Optional<Press> _press;
        Optional<Hover> _hover;
    };

}  // namespace BECore
