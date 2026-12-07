#include "DemoBoardComponent.h"

#include <BECore/Board/GridZoneComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Demo/DemoNames.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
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
        constexpr int32_t kSelectedTile = 2;       // of the hand
        constexpr int32_t kNearDiscardSlots = 12;  // those of the grid of the scene
        constexpr int32_t kSquares = 16;           // those of the grid of the scene

        struct DemoBoardFields {
            static constexpr StringView view = "view";
        };

        // Squares, counted along the rows of the unflipped grid from its top left one
        constexpr int32_t kAttackerSquare = 9;
        constexpr int32_t kTargetSquare = 6;
        constexpr int32_t kGuardSquare = 13;
        constexpr int32_t kRearSquare = 2;

    }  // namespace

    bool DemoBoardComponent::IsFieldSaved(StringView field) const {
        return field != DemoBoardFields::view;
    }

    void DemoBoardComponent::OnAttached() {
        Deal();
        SubscribeInScene<InputEvents::ActionEvent, &DemoBoardComponent::OnAction>(this);
    }

    void DemoBoardComponent::SelectTile(uint32_t key) {
        BoardViewItem* const tile = FindIn(DemoBoardNames::handZone, key);
        if (tile == nullptr) {
            return;
        }
        const bool selected = eastl::find(tile->states.begin(), tile->states.end(), PoolString(DemoBoardNames::selectedState)) != tile->states.end();
        SelectOnly(selected ? nullptr : tile);
        Publish();
    }

    void DemoBoardComponent::DiscardTile(uint32_t key) {
        BoardViewItem* const tile = FindIn(DemoBoardNames::handZone, key);
        if (tile != nullptr && MoveToNearDiscards(*tile)) {
            Publish();
        }
    }

    void DemoBoardComponent::MovePiece(uint32_t key, int32_t square) {
        const BoardViewItem* const piece = FindIn(DemoBoardNames::squaresZone, key);
        if (piece == nullptr || square < 0 || square >= kSquares || piece->index == square) {
            return;
        }
        if (const BoardViewItem* const taken = FindAt(DemoBoardNames::squaresZone, square)) {
            _view.items.erase(_view.items.begin() + (taken - _view.items.data()));
        }
        // Asked again: the erase moved the items
        BoardViewItem* const moved = FindIn(DemoBoardNames::squaresZone, key);
        moved->index = square;
        moved->states.clear();
        Publish();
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
        // After the view: what it takes back to its start would travel there
        _startedOver.Emit(DemoBoardChange{});
    }

    void DemoBoardComponent::Publish() {
        if (SceneNode* const squares = FindSceneNodeByPath(GetNode(), PoolString(DemoBoardNames::squaresZone).ToStringView()).value_or(nullptr)) {
            if (const auto grid = squares->GetComponent<GridZoneComponent>()) {
                // Before the view: the board places anew what the scene changed, and moves only what the view does
                grid->SetFlip(_flipped, _flipped);
            }
        }
        _published.Emit(DemoBoardChange{});
    }

    void DemoBoardComponent::Select() {
        if (BoardViewItem* tile = FindAt(DemoBoardNames::handZone, kSelectedTile)) {
            SelectOnly(tile);
        }
    }

    void DemoBoardComponent::Discard() {
        if (BoardViewItem* tile = FindAt(DemoBoardNames::handZone, kSelectedTile)) {
            MoveToNearDiscards(*tile);
        }
    }

    void DemoBoardComponent::SelectOnly(BoardViewItem* tile) {
        for (BoardViewItem& item : _view.items) {
            if (item.zone == DemoBoardNames::handZone) {
                item.states.clear();
            }
        }
        if (tile != nullptr) {
            tile->states.push_back(DemoBoardNames::selectedState);
        }
    }

    bool DemoBoardComponent::MoveToNearDiscards(BoardViewItem& tile) {
        const int32_t discards = CountIn(DemoBoardNames::nearDiscardZone);
        if (discards >= kNearDiscardSlots) {
            return false;
        }
        const int32_t left = tile.index;
        tile.zone = DemoBoardNames::nearDiscardZone;
        tile.index = discards;
        tile.states.clear();
        // The hand closes up
        for (BoardViewItem& other : _view.items) {
            if (other.zone == DemoBoardNames::handZone && other.index > left) {
                --other.index;
            }
        }
        return true;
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

    BoardViewItem* DemoBoardComponent::FindIn(PoolString zone, uint32_t key) {
        const auto found = eastl::find_if(_view.items.begin(), _view.items.end(), [zone, key](const BoardViewItem& item) { return item.zone == zone && item.key == key; });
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
