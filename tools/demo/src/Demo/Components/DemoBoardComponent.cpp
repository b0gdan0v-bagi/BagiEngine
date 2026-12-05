#include "DemoBoardComponent.h"

#include <BECore/Board/GridZoneComponent.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Demo/DemoNames.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/DemoBoardComponent.gen.hpp>

namespace BECore::Demo {

    namespace {

        CORE_ENUM(DemoBoardMove, uint8_t, Select, Discard, Draw, DiscardUnseen, Threaten, Capture, Flip, TurnRing)

        constexpr Array<DemoBoardMove, 8> kScript = {DemoBoardMove::Select,   DemoBoardMove::Discard, DemoBoardMove::Draw, DemoBoardMove::DiscardUnseen,
                                                     DemoBoardMove::Threaten, DemoBoardMove::Capture, DemoBoardMove::Flip, DemoBoardMove::TurnRing};

        constexpr int32_t kWallTiles = 12;
        constexpr int32_t kHandTiles = 5;
        constexpr int32_t kNearDiscards = 7;
        constexpr int32_t kFarDiscards = 4;
        constexpr int32_t kChips = 8;
        constexpr int32_t kSelectedTile = 2;  // of the hand

        // Squares, counted along the rows of the unflipped grid from its top left one
        constexpr int32_t kAttackerSquare = 9;
        constexpr int32_t kTargetSquare = 6;
        constexpr int32_t kGuardSquare = 13;
        constexpr int32_t kRearSquare = 2;

    }  // namespace

    void DemoBoardComponent::OnAttached() {
        Deal();
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DemoBoardComponent::OnUpdate>(this);
        SubscribeInScene<InputEvents::ActionEvent, &DemoBoardComponent::OnAction>(this);
    }

