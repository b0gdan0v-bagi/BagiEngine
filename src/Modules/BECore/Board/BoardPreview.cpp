#include "BoardPreview.h"

#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/ItemZoneComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        template <typename T>
        bool Assign(T& field, T value) {
            if (field == value) {
                return false;
            }
            field = value;
            return true;
        }

        void SyncBelow(SceneNode& node, bool editing) {
            const IntrusivePtr<ItemBoardComponent> board = node.GetComponent<ItemBoardComponent>();
            if (board) {
                board->SyncPreview(editing);
            }
            for (const auto& child : node.GetChildren()) {
                // Not into the items: a prefab with a board that previews its own prefab would never end
                if (!board || !board->IsItemNode(*child)) {
                    SyncBelow(*child, editing);
                }
            }
        }

    }  // namespace

    void SyncBoardPreviews(Scene& scene, bool editing) {
        SyncBelow(scene.GetRootNode(), editing);
    }

    SceneNode* FindPreviewZoneNode(const SceneNode& node) {
        SceneNode* zone = nullptr;
        // The outermost one counts: the zone of an item that holds a board of its own is authored
        for (const SceneNode* below = &node; below->GetParent() != nullptr; below = below->GetParent()) {
            if (const IntrusivePtr<ItemBoardComponent> board = below->GetParent()->GetComponent<ItemBoardComponent>()) {
                if (SceneNode* const found = board->FindPreviewZone(*below)) {
                    zone = found;
                }
            }
        }
        return zone;
    }

    bool WriteBoardPreview(Span<const BoardZone> zones, BoardView& view) {
        bool changed = false;
        size_t count = 0;
        for (size_t zoneAt = 0; zoneAt < zones.size(); ++zoneAt) {
            const BoardZone& zone = zones[zoneAt];
            if (eastl::any_of(zones.begin(), zones.begin() + zoneAt, [&zone](const BoardZone& earlier) { return earlier.name == zone.name; })) {
                continue;
            }
            const uint32_t firstKey = static_cast<uint32_t>(zoneAt) * ItemZoneComponent::kMaxPreviewCount + 1;
            const int32_t wanted = zone.layout->GetPreviewCount();
            for (int32_t index = 0; index < wanted; ++index) {
                if (count == view.items.size()) {
                    view.items.push_back(BoardViewItem{});
                }
                BoardViewItem& item = view.items[count++];
                changed |= Assign(item.key, firstKey + static_cast<uint32_t>(index));
                changed |= Assign(item.zone, zone.name);
                changed |= Assign(item.index, index);
                changed |= Assign(item.face, zone.layout->GetPreviewFace());
                changed |= Assign(item.prefab, zone.layout->GetPreviewPrefab());
            }
        }
        if (count != view.items.size()) {
            view.items.resize(count);
            changed = true;
        }
        return changed;
    }

}  // namespace BECore
