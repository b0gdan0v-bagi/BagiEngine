#include "BoardZones.h"

#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <cmath>

namespace BECore {

    namespace {

        /// The turn of @p rotation as 2D sees it, the heading of the turned X axis, in radians clockwise on the screen
        float HeadingOf(const Quat& rotation) {
            const float x = rotation.x;
            const float y = rotation.y;
            const float z = rotation.z;
            const float w = rotation.w;
            return std::atan2(2.0f * (x * y + z * w), w * w + x * x - y * y - z * z);
        }

        Vec2 PivotInBox(const RectComponent* rect) {
            if (rect == nullptr) {
                return {};
            }
            const Vec2 size = rect->GetSize();
            const Vec2 pivot = rect->GetPivot();
            return {pivot.x * size.x, pivot.y * size.y};
        }

        /// @p above carried through the transform of @p node, into @p zone; a node without one passes through
        void EnterNode(const SceneNode& node, const BoardZone& above, BoardZone& zone) {
            zone.toBoard = above.toBoard;
            zone.z = above.z;
            zone.depthScale = above.depthScale;
            const TransformComponent* const transform = node.FindTransform();
            if (transform == nullptr) {
                return;
            }
            const Vec2 pivot = PivotInBox(node.FindRect());
            zone.toBoard = above.toBoard * MakeBoxMap(transform->GetPosition2D(), transform->GetRotationDegrees(), pivot) * Affine2D::ScaleAbout(pivot, transform->GetScale2D());
            zone.z = above.z + above.depthScale * transform->GetPosition().z;
            zone.depthScale = above.depthScale * transform->GetScale().z;
        }

        void CollectBelow(const SceneNode& node, const BoardZone& above, Vector<BoardZone>& zones) {
            ItemZoneComponent* layout = nullptr;
            for (const auto& component : node.GetComponents()) {
                if (component->Is<ItemBoardComponent>()) {
                    return;
                }
                // Not Is<>(), which asks for the exact type: a layout is any class derived from the base
                if (auto* const zoneComponent = dynamic_cast<ItemZoneComponent*>(component.Get()); zoneComponent != nullptr && layout == nullptr) {
                    layout = zoneComponent;
                }
            }
            BoardZone frame;
            EnterNode(node, above, frame);
            if (layout != nullptr) {
                BoardZone& zone = zones.emplace_back(frame);
                zone.layout = IntrusivePtr<ItemZoneComponent>(layout);
                zone.name = node.GetName();
                zone.layoutVersion = layout->GetLayoutVersion();
                const RectComponent* const rect = node.FindRect();
                zone.area = rect != nullptr ? rect->GetSize() : Vec2{};
            }
            for (const auto& child : node.GetChildren()) {
                CollectBelow(*child, frame, zones);
            }
        }

    }  // namespace

    bool BoardZone::IsSameAs(const BoardZone& other) const {
        return layout == other.layout && name == other.name && layoutVersion == other.layoutVersion && area == other.area && toBoard.axisX == other.toBoard.axisX &&
               toBoard.axisY == other.toBoard.axisY && toBoard.origin == other.toBoard.origin && z == other.z && depthScale == other.depthScale;
    }

    void CollectBoardZones(const SceneNode& boardNode, const FlatSet<uint64_t>& itemNodes, Vector<BoardZone>& zones) {
        zones.clear();
        const BoardZone board;
        for (const auto& child : boardNode.GetChildren()) {
            if (itemNodes.find(child->GetRuntimeId()) == itemNodes.end()) {
                CollectBelow(*child, board, zones);
            }
        }
    }

    ItemPlacement PlaceInBoard(const BoardZone& zone, const ItemPlacement& slot, int32_t order) {
        const Vec2 centre = zone.toBoard.TransformPoint({slot.position.x, slot.position.y});
        ItemPlacement placement = slot;
        placement.position = {centre.x, centre.y, zone.z + zone.depthScale * slot.position.z};
        placement.scale.z = zone.depthScale * slot.scale.z;
        placement.order = order;
        // A zone that is only moved leaves the turn and the scale of the slot as the layout said them
        if (zone.toBoard.IsTranslation()) {
            return placement;
        }
        const Affine2D map = zone.toBoard * Affine2D::RotationAbout({}, HeadingOf(slot.rotation)) * Affine2D::Scale({slot.scale.x, slot.scale.y});
        if (const Optional<Affine2D::Parts> parts = map.Decompose()) {
            placement.rotation = Quat::FromAxisAngle({0.0f, 0.0f, 1.0f}, parts->radians);
            placement.scale.x = parts->scale.x;
            placement.scale.y = parts->scale.y;
        } else {
            placement.scale.x = 0.0f;
            placement.scale.y = 0.0f;
        }
        return placement;
    }

    void WriteItemRoot(SceneNode& root, const ItemPlacement& placement) {
        TransformComponent* const transform = root.FindTransform();
        if (transform == nullptr) {
            return;
        }
        const RectComponent* const rect = root.FindRect();
        const Vec2 size = rect != nullptr ? rect->GetSize() : Vec2{};
        const Vec2 pivot = PivotInBox(rect);
        // From the pivot, about which the box is turned and scaled, to the centre of the box
        const Vec2 arm{(size.x * 0.5f - pivot.x) * placement.scale.x, (size.y * 0.5f - pivot.y) * placement.scale.y};
        const float heading = HeadingOf(placement.rotation);
        const Vec2 turned = heading == 0.0f ? arm : Affine2D::RotationAbout({}, heading).TransformDirection(arm);
        transform->SetPosition({placement.position.x - pivot.x - turned.x, placement.position.y - pivot.y - turned.y, placement.position.z});
        transform->SetRotation(placement.rotation);
        transform->SetScale(placement.scale);
    }

}  // namespace BECore
