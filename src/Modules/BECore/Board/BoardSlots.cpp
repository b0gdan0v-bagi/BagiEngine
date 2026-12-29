#include "BoardSlots.h"

#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/ItemZoneComponent.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        void AppendQuad(const BoardQuad& quad, const BoardSpace& space, BoardOutlineKind kind, Vector<BoardOutlineQuad>& quads) {
            const Affine2D boxToScene = space.toScene * quad.boxToBoard;
            quads.push_back(
                {.corners = {boxToScene.TransformPoint({}), boxToScene.TransformPoint({quad.size.x, 0.0f}), boxToScene.TransformPoint(quad.size), boxToScene.TransformPoint({0.0f, quad.size.y})},
                 .kind = kind});
        }

        void AppendZoneOutline(const BoardZone& zone, const BoardSpace& space, Vec2 itemSize, Vector<BoardOutlineQuad>& quads) {
            if (const Optional<BoardQuad> area = FindZoneArea(zone)) {
                AppendQuad(*area, space, BoardOutlineKind::Area, quads);
            }
            const Optional<Vec2> size = ResolveSlotItemSize(*zone.layout, itemSize);
            if (!size) {
                return;
            }
            const int32_t preview = zone.layout->GetPreviewCount();
            const int32_t slots = preview > 0 ? preview : CountZoneSlots(zone, 0, *size);
            for (int32_t index = 0; index < slots; ++index) {
                AppendQuad(MakeBoardQuad(PlaceSlotInBoard(zone, preview, index, *size), *size), space, index == 0 ? BoardOutlineKind::FirstSlot : BoardOutlineKind::Slot, quads);
            }
        }

    }  // namespace

    bool BoardQuad::Contains(Vec2 boardPoint) const {
        const Optional<Affine2D> toBox = boxToBoard.Inverse();
        if (!toBox || !IsFiniteAndPositive(size.x) || !IsFiniteAndPositive(size.y)) {
            return false;
        }
        const Vec2 point = toBox->TransformPoint(boardPoint);
        return point.x >= 0.0f && point.x <= size.x && point.y >= 0.0f && point.y <= size.y;
    }

    BoardQuad MakeBoardQuad(const ItemPlacement& placement, Vec2 size) {
        const Affine2D box = Affine2D::Translation({placement.position.x, placement.position.y}) * Affine2D::RotationAbout({}, HeadingOf(placement.rotation)) *
                             Affine2D::Scale({placement.scale.x, placement.scale.y}) * Affine2D::Translation(size * -0.5f);
        return {.size = size, .boxToBoard = box, .z = placement.position.z};
    }

    Optional<BoardQuad> FindZoneArea(const BoardZone& zone) {
        if (!IsFiniteAndPositive(zone.area.x) || !IsFiniteAndPositive(zone.area.y)) {
            return std::nullopt;
        }
        return BoardQuad{.size = zone.area, .boxToBoard = zone.toBoard, .z = zone.z};
    }

    int32_t SlotsUpTo(int32_t index) {
        return eastl::clamp(index, 0, std::numeric_limits<int32_t>::max() - 1) + 1;
    }

    ItemPlacement PlaceSlotInBoard(const BoardZone& zone, int32_t itemCount, int32_t index, Vec2 itemSize) {
        const int32_t count = eastl::max(itemCount, SlotsUpTo(index));
        const ItemPlacement slot = zone.layout->PlaceSlot({.index = index, .count = count, .area = zone.area, .itemSize = itemSize});
        return PlaceInBoard(zone, slot, slot.order.value_or(index));
    }

    int32_t CountZoneSlots(const BoardZone& zone, int32_t itemCount, Vec2 itemSize) {
        return eastl::clamp(zone.layout->CountSlots({.count = itemCount, .area = zone.area, .itemSize = itemSize}), 0, kMaxZoneSlots);
    }

    Optional<Vec2> ResolveSlotItemSize(const ItemZoneComponent& layout, Vec2 itemSize) {
        const Vec2 slot = layout.GetSlotSize();
        const Vec2 size{IsFiniteAndPositive(itemSize.x) ? itemSize.x : slot.x, IsFiniteAndPositive(itemSize.y) ? itemSize.y : slot.y};
        if (!IsFiniteAndPositive(size.x) || !IsFiniteAndPositive(size.y)) {
            return std::nullopt;
        }
        return size;
    }

    Optional<Vec2> BoardSpace::Meet(const BoardRay& ray, float boardZ) const {
        if (ray.direction.z == 0.0f) {
            return std::nullopt;
        }
        const float along = (z + depthScale * boardZ - ray.origin.z) / ray.direction.z;
        // Negated, so that a value that is no number meets nothing
        if (!(along >= 0.0f)) {
            return std::nullopt;
        }
        return toBoard.TransformPoint({ray.origin.x + ray.direction.x * along, ray.origin.y + ray.direction.y * along});
    }

    bool BoardSpace::IsUnder(const BoardRay& ray, const BoardQuad& quad) const {
        const Optional<Vec2> point = Meet(ray, quad.z);
        return point && quad.Contains(*point);
    }

    Optional<BoardSpace> FindBoardSpace(const SceneNode& boardNode) {
        BoardSpace space;
        bool placed = false;
        for (const SceneNode* node = &boardNode; node != nullptr; node = node->GetParent()) {
            const TransformComponent* const transform = node->FindTransform();
            if (transform == nullptr) {
                continue;
            }
            if (!placed) {
                space.toScene = transform->GetWorld2D();
                placed = true;
            }
            // The heights as the zones compose them (BoardZones.h)
            space.z = transform->GetPosition().z + transform->GetScale().z * space.z;
            space.depthScale *= transform->GetScale().z;
        }
        const Optional<Affine2D> toBoard = space.toScene.Inverse();
        if (!toBoard) {
            return std::nullopt;
        }
        space.toBoard = *toBoard;
        return space;
    }

    void AppendBoardOutlines(const SceneNode& node, Vector<BoardZone>& zones, Vector<BoardOutlineQuad>& quads) {
        IntrusivePtr<ItemBoardComponent> board = node.GetComponent<ItemBoardComponent>();
        const bool wholeBoard = board != nullptr;
        for (const SceneNode* above = node.GetParent(); above != nullptr && !board; above = above->GetParent()) {
            board = above->GetComponent<ItemBoardComponent>();
        }
        if (!board) {
            return;
        }
        const Optional<BoardSpace> space = FindBoardSpace(*board->TryGetNode());
        if (!space) {
            return;
        }
        board->CollectZones(zones);
        for (const BoardZone& zone : zones) {
            if (wholeBoard || zone.layout->TryGetNode() == &node) {
                AppendZoneOutline(zone, *space, board->FindItemSize(zone.name), quads);
            }
        }
        zones.clear();
    }

    bool BoardHitCandidate::IsAbove(const BoardHitCandidate& other) const {
        if (tier != other.tier) {
            return tier < other.tier;
        }
        if (major != other.major) {
            return major > other.major;
        }
        if (minor != other.minor) {
            return minor > other.minor;
        }
        return hit.index > other.hit.index;
    }

}  // namespace BECore
