#pragma once

#include <BECore/Board/BoardHit.h>
#include <BECore/Board/BoardSlots.h>
#include <BECore/Board/BoardView.h>
#include <BECore/Board/BoardZones.h>
#include <BECore/Board/ItemFaceComponent.h>
#include <BECore/Board/ItemMoves.h>
#include <BECore/Board/ItemPlacement.h>
#include <BECore/Board/ItemPrefabPool.h>
#include <BECore/Board/ItemStateRun.h>
#include <BECore/Board/ItemStore.h>
#include <BECore/Math/Vec3.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

    /// One item as its board shows it, for who looks at a board from outside. It points into the board: read it before the board or its tree changes
    struct BoardItemShown {
        uint32_t key = 0;
        PoolString zone;
        int32_t index = 0;
        PoolString face;
        Span<const PoolString> viewStates;  ///< the states of its view
        Span<const PoolString> marks;       ///< those SetItemState() gave it
        const SceneNode* node = nullptr;    ///< the root of its instance, never null
        bool moving = false;
        bool grabbed = false;
    };

    /**
     * @brief A board of items, assembled from data: it shows the view a game publishes (Show()), each item as an instance of a node file standing where
     * the zone of the item says
     *
     * The zones are nodes with an ItemZoneComponent anywhere below the node of the board, found by the name of their node, the first in tree order. The
     * items are generated children of the board node, so no Save writes one and no copy holds one; the board owns the transform of the root of each and
     * its draw key: the board is a draw group, in which the items are drawn in the tree order of their zones and then in the order of their slots, over
     * what is authored below the board on the same layer. At every update of its scene it places the items of a zone that changed or moved against it,
     * and makes an item anew whose instance was taken away. A sleeping board hides its items.
     *
     * An item whose slot a view changes moves there as the first rule of `moves` for the two zones says, by the time of the scene's updates unless
     * SetMotionHeld() holds it, and is drawn on layers raised by `flightLayer` on the way. A change the scene makes (a zone dragged, resized or
     * written) is no move: it places a resting item at once and bends the way of a moving one. When a move lands, the member event `itemArrived`
     * (ItemArrival) is emitted, with the board consistent, so a listener may publish the next view.
     *
     * An item is in the view states its view and its marks (SetItemState()) name, as the ItemStatesComponent of its prefab says; a new instance is
     * in them without a transition.
     *
     * HitTest() says what is under a ray. It reads the zones as they are now and changes nothing of the board. An item is hit by the box of its root
     * both where its slot puts it and where its states show it, so one that a state lifts does not flicker under a pointer that rests; an item that
     * cannot be seen, one in flight and one that waits to leave are passed over, and one that is grabbed is hit where it is carried and rests on no
     * slot. A slot has the box its zone gives an item there, and a zone whose node is not visible in the tree has no slot and no area. A board that
     * sleeps or is in no scene has nothing under any ray.
     *
     * Until the first Show() a board may stand in a preview of the editor (SyncBoardPreviews()): items placed as those of a view, which no read of
     * the board answers for, no ray hits and no mark reaches. A preview ends at once, with no move and no report, at a Show() and at the first update
     * of the scene.
     *
     * **A limit:** a board component removed from a node that stays leaves its items there as they were; remove the node.
     *
     * Not to be called while the scene draws.
     */
    class ItemBoardComponent : public IComponent {
        BE_CLASS(ItemBoardComponent, ICON = layout - dashboard, CATEGORY = logic)
    public:
        ItemBoardComponent() = default;
        ~ItemBoardComponent() override = default;

        /**
         * @brief Makes the board show @p view, at once: a new key gets an instance, a known key keeps its own (a change of its prefab swaps it) and the
         * instance of a key that is gone returns to the pool
         *
         * A board that is in no scene yet keeps the view and shows it when it is attached. An item the board cannot show (key zero, a key twice, an
         * unknown zone, a prefab that cannot be used) is left out with one LOG_ERROR for each such problem.
         *
         * The moves of a view begin here, of a board that is in a scene and awake. An instance whose key is gone stays where it is in the draw order
         * until the moves this call began have landed; its key may be published again meanwhile, for another instance. Emits no event.
         */
        BE_FUNCTION void Show(const BoardView& view);

        /// Lands every move now and lets go of what waits for one: for a reset or a load
        BE_FUNCTION void FinishMoves();

        /// Multiplies the duration of every move and every transition of a state, the running ones included: a game's animation speed. Zero (also a negative or no number): none takes time
        BE_FUNCTION void SetDurationScale(float scale);

        BE_CPP_ONLY("tools and tests: reads the scale back") [[nodiscard]] float GetDurationScale() const {
            return _durationScale;
        }

        /**
         * @brief Holds the moves and the transitions of the states where they are, or lets them go on from there: an app's pause of the board alone, as
         * under a menu
         *
         * While held no time reaches them and the board asks for no frames. What is in the air still counts as moving (IsMoving()) and no landing is
         * reported.
         *
         * A view is applied as ever, and so is a mark of SetItemState(): what takes no time happens at once (a state with no duration, the switched
         * values and the visibility of a state that starts, a view under a duration scale of zero), a move that begins stands at its start, an item
         * sent elsewhere starts again from where it stands, and an instance whose key is gone stays visible while it waits for those moves. A change of
         * the scene places a resting item and bends the way of a standing one, which keeps its share of the way.
         *
         * A duration scale of zero lands what already runs at the first update after the hold. FinishMoves() and a board that falls asleep land the
         * moves all the same; neither ends the hold. A grab works as ever, and the way back of a released item stands at the drop point.
         */
        BE_FUNCTION void SetMotionHeld(bool held);

        BE_CPP_ONLY("tools and tests: reads the hold back") [[nodiscard]] bool IsMotionHeld() const {
            return _motionHeld;
        }

        /**
         * @brief Marks the item of @p key as being in the state @p name, or takes the mark away: what code knows and the view does not, such as where the
         * pointer is
         *
         * The item is in the states of its view and of its marks together. The marks last as long as the board shows the key; a key it does not show
         * takes none.
         */
        BE_FUNCTION void SetItemState(uint32_t key, PoolString name, bool marked);

        BE_CPP_ONLY("overloaded: BE_FUNCTION cannot name it") [[nodiscard]] bool IsMoving() const {
            return !_moving.empty();
        }

        /// True while the item of @p key is on its way
        BE_CPP_ONLY("overloaded: BE_FUNCTION cannot name it") [[nodiscard]] bool IsMoving(uint32_t key) const;

        /**
         * @brief Takes the item of @p key out of the hold of its slot, to be carried (CarryItem()) until it is let go (ReleaseItem()): what a drag does
         *
         * A grabbed item ends its move where it is, reporting no landing, and is drawn on layers raised by `flightLayer`. It keeps the place it was
         * carried to through a view that leaves it its zone and index, a swap of its prefab and every change of the zones. A view that gives it
         * another slot ends the grab and moves it from there as the rule of the two zones says. A key that is gone, a board that falls asleep and an
         * instance that is taken away end the grab too; FinishMoves() leaves it alone.
         *
         * @return false, with nothing taken, for a key that is not shown, an item that cannot be seen or is held already, and a board that sleeps or
         * is in no scene
         */
        BE_CPP_ONLY("engine: ItemGesturesComponent drags with it") bool GrabItem(uint32_t key);

        /// Puts the centre of the grabbed item of @p key @p sceneDelta, in scene space, from where it was grabbed; its turn and scale stay. Nothing for an item that is not held
        BE_CPP_ONLY("engine: ItemGesturesComponent drags with it") void CarryItem(uint32_t key, const Vec3& sceneDelta);

        /// Ends the grab of @p key: the item goes back to its slot as the rule of its zone to itself says, and that landing is reported; without such a rule it is there at once. Nothing for an item
        /// that is not held
        BE_CPP_ONLY("engine: ItemGesturesComponent drags with it") void ReleaseItem(uint32_t key);

        BE_CPP_ONLY("engine: ItemGesturesComponent") [[nodiscard]] bool IsGrabbed(uint32_t key) const;

        /// The node file of the items that name none; the items are made anew from it
        BE_CPP_ONLY("a script writes the field prefab") void SetPrefab(PoolString prefab);

        /// Replaces the loader of the node files (ItemPrefabPool::SetNodeLoader()); before the first item is made
        BE_CPP_ONLY("a call carries no NodeFileLoader") void UseNodeLoader(NodeFileLoader loader);

        /// The handle of the item of @p key, a default one while the board shows none
        BE_CPP_ONLY("a call carries no ItemHandle") [[nodiscard]] ItemHandle FindItem(uint32_t key) const;

        /// The root node of the item of @p key, null while the board shows none; valid until the board or its tree changes
        BE_FUNCTION [[nodiscard]] SceneNode* FindItemNode(uint32_t key) const;

        /// Where the item of @p key stands now in the box space the children of the board node are placed in, with its place in the draw order of its zone; what its states add is not in it
        BE_CPP_ONLY("a call carries no ItemPlacement") [[nodiscard]] Optional<ItemPlacement> FindPlacement(uint32_t key) const;

        /// The items of the keys that are shown; an instance that waits for a move to land is none
        BE_CPP_ONLY("a call carries no size_t") [[nodiscard]] size_t GetItemCount() const {
            return IsPreviewing() ? 0 : _byKey.size();
        }

        /// Calls @p visit for the item of every key that is shown, by ascending key; @p visit changes neither the board nor its tree
        BE_CPP_ONLY("a call carries no FunctionRef") void VisitShownItems(FunctionRef<void(const BoardItemShown&)> visit) const;

        /// Fills @p zones with the zones of the board as they are now (CollectBoardZones()); none for a board that is in no scene
        BE_CPP_ONLY("a call carries no BoardZone") void CollectZones(Vector<BoardZone>& zones) const;

        /**
         * @brief The topmost answer under @p ray that @p accept takes, empty without one: the items first, then the slots, then the areas of the zones
         *
         * Among the items the one drawn on top comes first; among slots and among areas the one of the later zone in tree order, and in one zone the
         * slot drawn on top. An answer that is refused lets the next one through, so what takes no gesture shields nothing. @p accept only looks:
         * it changes neither the board nor its tree and tests no ray.
         *
         * @p sizeAs: the key of the item whose size a slot takes in a zone that says no slot size and holds no item, as when that item is dragged
         * there; zero: such a zone has its area only
         */
        BE_CPP_ONLY("a call carries no FunctionRef") [[nodiscard]] Optional<BoardHit> HitTest(const BoardRay& ray, uint32_t sizeAs, FunctionRef<bool(const BoardHit&)> accept);

        /// The size of the box of the root of an item that stands in the zone @p zone, one of a preview included; zero without one
        BE_CPP_ONLY("engine: the drop slots of a board") [[nodiscard]] Vec2 FindItemSize(PoolString zone) const;

        /// What SyncBoardPreviews() does for one board: while @p editing, a board that was never shown a view stands in the preview its zones ask for; otherwise a preview ends
        BE_CPP_ONLY("engine: the preview of a board while scenes are edited") void SyncPreview(bool editing);

        /// The node of the zone in which the item of a preview with the root @p itemRoot stands; null for every other node
        BE_CPP_ONLY("engine: the preview of a board while scenes are edited") [[nodiscard]] SceneNode* FindPreviewZone(const SceneNode& itemRoot) const;

        /// True for the root of an instance the board made, one that waits in the pool included
        BE_CPP_ONLY("engine: the preview of a board while scenes are edited") [[nodiscard]] bool IsItemNode(const SceneNode& node) const;

        void OnAttached() override;
        void OnPropertyWritten(StringView field) override;
        bool WantsInspectorWrites() const override {
            return true;
        }
        bool HasOnDraw() const override {
            return false;
        }
        bool IsDrawGroup() const override {
            return true;
        }

    protected:
        void OnEnabledChanged() override;

    private:
        using FaceList = SmallVector<IntrusivePtr<ItemFaceComponent>, 1>;

        struct Item {
            uint32_t key = 0;
            PoolString prefab;
            IntrusivePtr<SceneNode> node;  // null only while Apply() swaps the prefab
            FaceList faces;                // of the instance, as it was made
            ItemPlacement placement;       // where it stands now
            ItemPlacement target;          // the slot it stands on or is bound for
            PoolString zone;               // of the slot
            int32_t index = 0;             // of the slot
            uint32_t zoneAt = 0;           // the position of the zone in _zones when it was last placed
            int32_t order = 0;             // in the draw order of the zone
            Optional<ItemMove> move;
            Optional<ItemPlacement> grabbedAt;  // set while code holds the item: where it stood when it was taken. There is no move then
            Optional<uint32_t> leftWith;        // set once the key is gone: the batch whose moves the instance waits for
            int32_t lift = 0;                   // what is added to the layers of the instance now
            PoolString face;                    // the one shown now
            SmallVector<PoolString, 2> viewStates;
            SmallVector<PoolString, 2> marks;
            ItemStateRun* states = nullptr;  // that of the instance, in _stateRuns; null when the prefab declares none
            bool isNewInstance = true;       // its states are not entered yet
            bool inTransition = false;       // listed in _blending
            bool isNew = true;               // not placed yet
        };

        /// An item of the view that has a zone, while the view is applied
        struct Entry {
            uint32_t key = 0;
            uint32_t viewIndex = 0;
            uint32_t zone = 0;  // the position in _zones, which is in tree order
            PoolString prefab;
            ItemHandle item;
            int32_t order = 0;
            bool leaving = false;  // of an item whose key is gone, in OrderItems()
        };

        /// A shown item as HitTest() counts the slots of its zone
        struct Standing {
            uint32_t zone = 0;  // the position in _hitZones
            int32_t index = 0;
            int32_t drawKey = 0;
            uint32_t key = 0;
            Vec2 size;
            bool resting = false;  // on its slot, not on its way to it
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// Adds to _hits the items under @p ray and lists in _standing those of the zones of _hitZones, by zone, slot and draw key
        void CollectItemHits(const BoardRay& ray, const BoardSpace& space);
        /// Adds to _hits the slots and the area under @p ray of the zone at @p zoneAt of _hitZones, whose items are @p items
        void CollectZoneHits(const BoardRay& ray, const BoardSpace& space, uint32_t zoneAt, Span<const Standing> items, Vec2 namedSize);

        /// True while the items are those of a preview: nobody showed the board a view, so a view it holds is made up
        [[nodiscard]] bool IsPreviewing() const {
            return !_published && !_view.items.empty();
        }

        /// Takes every item of a preview away at once; nothing without one
        void EndPreview();

        /// The node of the board while it is in the tree of a scene
        [[nodiscard]] SceneNode* TryGetBoardNode() const;

        /// True when a zone or an instance is no longer what the items were placed from
        [[nodiscard]] bool IsOutdated();

        /// Places the items anew when the scene changed what they were placed from
        void CatchUp();

        /**
         * @brief Makes the items what _view and the zones say; nothing while the board is in no scene
         *
         * @p published: the view is new, so a changed slot is a move. Otherwise the scene changed, which moves nothing
         */
        void Apply(bool published);
        void CollectEntries();
        void DropItems(const SceneNode& boardNode, bool mayWait);
        void AddItems(SceneNode& boardNode);
        void PlaceItems(bool published, bool mayMove);
        void OrderItems();

        /// Gives @p item an instance of @p prefab; false when the prefab cannot be used
        bool MakeInstance(PoolString prefab, SceneNode& boardNode, Item& item);
        /// Gives the instance of @p item back to the pool, as it was but for what it shows; one that was taken from under the board is only forgotten
        void ReleaseInstance(Item& item);
        void RemoveItem(ItemHandle handle);

        /// The slot of the zone at @p zoneAt of _zones in the board's space, its order filled in
        [[nodiscard]] ItemPlacement SlotInBoard(uint32_t zoneAt, int32_t index, Vec2 itemSize) const;
        /// Where a new item of @p shown comes from; empty when it just appears
        [[nodiscard]] Optional<ItemPlacement> SpawnPlace(const BoardViewItem& shown, Vec2 itemSize);
        void StartMove(ItemHandle handle, Item& item, PoolString from, PoolString to, const ItemPlacement& start);
        void StopMove(ItemHandle handle, Item& item);
        void StepMoves(float seconds);
        /// Puts @p item on its slot; the caller takes it out of _moving
        void Land(Item& item);
        /// Forgets every grab; the next Apply() puts the items on their slots
        void DropGrabs();
        void LandAll();
        void ReleaseLandedLeavers();
        void ReportArrivals();
        /// Asks the loop for the next frame while a move or a transition runs that is not held
        void AskForFrames() const;
        void SetLift(Item& item, int32_t lift) const;
        void ReportUnknownZone(PoolString zone, StringView consequence);

        void ShowFace(Item& item, PoolString face);
        /// Makes the nodes of the instance of @p item visible or not, as its face and its states say together
        void ShowNodes(const Item& item) const;
        [[nodiscard]] static bool IsNodeShown(const Item& item, const SceneNode& node);
        /// Writes the root transform of @p item: its placement and what its states add
        static void WriteRoot(const Item& item);

        /// The run of the states of the instance @p root, made when the instance is new
        [[nodiscard]] ItemStateRun* FindStateRun(PoolString prefab, SceneNode& root);
        /// Puts @p item into the states of its view and its marks; @p atOnce: with no transition
        void EnterStates(ItemHandle handle, Item& item, bool atOnce);
        void StepStates(float seconds);
        void ReportUnknownStates(const Item& item, Span<const PoolString> names);

        [[nodiscard]] const Item* FindShown(uint32_t key) const;

        BE_REFLECT_FIELD PoolString _prefab;
        BE_REFLECT_FIELD Vector<ItemMoveRule> _moves;  // the first that matches counts
        BE_REFLECT_FIELD int32_t _flightLayer = 1;     // added to the layers of an item in the air
        BE_EVENT_FIELD ObjectEvent<ItemArrival> _itemArrived;

        BoardView _view;          // the last one published, or that of a preview
        bool _published = false;  // Show() was called
        ItemPrefabPool _pool;
        ItemStore<Item> _items;
        FlatMap<uint32_t, ItemHandle> _byKey;
        FlatSet<uint64_t> _itemNodes;  // the runtime id of every instance the pool ever gave: what is no zone of the board
        Vector<BoardZone> _zones;      // what the items were placed from
        Vector<BoardZone> _scanned;    // scratch of IsOutdated()
        Vector<BoardZone> _hitZones;   // scratch of HitTest(), as are the next two
        Vector<Standing> _standing;
        Vector<BoardHitCandidate> _hits;
        Vector<Entry> _entries;         // scratch of Apply()
        Vector<int32_t> _slotCounts;    // scratch of PlaceItems(), by zone
        Vector<ItemHandle> _moving;     // the items with a move, in the order the moves began
        Vector<ItemHandle> _leaving;    // the items whose key is gone
        Vector<ItemArrival> _arrivals;  // landed and not yet reported
        uint32_t _batch = 0;            // of the last view published
        float _durationScale = 1.0f;
        bool _motionHeld = false;
        bool _reporting = false;
        ItemFaceIds _faceIds;
        HashMap<PoolString, UniquePtr<ItemStatePlan>> _statePlans;  // by prefab
        HashMap<uint64_t, UniquePtr<ItemStateRun>> _stateRuns;      // by the runtime id of the instance, kept while the pool keeps it
        Vector<ItemHandle> _blending;                               // the items with a transition of a state

        // What was reported, so that each problem is one line of the log
        bool _reportedZeroKey = false;
        FlatSet<uint32_t> _reportedKeys;
        HashSet<PoolString> _reportedZones;
        HashSet<PoolString> _rootlessPrefabs;  // no instance is made of these again
        HashSet<PoolString> _reportedStates;
    };

}  // namespace BECore
