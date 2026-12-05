#include "BoardControl.h"

#include <BECore/Board/BoardControlAnswers.h>
#include <BECore/Board/BoardSlots.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>
#include <Generated/BoardControlAnswers.gen.hpp>

namespace BECore {

    namespace {

        BoardZoneAnswer DescribeZone(const BoardZone& zone, const Optional<BoardSpace>& space) {
            BoardZoneAnswer answer;
            answer.name = zone.name;
            if (const SceneNode* const node = zone.layout->TryGetNode()) {
                AppendSceneNodePath(answer.node, *node);
            }
            if (const Optional<BoardQuad> area = FindZoneArea(zone); area && space) {
                const Rect bounds = NodeBox(area->size, {}, space->toScene * area->boxToBoard).GetBounds();
                BoardRectAnswer& rect = answer.bounds.emplace();
                rect.height = bounds.h;
                rect.width = bounds.w;
                rect.x = bounds.x;
                rect.y = bounds.y;
            }
            return answer;
        }

        BoardItemAnswer DescribeItem(const BoardItemShown& shown) {
            BoardItemAnswer answer;
            answer.key = shown.key;
            answer.zone = shown.zone;
            answer.index = shown.index;
            answer.face = shown.face;
            answer.states.assign(shown.viewStates.begin(), shown.viewStates.end());
            answer.marks.assign(shown.marks.begin(), shown.marks.end());
            answer.moving = shown.moving;
            answer.grabbed = shown.grabbed;
            answer.visible = shown.node->IsVisibleInTree();
            if (const Optional<NodeBox> box = FindNodeBox(*shown.node)) {
                const Rect bounds = box->GetBounds();
                answer.centre.x = bounds.x + bounds.w * 0.5f;
                answer.centre.y = bounds.y + bounds.h * 0.5f;
                answer.size.height = bounds.h;
                answer.size.width = bounds.w;
            }
            return answer;
        }

        BoardAnswer DescribeBoard(const SceneNode& node, const ItemBoardComponent& board) {
            BoardAnswer answer;
            AppendSceneNodePath(answer.node, node);
            answer.enabled = board.IsEnabled();
            answer.moving = board.IsMoving();
            Vector<BoardZone> zones;
            board.CollectZones(zones);
            const Optional<BoardSpace> space = FindBoardSpace(node);
            answer.zones.reserve(zones.size());
            for (const BoardZone& zone : zones) {
                answer.zones.push_back(DescribeZone(zone, space));
            }
            answer.items.reserve(board.GetItemCount());
            board.VisitShownItems([&answer](const BoardItemShown& shown) {
                // The first zone of a name is the one its items stand in
                const auto zone = eastl::find_if(answer.zones.begin(), answer.zones.end(), [&shown](const BoardZoneAnswer& candidate) { return candidate.name == shown.zone; });
                if (zone != answer.zones.end()) {
                    ++zone->items;
                }
                answer.items.push_back(DescribeItem(shown));
            });
            return answer;
        }

        void CollectBoards(const SceneNode& node, BoardStateAnswer& answer) {
            for (const auto& component : node.GetComponents()) {
                if (const ItemBoardComponent* const board = component->Cast<ItemBoardComponent>()) {
                    answer.boards.push_back(DescribeBoard(node, *board));
                }
            }
            for (const auto& child : node.GetChildren()) {
                CollectBoards(*child, answer);
            }
        }

        void HandleState(ControlCall& call) {
            BoardStateAnswer answer;
            const SceneManager* const scenes = CoreManager::FindSceneManager();
            if (Scene* const scene = scenes != nullptr ? scenes->GetActiveScene() : nullptr) {
                CollectBoards(scene->GetRootNode(), answer);
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterBoardControl(ControlService& service) {
        service.RegisterHandler("board_state", HandleState);
        service.DescribeMethod("board_state", {"What every ItemBoardComponent of the active scene shows: its zones and its items, each with its place in scene units (for click_at with space 'scene')",
                                               {},
                                               /*quiet=*/true});
    }

}  // namespace BECore