    void DemoBoardComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (!_published) {
            Publish();
        }
    }

    void DemoBoardComponent::OnAction(const InputEvents::ActionEvent& event) {
        if (event.action == DemoBoardNames::stepAction) {
            if (PlayNext()) {
                Publish();
            } else {
                StartOver();
            }
        } else if (event.action == DemoBoardNames::resetAction) {
            StartOver();
        }
    }

    void DemoBoardComponent::Deal() {
        _view.items.clear();
        _lastKey = 0;
        _facesTaken = 0;
        _movesPlayed = 0;
        _flipped = false;
        // The wall lies face down: its tiles have no face until they are drawn
        for (int32_t i = 0; i < kWallTiles; ++i) {
            Add(DemoBoardNames::wallZone, i, {});
        }
        for (int32_t i = 0; i < kHandTiles; ++i) {
            Add(DemoBoardNames::handZone, i, TakeFace());
        }
        for (int32_t i = 0; i < kNearDiscards; ++i) {
            Add(DemoBoardNames::nearDiscardZone, i, TakeFace());
        }
        for (int32_t i = 0; i < kFarDiscards; ++i) {
            Add(DemoBoardNames::farDiscardZone, i, TakeFace());
        }
        Add(DemoBoardNames::squaresZone, kGuardSquare, DemoBoardNames::gem, DemoBoardNames::piecePrefab);
        Add(DemoBoardNames::squaresZone, kAttackerSquare, DemoBoardNames::gem, DemoBoardNames::piecePrefab);
        Add(DemoBoardNames::squaresZone, kTargetSquare, DemoBoardNames::star, DemoBoardNames::piecePrefab);
        Add(DemoBoardNames::squaresZone, kRearSquare, DemoBoardNames::star, DemoBoardNames::piecePrefab);
        for (int32_t i = 0; i < kChips; ++i) {
            Add(DemoBoardNames::ringZone, i, i % 2 == 0 ? PoolString(DemoBoardNames::orb) : PoolString(DemoBoardNames::ring), DemoBoardNames::chipPrefab);
        }
    }

    bool DemoBoardComponent::PlayNext() {
        if (_movesPlayed >= kScript.size()) {
            return false;
        }
        switch (kScript[_movesPlayed++]) {
            case DemoBoardMove::Select:
                Select();
                break;
            case DemoBoardMove::Discard:
                Discard();
                break;
            case DemoBoardMove::Draw:
                DrawFromWall();
                break;
            case DemoBoardMove::DiscardUnseen:
                DiscardUnseen();
                break;
            case DemoBoardMove::Threaten:
                Threaten();
                break;
            case DemoBoardMove::Capture:
                Capture();
                break;
            case DemoBoardMove::Flip:
                _flipped = !_flipped;
                break;
            case DemoBoardMove::TurnRing:
                TurnRing();
                break;
        }
        return true;
    }

    void DemoBoardComponent::StartOver() {
        Deal();
        Publish();
        // What the view takes back to its start would travel there
        if (const auto board = GetNode().GetComponent<ItemBoardComponent>()) {
            board->FinishMoves();
        }
    }

    void DemoBoardComponent::Publish() {
        _published = true;
        if (SceneNode* const squares = FindSceneNodeByPath(GetNode(), PoolString(DemoBoardNames::squaresZone).ToStringView()).value_or(nullptr)) {
            if (const auto grid = squares->GetComponent<GridZoneComponent>()) {
                // Before the view: the board places anew what the scene changed, and moves only what the view does
                grid->SetFlip(_flipped, _flipped);
            }
        }
        if (const auto board = GetNode().GetComponent<ItemBoardComponent>()) {
            board->Show(_view);
        }
    }

    void DemoBoardComponent::Select() {
        if (BoardViewItem* tile = FindAt(DemoBoardNames::handZone, kSelectedTile)) {
            tile->states.push_back(DemoBoardNames::selectedState);
        }
    }

    void DemoBoardComponent::Discard() {
        const int32_t discards = CountIn(DemoBoardNames::nearDiscardZone);
        BoardViewItem* const tile = FindAt(DemoBoardNames::handZone, kSelectedTile);
        if (tile == nullptr) {
            return;
        }
        tile->zone = DemoBoardNames::nearDiscardZone;
        tile->index = discards;
        tile->states.clear();
        // The hand closes up
        for (BoardViewItem& other : _view.items) {
            if (other.zone == DemoBoardNames::handZone && other.index > kSelectedTile) {
                --other.index;
            }
        }
    }

    void DemoBoardComponent::DrawFromWall() {
        const int32_t held = CountIn(DemoBoardNames::handZone);
        if (BoardViewItem* tile = FindAt(DemoBoardNames::wallZone, CountIn(DemoBoardNames::wallZone) - 1)) {
            tile->zone = DemoBoardNames::handZone;
            tile->index = held;
            tile->face = TakeFace();
        }
    }

    void DemoBoardComponent::DiscardUnseen() {
        // The hand across the table is hidden, so its tile is new to the view and says where it comes from
        Add(DemoBoardNames::farDiscardZone, CountIn(DemoBoardNames::farDiscardZone), TakeFace());
        _view.items.back().from = DemoBoardNames::farSeatZone;
    }

    void DemoBoardComponent::Threaten() {
        if (BoardViewItem* attacker = FindAt(DemoBoardNames::squaresZone, kAttackerSquare)) {
            attacker->states.push_back(DemoBoardNames::selectedState);
        }
        if (BoardViewItem* target = FindAt(DemoBoardNames::squaresZone, kTargetSquare)) {
            target->states.push_back(DemoBoardNames::dangerState);
        }
    }

    void DemoBoardComponent::Capture() {
        if (const BoardViewItem* target = FindAt(DemoBoardNames::squaresZone, kTargetSquare)) {
            _view.items.erase(_view.items.begin() + (target - _view.items.data()));
        }
        if (BoardViewItem* attacker = FindAt(DemoBoardNames::squaresZone, kAttackerSquare)) {
            attacker->index = kTargetSquare;
            attacker->states.clear();
        }
    }

    void DemoBoardComponent::TurnRing() {
        const int32_t chips = CountIn(DemoBoardNames::ringZone);
        for (BoardViewItem& item : _view.items) {
            if (item.zone == DemoBoardNames::ringZone) {
                item.index = (item.index + 1) % chips;
            }
        }
    }

    void DemoBoardComponent::Add(PoolString zone, int32_t index, PoolString face, PoolString prefab) {
        BoardViewItem& item = _view.items.emplace_back();
        item.key = ++_lastKey;
        item.zone = zone;
        item.index = index;
        item.face = face;
        item.prefab = prefab;
    }

    BoardViewItem* DemoBoardComponent::FindAt(PoolString zone, int32_t index) {
        const auto found = eastl::find_if(_view.items.begin(), _view.items.end(), [zone, index](const BoardViewItem& item) { return item.zone == zone && item.index == index; });
        return found != _view.items.end() ? &*found : nullptr;
    }

    int32_t DemoBoardComponent::CountIn(PoolString zone) const {
        return static_cast<int32_t>(eastl::count_if(_view.items.begin(), _view.items.end(), [zone](const BoardViewItem& item) { return item.zone == zone; }));
    }

    PoolString DemoBoardComponent::TakeFace() {
        static const Array<PoolString, 4> kTileFaces = {DemoBoardNames::gem, DemoBoardNames::star, DemoBoardNames::arrow, DemoBoardNames::crate};
        return kTileFaces[_facesTaken++ % kTileFaces.size()];
    }

}  // namespace BECore::Demo
