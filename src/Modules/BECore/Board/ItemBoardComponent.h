#pragma once

#include <BECore/Board/BoardView.h>
#include <BECore/Board/BoardZones.h>
#include <BECore/Board/ItemFaceComponent.h>
#include <BECore/Board/ItemPlacement.h>
#include <BECore/Board/ItemPrefabPool.h>
#include <BECore/Board/ItemStore.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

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
         */
        BE_FUNCTION void Show(const BoardView& view);

        /// The node file of the items that name none; the items are made anew from it
        void SetPrefab(PoolString prefab);

        /// Replaces the loader of the node files (ItemPrefabPool::SetNodeLoader()); before the first item is made
        void UseNodeLoader(NodeFileLoader loader);

        /// The handle of the item of @p key, a default one while the board shows none
        [[nodiscard]] ItemHandle FindItem(uint32_t key) const;

        /// The root node of the item of @p key, null while the board shows none; valid until the board or its tree changes
        [[nodiscard]] SceneNode* FindItemNode(uint32_t key) const;

        /// Where the item of @p key stands in the box space the children of the board node are placed in, with its place in the draw order of its zone
        [[nodiscard]] Optional<ItemPlacement> FindPlacement(uint32_t key) const;

        [[nodiscard]] size_t GetItemCount() const {
            return _items.GetSize();
        }

        void OnAttached() override;
        void OnPropertyWritten(StringView field) override;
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
            PoolString prefab;
            IntrusivePtr<SceneNode> node;
            FaceList faces;  // of the instance, as it was made
            ItemPlacement placement;
        };

        /// An item of the view that has a zone, while the view is applied
        struct Entry {
            uint32_t key = 0;
            uint32_t viewIndex = 0;
            uint32_t zone = 0;  // the position in _zones, which is in tree order
            PoolString prefab;
            ItemHandle item;
            int32_t order = 0;
        };

        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);

        /// True when a zone or an instance is no longer what the items were placed from
        [[nodiscard]] bool IsOutdated();

        /// Makes the items what _view and the zones say; nothing while the board is in no scene
        void Apply();
        void CollectEntries();
        void DropItems(const SceneNode& boardNode);
        void AddItems(SceneNode& boardNode);
        void PlaceItems();
        void OrderItems();

        /// @return false when the root of the item is to be invisible for its face
        bool ShowFace(const Item& item, PoolString face);

        [[nodiscard]] const Item* FindShown(uint32_t key) const;

        BE_REFLECT_FIELD PoolString _prefab;

        BoardView _view;  // the last one published
        ItemPrefabPool _pool;
        ItemStore<Item> _items;
        FlatMap<uint32_t, ItemHandle> _byKey;
        FlatSet<uint64_t> _itemNodes;  // the runtime id of every instance the pool ever gave: what is no zone of the board
        Vector<BoardZone> _zones;      // what the items were placed from
        Vector<BoardZone> _scanned;    // scratch of IsOutdated()
        Vector<Entry> _entries;        // scratch of Apply()
        Vector<int32_t> _slotCounts;   // scratch of PlaceItems(), by zone
        ItemFaceIds _faceIds;

        // What was reported, so that each problem is one line of the log
        bool _reportedZeroKey = false;
        FlatSet<uint32_t> _reportedKeys;
        HashSet<PoolString> _reportedZones;
        HashSet<PoolString> _rootlessPrefabs;  // no instance is made of these again
    };

}  // namespace BECore
