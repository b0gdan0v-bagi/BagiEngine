#include "ItemBoardComponent.h"

#include <BECore/Board/BoardPreview.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Events/SceneEvents.h>
#include <Generated/BoardView.gen.hpp>
#include <Generated/ItemBoardComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        struct ItemBoardNames {
            static constexpr StringView prefabField = "prefab";
            static constexpr StringView flightLayerField = "flightLayer";
        };

        void CollectFaces(const SceneNode& node, auto& faces) {
            if (IntrusivePtr<ItemFaceComponent> face = node.GetComponent<ItemFaceComponent>()) {
                faces.push_back(eastl::move(face));
            }
            for (const auto& child : node.GetChildren()) {
                CollectFaces(*child, faces);
            }
        }

        Vec2 BoxSizeOf(const SceneNode& node) {
            const RectComponent* const rect = node.FindRect();
            return rect != nullptr ? rect->GetSize() : Vec2{};
        }

        /// True when an item standing on @p a stands on @p b, whatever their places in the draw order
        bool IsSamePlace(const ItemPlacement& a, const ItemPlacement& b) {
            return a.position == b.position && a.rotation == b.rotation && a.scale == b.scale;
        }

        /// Adds @p by to the layer of @p node and of every node below. It wraps around, so the opposite number takes it back whatever the layers are
        void ShiftLayers(SceneNode& node, uint32_t by) {
            node.SetLayer(static_cast<int32_t>(static_cast<uint32_t>(node.GetLayer()) + by));
            for (const auto& child : node.GetChildren()) {
                ShiftLayers(*child, by);
            }
        }

    }  // namespace

    void ItemBoardComponent::Show(const BoardView& view) {
        EndPreview();
        _published = true;
        // What the scene changed since the board last looked is no move of this view
        CatchUp();
        _view = view;
        Apply(true);
    }

    void ItemBoardComponent::FinishMoves() {
        CatchUp();
        LandAll();
        ReleaseLandedLeavers();
        ReportArrivals();
    }

    void ItemBoardComponent::SetDurationScale(float scale) {
        _durationScale = std::isfinite(scale) && scale > 0.0f ? scale : 0.0f;
    }

    void ItemBoardComponent::SetMotionHeld(bool held) {
        _motionHeld = held;
        // The loop may be asleep, and without a frame no update would come to move anything
        AskForFrames();
    }

    void ItemBoardComponent::SetItemState(uint32_t key, PoolString name, bool marked) {
        if (FindShown(key) == nullptr) {
            return;
        }
        const ItemHandle handle = FindItem(key);
        Item& item = *_items.Find(handle);
        const auto mark = eastl::find(item.marks.begin(), item.marks.end(), name);
        if (marked == (mark != item.marks.end())) {
            return;
        }
        if (marked) {
            item.marks.push_back(name);
            ReportUnknownStates(item, {&name, 1});
        } else {
            item.marks.erase(mark);
        }
        EnterStates(handle, item, !IsEnabled() || _durationScale <= 0.0f);
        WriteRoot(item);
        ShowNodes(item);
        AskForFrames();
    }

    bool ItemBoardComponent::IsMoving(uint32_t key) const {
        const Item* const item = FindShown(key);
        return item != nullptr && item->move.has_value();
    }

    bool ItemBoardComponent::GrabItem(uint32_t key) {
        CatchUp();
        const Item* const shown = FindShown(key);
        if (shown == nullptr || shown->grabbedAt || !IsEnabled() || TryGetBoardNode() == nullptr || !shown->node->IsVisibleInTree()) {
            return false;
        }
        const ItemHandle handle = FindItem(key);
        Item& item = *_items.Find(handle);
        StopMove(handle, item);
        item.grabbedAt = item.placement;
        SetLift(item, _flightLayer);
        // The move that ended here may have been the last one something waited for
        ReleaseLandedLeavers();
        return true;
    }

    void ItemBoardComponent::CarryItem(uint32_t key, const Vec3& sceneDelta) {
        const SceneNode* const boardNode = TryGetBoardNode();
        if (boardNode == nullptr || !IsGrabbed(key)) {
            return;
        }
        const Optional<BoardSpace> space = FindBoardSpace(*boardNode);
        if (!space) {
            return;
        }
        Item& item = *_items.Find(FindItem(key));
        const Vec2 across = space->toBoard.TransformDirection({sceneDelta.x, sceneDelta.y});
        const float up = space->depthScale != 0.0f ? sceneDelta.z / space->depthScale : 0.0f;
        item.placement.position = item.grabbedAt->position + Vec3{across.x, across.y, up};
        WriteRoot(item);
    }

    void ItemBoardComponent::ReleaseItem(uint32_t key) {
        CatchUp();
        if (!IsGrabbed(key)) {
            return;
        }
        const ItemHandle handle = FindItem(key);
        Item& item = *_items.Find(handle);
        item.grabbedAt.reset();
        if (_durationScale > 0.0f) {
            // A batch of its own: what the last view left behind does not wait for this move
            ++_batch;
            StartMove(handle, item, item.zone, item.zone, item.placement);
        }
        if (!item.move) {
            item.placement = item.target;
        }
        SetLift(item, item.move ? _flightLayer : 0);
        WriteRoot(item);
        AskForFrames();
    }

    bool ItemBoardComponent::IsGrabbed(uint32_t key) const {
        const Item* const item = FindShown(key);
        return item != nullptr && item->grabbedAt.has_value();
    }

    void ItemBoardComponent::SetPrefab(PoolString prefab) {
        if (prefab != _prefab) {
            _prefab = prefab;
            Apply(false);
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

    void ItemBoardComponent::VisitShownItems(FunctionRef<void(const BoardItemShown&)> visit) const {
        for (const auto& [key, handle] : _byKey) {
            const Item* const item = FindShown(key);
            if (item == nullptr) {
                continue;
            }
            visit({.key = key,
                   .zone = item->zone,
                   .index = item->index,
                   .face = item->face,
                   .viewStates = {item->viewStates.data(), item->viewStates.size()},
                   .marks = {item->marks.data(), item->marks.size()},
                   .node = item->node.Get(),
                   .moving = item->move.has_value(),
                   .grabbed = item->grabbedAt.has_value()});
        }
    }

    void ItemBoardComponent::CollectZones(Vector<BoardZone>& zones) const {
        zones.clear();
        if (const SceneNode* const boardNode = TryGetBoardNode()) {
            CollectBoardZones(*boardNode, _itemNodes, zones);
        }
    }

    Optional<BoardHit> ItemBoardComponent::HitTest(const BoardRay& ray, uint32_t sizeAs, FunctionRef<bool(const BoardHit&)> accept) {
        const SceneNode* const boardNode = TryGetBoardNode();
        if (boardNode == nullptr || !IsEnabled() || IsPreviewing()) {
            return std::nullopt;
        }
        const Optional<BoardSpace> space = FindBoardSpace(*boardNode);
        if (!space) {
            return std::nullopt;
        }
        // Not _zones: those are what the items were placed from, and a board that shows nothing yet has slots to hit all the same
        CollectBoardZones(*boardNode, _itemNodes, _hitZones);
        _hits.clear();
        CollectItemHits(ray, *space);
        const Item* const named = FindShown(sizeAs);
        const Vec2 namedSize = named != nullptr ? BoxSizeOf(*named->node) : Vec2{};
        size_t first = 0;
        for (uint32_t zoneAt = 0; zoneAt < _hitZones.size(); ++zoneAt) {
            size_t end = first;
            while (end < _standing.size() && _standing[end].zone == zoneAt) {
                ++end;
            }
            CollectZoneHits(ray, *space, zoneAt, {_standing.data() + first, end - first}, namedSize);
            first = end;
        }
        _hitZones.clear();
        eastl::sort(_hits.begin(), _hits.end(), [](const BoardHitCandidate& a, const BoardHitCandidate& b) { return a.IsAbove(b); });
        for (const BoardHitCandidate& candidate : _hits) {
            if (accept(candidate.hit)) {
                return candidate.hit;
            }
        }
        return std::nullopt;
    }

    void ItemBoardComponent::CollectItemHits(const BoardRay& ray, const BoardSpace& space) {
        _standing.clear();
        for (const auto& [key, handle] : _byKey) {
            const Item* const item = FindShown(key);
            if (item == nullptr) {
                continue;
            }
            const Vec2 size = BoxSizeOf(*item->node);
            const bool resting = !item->move && !item->grabbedAt;
            const int32_t drawKey = item->node->GetDrawKey();
            const auto zone = eastl::find_if(_hitZones.begin(), _hitZones.end(), [item](const BoardZone& candidate) { return candidate.name == item->zone; });
            if (zone != _hitZones.end()) {
                _standing.push_back({.zone = static_cast<uint32_t>(zone - _hitZones.begin()), .index = item->index, .drawKey = drawKey, .key = key, .size = size, .resting = resting});
            }
            if (item->move || !item->node->IsVisibleInTree()) {
                continue;
            }
            const ItemPlacement shown = item->states != nullptr ? item->states->ChangePlacement(item->placement) : item->placement;
            if (space.IsUnder(ray, MakeBoardQuad(item->placement, size)) || space.IsUnder(ray, MakeBoardQuad(shown, size))) {
                _hits.push_back({.hit = {.key = key, .zone = item->zone, .index = item->index}, .tier = BoardHitTier::Item, .major = item->node->GetLayer(), .minor = drawKey});
            }
        }
        eastl::sort(_standing.begin(), _standing.end(), [](const Standing& a, const Standing& b) {
            if (a.zone != b.zone) {
                return a.zone < b.zone;
            }
            return a.index != b.index ? a.index < b.index : a.drawKey < b.drawKey;
        });
    }

    void ItemBoardComponent::CollectZoneHits(const BoardRay& ray, const BoardSpace& space, uint32_t zoneAt, Span<const Standing> items, Vec2 namedSize) {
        const BoardZone& zone = _hitZones[zoneAt];
        const SceneNode* const node = zone.layout->TryGetNode();
        if (node == nullptr || !node->IsVisibleInTree()) {
            return;
        }
        const int32_t major = static_cast<int32_t>(zoneAt);
        if (const Optional<BoardQuad> area = FindZoneArea(zone); area && space.IsUnder(ray, *area)) {
            _hits.push_back({.hit = {.zone = zone.name}, .tier = BoardHitTier::Area, .major = major});
        }
        const int32_t itemCount = items.empty() ? 0 : SlotsUpTo(items.back().index);
        const auto sized = eastl::find_if(items.begin(), items.end(), [&zone](const Standing& item) { return ResolveSlotItemSize(*zone.layout, item.size).has_value(); });
        const Vec2 freeSize = sized != items.end() ? sized->size : namedSize;
        const int32_t slots = CountZoneSlots(zone, itemCount, ResolveSlotItemSize(*zone.layout, freeSize).value_or(freeSize));
        const Standing* next = items.begin();
        for (int32_t index = 0; index < slots; ++index) {
            // The items are in the order of their slots, and on one slot the one drawn on top comes last
            const Standing* resting = nullptr;
            for (; next != items.end() && next->index <= index; ++next) {
                if (next->index == index && next->resting) {
                    resting = next;
                }
            }
            const Optional<Vec2> size = ResolveSlotItemSize(*zone.layout, resting != nullptr ? resting->size : freeSize);
            if (!size) {
                continue;
            }
            const ItemPlacement slot = PlaceSlotInBoard(zone, itemCount, index, *size);
            if (space.IsUnder(ray, MakeBoardQuad(slot, *size))) {
                const uint32_t key = resting != nullptr ? resting->key : 0;
                _hits.push_back({.hit = {.key = key, .zone = zone.name, .index = index}, .tier = BoardHitTier::Slot, .major = major, .minor = *slot.order});
            }
        }
    }

    Vec2 ItemBoardComponent::FindItemSize(PoolString zone) const {
        // By key, so that the answer does not move with the places of the records
        for (const auto& [key, handle] : _byKey) {
            const Item& item = *_items.Find(handle);
            if (item.zone == zone) {
                if (const Vec2 size = BoxSizeOf(*item.node); size != Vec2{}) {
                    return size;
                }
            }
        }
        return {};
    }

    void ItemBoardComponent::SyncPreview(bool editing) {
        if (_published) {
            return;
        }
        if (!editing) {
            EndPreview();
            return;
        }
        const SceneNode* const boardNode = TryGetBoardNode();
        if (boardNode == nullptr) {
            return;
        }
        _scanned.clear();
        if (IsEnabled()) {
            CollectBoardZones(*boardNode, _itemNodes, _scanned);
        }
        const bool changed = WriteBoardPreview({_scanned.data(), _scanned.size()}, _view);
        _scanned.clear();
        if (changed || IsOutdated()) {
            Apply(false);
        }
    }

    void ItemBoardComponent::EndPreview() {
        if (IsPreviewing()) {
            _view.items.clear();
            Apply(false);
        }
    }

    SceneNode* ItemBoardComponent::FindPreviewZone(const SceneNode& itemRoot) const {
        if (!IsPreviewing()) {
            return nullptr;
        }
        const Span<const Item> items = _items.GetRecords();
        const auto item = eastl::find_if(items.begin(), items.end(), [&itemRoot](const Item& candidate) { return candidate.node.Get() == &itemRoot; });
        if (item == items.end()) {
            return nullptr;
        }
        SceneNode* const zone = _zones[item->zoneAt].layout->TryGetNode();
        return zone != nullptr && zone->TryGetScene() != nullptr ? zone : nullptr;
    }

    bool ItemBoardComponent::IsItemNode(const SceneNode& node) const {
        return _itemNodes.find(node.GetRuntimeId()) != _itemNodes.end();
    }

    const ItemBoardComponent::Item* ItemBoardComponent::FindShown(uint32_t key) const {
        if (IsPreviewing()) {
            return nullptr;
        }
        const Item* const item = _items.Find(FindItem(key));
        // An instance somebody took from under the board is no item any more, though the next update is the first to make another
        return item != nullptr && item->node && TryGetNode() != nullptr && item->node->GetParent() == TryGetNode() ? item : nullptr;
    }

    SceneNode* ItemBoardComponent::TryGetBoardNode() const {
        SceneNode* const node = TryGetNode();
        return node != nullptr && node->TryGetScene() != nullptr ? node : nullptr;
    }

    void ItemBoardComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &ItemBoardComponent::OnUpdate>(this);
        Apply(false);
    }

    void ItemBoardComponent::OnPropertyWritten(StringView field) {
        if (field.empty() || field == ItemBoardNames::prefabField || field == ItemBoardNames::flightLayerField) {
            Apply(false);
        }
    }

    void ItemBoardComponent::OnEnabledChanged() {
        // A sleeping board gets no update to move anything in
        if (!IsEnabled()) {
            DropGrabs();
            LandAll();
        }
        Apply(false);
        ReportArrivals();
    }

    void ItemBoardComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& event) {
        // A scene that updates is not being edited
        EndPreview();
        CatchUp();
        if (!_motionHeld) {
            if (!_moving.empty()) {
                StepMoves(event.deltaTime);
                ReleaseLandedLeavers();
            }
            if (!_blending.empty()) {
                StepStates(event.deltaTime);
            }
            AskForFrames();
        }
        // Last: a listener may do anything with the board
        ReportArrivals();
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

    void ItemBoardComponent::CatchUp() {
        if (TryGetBoardNode() != nullptr && IsOutdated()) {
            Apply(false);
        }
    }

    void ItemBoardComponent::Apply(bool published) {
        SceneNode* const boardNode = TryGetBoardNode();
        if (boardNode == nullptr || (_view.items.empty() && _items.IsEmpty())) {
            return;
        }
        if (published) {
            ++_batch;
        }
        const bool mayMove = published && IsEnabled() && _durationScale > 0.0f && !_moves.empty();
        CollectBoardZones(*boardNode, _itemNodes, _zones);
        CollectEntries();
        // Before the new ones are made, so that an instance one key leaves serves another
        DropItems(*boardNode, mayMove);
        AddItems(*boardNode);
        PlaceItems(published, mayMove);
        ReleaseLandedLeavers();
        OrderItems();
        AskForFrames();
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
                ReportUnknownZone(shown.zone, "its items are left out");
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

    void ItemBoardComponent::ReportUnknownZone(PoolString zone, StringView consequence) {
        if (_reportedZones.find(zone) == _reportedZones.end()) {
            _reportedZones.insert(zone);
            LOG_ERROR("Item board '{}': no zone '{}', {}", GetNode().GetName().CStr(), zone.CStr(), consequence);
        }
    }

    void ItemBoardComponent::DropItems(const SceneNode& boardNode, bool mayWait) {
        // From the back, so that a removal moves nothing that is still to be looked at
        for (size_t end = _byKey.size(); end > 0; --end) {
            const auto byKey = _byKey.begin() + static_cast<ptrdiff_t>(end - 1);
            const ItemHandle handle = byKey->second;
            Item& item = *_items.Find(handle);
            const auto entry = eastl::lower_bound(_entries.begin(), _entries.end(), byKey->first, [](const Entry& candidate, uint32_t key) { return candidate.key < key; });
            const bool present = item.node->GetParent() == &boardNode;
            if (present && entry != _entries.end() && entry->key == byKey->first) {
                // The record stays, and with it the move of the item
                if (entry->prefab != item.prefab) {
                    ReleaseInstance(item);
                }
                continue;
            }
            _byKey.erase(byKey);
            item.grabbedAt.reset();
            if (present && mayWait) {
                item.leftWith = _batch;
                _leaving.push_back(handle);
            } else {
                RemoveItem(handle);
            }
        }
        // One that waits and was taken away is forgotten like any other
        for (size_t end = _leaving.size(); end > 0; --end) {
            const ItemHandle handle = _leaving[end - 1];
            if (_items.Find(handle)->node->GetParent() != &boardNode) {
                _leaving.erase(_leaving.begin() + static_cast<ptrdiff_t>(end - 1));
                RemoveItem(handle);
            }
        }
    }

    bool ItemBoardComponent::MakeInstance(PoolString prefab, SceneNode& boardNode, Item& item) {
        if (_rootlessPrefabs.find(prefab) != _rootlessPrefabs.end()) {
            return false;
        }
        IntrusivePtr<SceneNode> instance = _pool.Acquire(prefab, boardNode);
        if (!instance) {
            return false;
        }
        _itemNodes.insert(instance->GetRuntimeId());
        if (instance->FindTransform() == nullptr) {
            LOG_ERROR("Item board '{}': the root of the item prefab '{}' has no TransformComponent, its items are left out", boardNode.GetName().CStr(), prefab.CStr());
            _rootlessPrefabs.insert(prefab);
            _pool.Release(eastl::move(instance));
            return false;
        }
        item.prefab = prefab;
        item.node = eastl::move(instance);
        CollectFaces(*item.node, item.faces);
        item.states = FindStateRun(prefab, *item.node);
        item.isNewInstance = true;
        return true;
    }

    void ItemBoardComponent::ReleaseInstance(Item& item) {
        if (!item.node) {
            return;
        }
        SetLift(item, 0);
        if (item.states != nullptr) {
            item.states->Restore();
            item.states = nullptr;
        }
        // One that was taken away is somebody else's now
        if (item.node->GetParent() == TryGetNode()) {
            _pool.Release(eastl::move(item.node));
        } else {
            _stateRuns.erase(item.node->GetRuntimeId());
        }
        item.node.Reset();
        item.faces.clear();
    }

    void ItemBoardComponent::RemoveItem(ItemHandle handle) {
        Item& item = *_items.Find(handle);
        StopMove(handle, item);
        ReleaseInstance(item);
        _items.Remove(handle);
    }

    void ItemBoardComponent::AddItems(SceneNode& boardNode) {
        for (Entry& entry : _entries) {
            if (const auto found = _byKey.find(entry.key); found != _byKey.end()) {
                entry.item = found->second;
                Item& item = *_items.Find(entry.item);
                if (!item.node && !MakeInstance(entry.prefab, boardNode, item)) {
                    _byKey.erase(found);
                    RemoveItem(entry.item);
                }
                continue;
            }
            Item item{.key = entry.key};
            if (!MakeInstance(entry.prefab, boardNode, item)) {
                continue;
            }
            entry.item = _items.Add(eastl::move(item));
            _byKey.insert({entry.key, entry.item});
        }
    }

    ItemPlacement ItemBoardComponent::SlotInBoard(uint32_t zoneAt, int32_t index, Vec2 itemSize) const {
        return PlaceSlotInBoard(_zones[zoneAt], _slotCounts[zoneAt], index, itemSize);
    }

    Optional<ItemPlacement> ItemBoardComponent::SpawnPlace(const BoardViewItem& shown, Vec2 itemSize) {
        if (shown.from.Empty()) {
            return std::nullopt;
        }
        const auto zone = eastl::find_if(_zones.begin(), _zones.end(), [&shown](const BoardZone& candidate) { return candidate.name == shown.from; });
        if (zone == _zones.end()) {
            ReportUnknownZone(shown.from, "an item that comes from it appears on its slot");
            return std::nullopt;
        }
        return SlotInBoard(static_cast<uint32_t>(zone - _zones.begin()), shown.fromIndex, itemSize);
    }

    void ItemBoardComponent::PlaceItems(bool published, bool mayMove) {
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
            ShowFace(*item, shown.face);
            item->viewStates.assign(shown.states.begin(), shown.states.end());
            ReportUnknownStates(*item, {shown.states.data(), shown.states.size()});
            // Before the size is read, which a state may write
            EnterStates(entry.item, *item, item->isNewInstance || !IsEnabled() || _durationScale <= 0.0f);
            item->isNewInstance = false;
            const Vec2 itemSize = BoxSizeOf(*item->node);
            const ItemPlacement target = SlotInBoard(entry.zone, shown.index, itemSize);
            entry.order = *target.order;
            if (item->isNew) {
                if (const Optional<ItemPlacement> start = mayMove ? SpawnPlace(shown, itemSize) : std::nullopt) {
                    StartMove(entry.item, *item, shown.from, shown.zone, *start);
                }
            } else if (item->grabbedAt) {
                // By the slot and not by its place, which may shift as others come and go while the item is held
                if (published && (item->zone != shown.zone || item->index != shown.index)) {
                    item->grabbedAt.reset();
                    if (mayMove) {
                        StartMove(entry.item, *item, item->zone, shown.zone, item->placement);
                    }
                }
            } else if (published && !IsSamePlace(item->target, target)) {
                // Another slot: the way to the former one ends where the item is
                const ItemPlacement start = item->placement;
                StopMove(entry.item, *item);
                if (mayMove) {
                    StartMove(entry.item, *item, item->zone, shown.zone, start);
                }
            }
            item->isNew = false;
            item->target = target;
            item->zone = shown.zone;
            item->index = shown.index;
            item->zoneAt = entry.zone;
            item->order = entry.order;
            if (item->move) {
                item->placement = item->move->PlaceTowards(target);
            } else if (!item->grabbedAt) {
                item->placement = target;
            }
            SetLift(*item, item->move || item->grabbedAt ? _flightLayer : 0);
            WriteRoot(*item);
            ShowNodes(*item);
        }
    }

    void ItemBoardComponent::StartMove(ItemHandle handle, Item& item, PoolString from, PoolString to, const ItemPlacement& start) {
        item.move = PlanItemMove({_moves.data(), _moves.size()}, from, to, start);
        if (item.move) {
            item.move->batch = _batch;
            item.placement = start;
            _moving.push_back(handle);
        }
    }

    void ItemBoardComponent::StopMove(ItemHandle handle, Item& item) {
        if (item.move) {
            item.move.reset();
            _moving.erase(eastl::find(_moving.begin(), _moving.end(), handle));
        }
    }

    void ItemBoardComponent::StepMoves(float seconds) {
        size_t kept = 0;
        for (const ItemHandle handle : _moving) {
            Item& item = *_items.Find(handle);
            ItemMove& move = *item.move;
            move.elapsed = _durationScale > 0.0f ? move.elapsed + eastl::max(seconds, 0.0f) / _durationScale : move.duration;
            if (move.elapsed >= move.duration) {
                Land(item);
                continue;
            }
            item.placement = move.PlaceTowards(item.target);
            WriteRoot(item);
            _moving[kept++] = handle;
        }
        _moving.resize(kept);
    }

    void ItemBoardComponent::Land(Item& item) {
        item.move.reset();
        item.placement = item.target;
        SetLift(item, 0);
        WriteRoot(item);
        if (!item.leftWith) {
            _arrivals.push_back({.key = item.key, .zone = item.zone, .index = item.index});
        }
    }

    void ItemBoardComponent::DropGrabs() {
        for (Item& item : _items.GetRecords()) {
            item.grabbedAt.reset();
        }
    }

    void ItemBoardComponent::LandAll() {
        for (const ItemHandle handle : _moving) {
            Land(*_items.Find(handle));
        }
        _moving.clear();
    }

    void ItemBoardComponent::ReleaseLandedLeavers() {
        for (size_t end = _leaving.size(); end > 0; --end) {
            const ItemHandle handle = _leaving[end - 1];
            const uint32_t batch = *_items.Find(handle)->leftWith;
            const bool awaited = eastl::any_of(_moving.begin(), _moving.end(), [this, batch](ItemHandle moving) {
                const Item& item = *_items.Find(moving);
                return !item.leftWith && item.move->batch == batch;
            });
            if (!awaited) {
                _leaving.erase(_leaving.begin() + static_cast<ptrdiff_t>(end - 1));
                RemoveItem(handle);
            }
        }
    }

    void ItemBoardComponent::ReportArrivals() {
        // A listener that lands more moves adds to the list the outer call walks
        if (_reporting || _arrivals.empty()) {
            return;
        }
        // A listener may remove the board
        const IntrusivePtr<ItemBoardComponent> alive(this);
        _reporting = true;
        for (size_t i = 0; i < _arrivals.size(); ++i) {
            const ItemArrival arrival = _arrivals[i];
            _itemArrived.Emit(arrival);
        }
        _arrivals.clear();
        _reporting = false;
    }

    void ItemBoardComponent::AskForFrames() const {
        if (!_motionHeld && (!_moving.empty() || !_blending.empty())) {
            CoreManager::GetFrameDemand().Need(AnimationFrameClass::FiniteEffect);
        }
    }

    void ItemBoardComponent::SetLift(Item& item, int32_t lift) const {
        if (lift != item.lift) {
            ShiftLayers(*item.node, static_cast<uint32_t>(lift) - static_cast<uint32_t>(item.lift));
            item.lift = lift;
        }
    }

    void ItemBoardComponent::OrderItems() {
        // What waits to leave keeps its place, under an item that takes it
        for (const ItemHandle handle : _leaving) {
            const Item& item = *_items.Find(handle);
            _entries.push_back({.key = item.key, .zone = item.zoneAt, .item = handle, .order = item.order, .leaving = true});
        }
        eastl::sort(_entries.begin(), _entries.end(), [](const Entry& a, const Entry& b) {
            if (a.zone != b.zone) {
                return a.zone < b.zone;
            }
            if (a.order != b.order) {
                return a.order < b.order;
            }
            return a.leaving != b.leaving ? a.leaving : a.key < b.key;
        });
        // Above zero, the key of the authored nodes below the board
        int32_t drawKey = 0;
        for (const Entry& entry : _entries) {
            if (Item* const item = _items.Find(entry.item)) {
                item->node->SetDrawKey(++drawKey);
            }
        }
    }

    void ItemBoardComponent::ShowFace(Item& item, PoolString face) {
        item.face = face;
        for (const auto& component : item.faces) {
            if (component->TryGetNode() != nullptr) {
                component->ShowFace(face, _faceIds);
            }
        }
    }

    bool ItemBoardComponent::IsNodeShown(const Item& item, const SceneNode& node) {
        if (item.face.Empty() && eastl::any_of(item.faces.begin(), item.faces.end(), [&node](const auto& face) { return face->TryGetNode() == &node; })) {
            return false;
        }
        return item.states == nullptr || item.states->IsShown(node);
    }

    void ItemBoardComponent::ShowNodes(const Item& item) const {
        const auto show = [this, &item](SceneNode& node) {
            // The root sleeps with the board; each write holds all that has a say in the node, so that nothing is toggled
            node.SetVisible((&node != item.node.Get() || IsEnabled()) && IsNodeShown(item, node));
        };
        show(*item.node);
        for (const auto& face : item.faces) {
            if (SceneNode* const node = face->TryGetNode()) {
                show(*node);
            }
        }
        if (item.states != nullptr) {
            item.states->ForEachVisibilityNode(show);
        }
    }

    void ItemBoardComponent::WriteRoot(const Item& item) {
        WriteItemRoot(*item.node, item.states != nullptr ? item.states->ChangePlacement(item.placement) : item.placement);
    }

    ItemStateRun* ItemBoardComponent::FindStateRun(PoolString prefab, SceneNode& root) {
        if (const auto found = _stateRuns.find(root.GetRuntimeId()); found != _stateRuns.end()) {
            return found->second.get();
        }
        const IntrusivePtr<ItemStatesComponent> data = root.GetComponent<ItemStatesComponent>();
        if (!data) {
            return nullptr;
        }
        // An instance without a run is a new one, as its file made it: what the plan checks against and what the run gives back
        UniquePtr<ItemStatePlan>& plan = _statePlans[prefab];
        if (!plan) {
            plan = MakeUnique<ItemStatePlan>(root, *data, prefab);
        }
        UniquePtr<ItemStateRun>& run = _stateRuns[root.GetRuntimeId()];
        run = MakeUnique<ItemStateRun>(*plan, root);
        return run.get();
    }

    void ItemBoardComponent::EnterStates(ItemHandle handle, Item& item, bool atOnce) {
        if (item.states == nullptr) {
            return;
        }
        item.states->Want({item.viewStates.data(), item.viewStates.size()}, {item.marks.data(), item.marks.size()});
        if (atOnce) {
            item.states->Snap();
        }
        item.states->Write();
        if (!item.inTransition && !item.states->IsSettled()) {
            item.inTransition = true;
            _blending.push_back(handle);
        }
    }

    void ItemBoardComponent::StepStates(float seconds) {
        size_t kept = 0;
        for (const ItemHandle handle : _blending) {
            // A handle of a removed item names nothing
            Item* const item = _items.Find(handle);
            if (item == nullptr) {
                continue;
            }
            if (item->states != nullptr && !item->states->IsSettled()) {
                if (_durationScale > 0.0f) {
                    item->states->Step(seconds / _durationScale);
                } else {
                    item->states->Snap();
                }
                item->states->Write();
                WriteRoot(*item);
                ShowNodes(*item);
                if (!item->states->IsSettled()) {
                    _blending[kept++] = handle;
                    continue;
                }
            }
            item->inTransition = false;
        }
        _blending.resize(kept);
    }

    void ItemBoardComponent::ReportUnknownStates(const Item& item, Span<const PoolString> names) {
        for (const PoolString name : names) {
            const auto plan = _statePlans.find(item.prefab);
            if ((plan != _statePlans.end() && plan->second->HasState(name)) || _reportedStates.find(name) != _reportedStates.end()) {
                continue;
            }
            _reportedStates.insert(name);
            LOG_ERROR("Item board '{}': the item prefab '{}' has no state '{}'", GetNode().GetName().CStr(), item.prefab.CStr(), name.CStr());
        }
    }

}  // namespace BECore
