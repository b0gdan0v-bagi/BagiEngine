#include "ItemBoardComponent.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Events/SceneEvents.h>
#include <Generated/BoardView.gen.hpp>
#include <Generated/ItemBoardComponent.gen.hpp>

namespace BECore {

    namespace {

        struct ItemBoardNames {
            static constexpr StringView prefabField = "prefab";
        };

        void CollectFaces(const SceneNode& node, auto& faces) {
            if (IntrusivePtr<ItemFaceComponent> face = node.GetComponent<ItemFaceComponent>()) {
                faces.push_back(eastl::move(face));
            }
            for (const auto& child : node.GetChildren()) {
                CollectFaces(*child, faces);
            }
        }

        /// The number of slots a zone has when @p index is the highest among its items
        int32_t SlotsUpTo(int32_t index) {
            return eastl::clamp(index, 0, std::numeric_limits<int32_t>::max() - 1) + 1;
        }

    }  // namespace

    void ItemBoardComponent::Show(const BoardView& view) {
        _view = view;
        Apply();
    }

    void ItemBoardComponent::SetPrefab(PoolString prefab) {
        if (prefab != _prefab) {
            _prefab = prefab;
            Apply();
        }
    }

    void ItemBoardComponent::UseNodeLoader(NodeFileLoader loader) {
        _pool.SetNodeLoader(eastl::move(loader));
    }

    ItemHandle ItemBoardComponent::FindItem(uint32_t key) const {
        const auto found = _byKey.find(key);
        return found != _byKey.end() ? found->second : ItemHandle{};
    }

    SceneNode* ItemBoardComponent::FindItemNode(uint32_t key) const {
        const Item* const item = FindShown(key);
        return item != nullptr ? item->node.Get() : nullptr;
    }

    Optional<ItemPlacement> ItemBoardComponent::FindPlacement(uint32_t key) const {
        const Item* const item = FindShown(key);
        if (item == nullptr) {
            return std::nullopt;
        }
        return item->placement;
    }

    const ItemBoardComponent::Item* ItemBoardComponent::FindShown(uint32_t key) const {
        const Item* const item = _items.Find(FindItem(key));
        // An instance somebody took from under the board is no item any more, though the next update is the first to make another
        return item != nullptr && TryGetNode() != nullptr && item->node->GetParent() == TryGetNode() ? item : nullptr;
    }

    void ItemBoardComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &ItemBoardComponent::OnUpdate>(this);
        Apply();
    }

    void ItemBoardComponent::OnPropertyWritten(StringView field) {
        if (field == ItemBoardNames::prefabField) {
            Apply();
        }
    }

    void ItemBoardComponent::OnEnabledChanged() {
        Apply();
    }

    void ItemBoardComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (IsOutdated()) {
            Apply();
        }
    }

    bool ItemBoardComponent::IsOutdated() {
        if (_view.items.empty() && _items.IsEmpty()) {
            return false;
        }
        const SceneNode& boardNode = GetNode();
        for (const Item& item : _items.GetRecords()) {
            if (item.node->GetParent() != &boardNode) {
                return true;
            }
        }
        CollectBoardZones(boardNode, _itemNodes, _scanned);
        const bool same = _scanned.size() == _zones.size() && eastl::equal(_scanned.begin(), _scanned.end(), _zones.begin(), [](const BoardZone& a, const BoardZone& b) { return a.IsSameAs(b); });
        _scanned.clear();
        return !same;
    }

    void ItemBoardComponent::Apply() {
        SceneNode* const boardNode = TryGetNode();
        if (boardNode == nullptr || boardNode->TryGetScene() == nullptr || (_view.items.empty() && _items.IsEmpty())) {
            return;
        }
        CollectBoardZones(*boardNode, _itemNodes, _zones);
        CollectEntries();
        // Before the new ones are made, so that an instance one key leaves serves another
        DropItems(*boardNode);
        AddItems(*boardNode);
        PlaceItems();
        OrderItems();
    }

    void ItemBoardComponent::CollectEntries() {
        const char* const boardName = GetNode().GetName().CStr();
        _entries.clear();
        for (uint32_t viewIndex = 0; viewIndex < _view.items.size(); ++viewIndex) {
            const BoardViewItem& shown = _view.items[viewIndex];
            if (shown.key == 0) {
                if (!_reportedZeroKey) {
                    _reportedZeroKey = true;
                    LOG_ERROR("Item board '{}': an item with key 0 (zone '{}') is left out", boardName, shown.zone.CStr());
                }
                continue;
            }
            const auto zone = eastl::find_if(_zones.begin(), _zones.end(), [&shown](const BoardZone& candidate) { return candidate.name == shown.zone; });
            if (zone == _zones.end()) {
                if (_reportedZones.find(shown.zone) == _reportedZones.end()) {
                    _reportedZones.insert(shown.zone);
                    LOG_ERROR("Item board '{}': no zone '{}', its items are left out", boardName, shown.zone.CStr());
                }
                continue;
            }
            const PoolString prefab = shown.prefab.Empty() ? _prefab : shown.prefab;
            _entries.push_back({.key = shown.key, .viewIndex = viewIndex, .zone = static_cast<uint32_t>(zone - _zones.begin()), .prefab = prefab});
        }
        eastl::sort(_entries.begin(), _entries.end(), [](const Entry& a, const Entry& b) { return a.key != b.key ? a.key < b.key : a.viewIndex < b.viewIndex; });
        // The first of a key in the view stays
        size_t kept = 0;
        for (const Entry& entry : _entries) {
            if (kept == 0 || _entries[kept - 1].key != entry.key) {
                _entries[kept++] = entry;
            } else if (_reportedKeys.find(entry.key) == _reportedKeys.end()) {
                _reportedKeys.insert(entry.key);
                LOG_ERROR("Item board '{}': key {} is in the view twice, the second item is left out", boardName, entry.key);
            }
        }
        _entries.resize(kept);
    }

    void ItemBoardComponent::DropItems(const SceneNode& boardNode) {
        // From the back, so that a removal moves nothing that is still to be looked at
        for (size_t end = _byKey.size(); end > 0; --end) {
            const auto byKey = _byKey.begin() + static_cast<ptrdiff_t>(end - 1);
            Item* const item = _items.Find(byKey->second);
            const auto entry = eastl::lower_bound(_entries.begin(), _entries.end(), byKey->first, [](const Entry& candidate, uint32_t key) { return candidate.key < key; });
            const bool present = item->node->GetParent() == &boardNode;
            if (present && entry != _entries.end() && entry->key == byKey->first && entry->prefab == item->prefab) {
                continue;
            }
            // One that was taken away is only forgotten: it is somebody else's now
            if (present) {
                _pool.Release(eastl::move(item->node));
            }
            _items.Remove(byKey->second);
            _byKey.erase(byKey);
        }
    }

    void ItemBoardComponent::AddItems(SceneNode& boardNode) {
        for (Entry& entry : _entries) {
            if (const auto found = _byKey.find(entry.key); found != _byKey.end()) {
                entry.item = found->second;
                continue;
            }
            if (_rootlessPrefabs.find(entry.prefab) != _rootlessPrefabs.end()) {
                continue;
            }
            IntrusivePtr<SceneNode> instance = _pool.Acquire(entry.prefab, boardNode);
            if (!instance) {
                continue;
            }
            _itemNodes.insert(instance->GetRuntimeId());
            if (instance->FindTransform() == nullptr) {
                LOG_ERROR("Item board '{}': the root of the item prefab '{}' has no TransformComponent, its items are left out", boardNode.GetName().CStr(), entry.prefab.CStr());
                _rootlessPrefabs.insert(entry.prefab);
                _pool.Release(eastl::move(instance));
                continue;
            }
            Item item{.prefab = entry.prefab, .node = eastl::move(instance)};
            CollectFaces(*item.node, item.faces);
            entry.item = _items.Add(eastl::move(item));
            _byKey.insert({entry.key, entry.item});
        }
    }

    void ItemBoardComponent::PlaceItems() {
        _slotCounts.assign(_zones.size(), 0);
        for (const Entry& entry : _entries) {
            if (_items.Find(entry.item) != nullptr) {
                _slotCounts[entry.zone] = eastl::max(_slotCounts[entry.zone], SlotsUpTo(_view.items[entry.viewIndex].index));
            }
        }
        for (Entry& entry : _entries) {
            Item* const item = _items.Find(entry.item);
            if (item == nullptr) {
                continue;
            }
            const BoardViewItem& shown = _view.items[entry.viewIndex];
            const BoardZone& zone = _zones[entry.zone];
            const bool rootShown = ShowFace(*item, shown.face);
            const RectComponent* const rect = item->node->FindRect();
            const ItemPlacement slot = zone.layout->PlaceSlot({.index = shown.index, .count = _slotCounts[entry.zone], .area = zone.area, .itemSize = rect != nullptr ? rect->GetSize() : Vec2{}});
            entry.order = slot.order.value_or(shown.index);
            item->placement = PlaceInBoard(zone, slot, entry.order);
            WriteItemRoot(*item->node, item->placement);
            item->node->SetVisible(IsEnabled() && rootShown);
        }
    }

    void ItemBoardComponent::OrderItems() {
        eastl::sort(_entries.begin(), _entries.end(), [](const Entry& a, const Entry& b) {
            if (a.zone != b.zone) {
                return a.zone < b.zone;
            }
            return a.order != b.order ? a.order < b.order : a.key < b.key;
        });
        // Above zero, the key of the authored nodes below the board
        int32_t drawKey = 0;
        for (const Entry& entry : _entries) {
            if (Item* const item = _items.Find(entry.item)) {
                item->node->SetDrawKey(++drawKey);
            }
        }
    }

    bool ItemBoardComponent::ShowFace(const Item& item, PoolString face) {
        bool rootShown = true;
        for (const auto& component : item.faces) {
            SceneNode* const node = component->TryGetNode();
            if (node == nullptr) {
                continue;
            }
            component->ShowFace(face, _faceIds);
            if (node == item.node.Get()) {
                rootShown = !face.Empty();
            } else {
                node->SetVisible(!face.Empty());
            }
        }
        return rootShown;
    }

}  // namespace BECore
