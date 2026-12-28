#include "ItemGesturesComponent.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Input/PointerEvent.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Scene/SceneNode.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Generated/ItemGesture.gen.hpp>
#include <Generated/ItemGesturesComponent.gen.hpp>
#include <SDL3/SDL_mouse.h>
#include <cmath>

namespace BECore {

    namespace {

        struct ItemGesturesNames {
            static constexpr StringView rulesField = "rules";
        };

        [[nodiscard]] BoardRay RayAt(const PointerEvent& event) {
            return BoardRay::ThroughScenePoint({event.sceneX, event.sceneY});
        }

        [[nodiscard]] ItemGesture MakeGesture(const BoardHit& from, PoolString action, const BoardHit& target = {}) {
            return {.action = action, .key = from.key, .zone = from.zone, .index = from.index, .targetKey = target.key, .targetZone = target.zone, .targetIndex = target.index};
        }

        /// Reports a tap or a drop and emits its action. A listener may destroy the owner of @p event, so @p gesture must be none of its members
        void ReportWithAction(ObjectEvent<ItemGesture>& event, const ItemGesture& gesture, NodeId board) {
            event.Emit(gesture);
            if (!gesture.action.Empty()) {
                InputEvents::ActionEvent::Emit(gesture.action, PoolString{}, board);
            }
        }

    }  // namespace

    void ItemGesturesComponent::OnTargetAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &ItemGesturesComponent::OnUpdate>(this);
        RegisterActions();
    }

    void ItemGesturesComponent::OnPropertyWritten(StringView field) {
        if (!field.empty() && field != ItemGesturesNames::rulesField) {
            return;
        }
        RegisterActions();
        Unhover();
        CancelPress();
    }

    void ItemGesturesComponent::OnTargetEnabledChanged() {
        if (!IsEnabled()) {
            Unhover();
            CancelPress();
        }
    }

    void ItemGesturesComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        if (_press && (IsPressOutdated() || !CoreManager::GetUIInput().HoldsPress(*this, _press->which))) {
            CancelPress();
        }
    }

    bool ItemGesturesComponent::ContainsScenePoint(float sceneX, float sceneY) const {
        const IntrusivePtr<ItemBoardComponent> board = FindBoard();
        if (!board) {
            return false;
        }
        const auto covered = [this](const BoardHit& hit) { return TakesPress(hit) || FindRule(ItemGestureKind::Hover, hit).has_value(); };
        return board->HitTest(BoardRay::ThroughScenePoint({sceneX, sceneY}), 0, covered).has_value();
    }

    bool ItemGesturesComponent::OnPointerPress(const PointerEvent& event) {
        if (_press || event.button != SDL_BUTTON_LEFT) {
            return false;
        }
        IntrusivePtr<ItemBoardComponent> board = FindBoard();
        if (!board) {
            return false;
        }
        const Optional<BoardHit> hit = board->HitTest(RayAt(event), 0, [this](const BoardHit& candidate) { return TakesPress(candidate); });
        if (!hit) {
            return false;
        }
        Press press{.board = eastl::move(board), .hit = *hit, .start = {event.sceneX, event.sceneY}, .which = event.which};
        if (const Optional<size_t> tap = FindRule(ItemGestureKind::Tap, *hit)) {
            press.tapAction = _rules[*tap].action;
        }
        press.dragRule = FindRule(ItemGestureKind::Drag, *hit);
        if (press.dragRule) {
            press.dragAction = _rules[*press.dragRule].action;
        }
        _press = eastl::move(press);
        return true;
    }

    void ItemGesturesComponent::OnPointerDrag(const PointerEvent& event) {
        if (!_press || _press->which != event.which) {
            return;
        }
        if (IsPressOutdated()) {
            CancelPress();
            return;
        }
        const Vec2 point{event.sceneX, event.sceneY};
        if (_press->dragging) {
            Carry(point);
        } else if (!_press->passed && IsPastThreshold(point)) {
            _press->passed = true;
            if (_press->dragRule) {
                BeginDrag(point);
            }
        }
    }

    void ItemGesturesComponent::OnPointerRelease(const PointerEvent& event) {
        if (!_press || _press->which != event.which) {
            return;
        }
        if (IsPressOutdated()) {
            CancelPress();
            return;
        }
        const Vec2 point{event.sceneX, event.sceneY};
        if (_press->dragging) {
            Drop(point);
        } else if (!_press->passed && !IsPastThreshold(point)) {
            Tap(point);
        } else {
            _press.reset();
        }
    }

    bool ItemGesturesComponent::OnPointerMove(const PointerEvent& event) {
        // While one pointer presses, this is another one
        if (_press) {
            return false;
        }
        if (!event.touch) {
            HoverAt({event.sceneX, event.sceneY}, event.which);
        }
        return true;
    }

    void ItemGesturesComponent::OnPointerExit(const PointerEvent& event) {
        if (_hover && _hover->which == event.which) {
            Unhover();
        }
    }

    IntrusivePtr<ItemBoardComponent> ItemGesturesComponent::FindBoard() const {
        return GetNode().GetComponent<ItemBoardComponent>();
    }

    Optional<size_t> ItemGesturesComponent::FindRule(ItemGestureKind gesture, const BoardHit& hit) const {
        // A drag and a hover are of an item
        if (gesture != ItemGestureKind::Tap && hit.key == 0) {
            return std::nullopt;
        }
        for (size_t i = 0; i < _rules.size(); ++i) {
            const ItemGestureRule& rule = _rules[i];
            if (rule.gesture == gesture && (rule.from.Empty() || rule.from == hit.zone) && (gesture != ItemGestureKind::Hover || !rule.state.Empty())) {
                return i;
            }
        }
        return std::nullopt;
    }

    bool ItemGesturesComponent::TakesPress(const BoardHit& hit) const {
        return FindRule(ItemGestureKind::Tap, hit).has_value() || FindRule(ItemGestureKind::Drag, hit).has_value();
    }

    bool ItemGesturesComponent::IsPressOutdated() const {
        return !IsSceneActive() || GetNode().TryGetScene() == nullptr || (_press->dragging && !_press->board->IsGrabbed(_press->hit.key));
    }

    bool ItemGesturesComponent::IsPastThreshold(Vec2 point) const {
        const float limit = std::isfinite(_dragThreshold) && _dragThreshold > 0.0f ? _dragThreshold : 0.0f;
        const Vec2 way = point - _press->start;
        return way.x * way.x + way.y * way.y > limit * limit;
    }

    void ItemGesturesComponent::BeginDrag(Vec2 point) {
        Unhover();
        if (!_press->board->GrabItem(_press->hit.key)) {
            const ItemGesture refused = MakeGesture(_press->hit, _press->dragAction);
            _press.reset();
            _cancelled.Emit(refused);
            return;
        }
        _press->dragging = true;
        Carry(point);
        // Last: a listener may do anything, with this component too
        _lifted.Emit(MakeGesture(_press->hit, _press->dragAction));
    }

    void ItemGesturesComponent::Carry(Vec2 point) const {
        const Vec2 way = point - _press->start;
        _press->board->CarryItem(_press->hit.key, {way.x, way.y, 0.0f});
    }

    void ItemGesturesComponent::Tap(Vec2 point) {
        const Press press = *_press;
        _press.reset();
        if (!press.tapAction) {
            return;
        }
        const Optional<BoardHit> under = press.board->HitTest(BoardRay::ThroughScenePoint(point), 0, [this](const BoardHit& hit) { return TakesPress(hit); });
        // An item is the same wherever a view has put it meanwhile
        if (under && (press.hit.key != 0 ? under->key == press.hit.key : *under == press.hit)) {
            ReportWithAction(_tapped, MakeGesture(*under, *press.tapAction), GetNode().GetNodeId());
        }
    }

    void ItemGesturesComponent::Drop(Vec2 point) {
        Carry(point);
        const Press press = *_press;
        const auto allowed = [this, &press](const BoardHit& hit) {
            if (hit.key == press.hit.key || *press.dragRule >= _rules.size()) {
                return false;
            }
            const Vector<PoolString>& to = _rules[*press.dragRule].to;
            return to.empty() || eastl::find(to.begin(), to.end(), hit.zone) != to.end();
        };
        const Optional<BoardHit> target = press.board->HitTest(BoardRay::ThroughScenePoint(point), press.hit.key, allowed);
        if (!target) {
            CancelPress();
            return;
        }
        _press.reset();
        ReportWithAction(_dropped, MakeGesture(press.hit, press.dragAction, *target), GetNode().GetNodeId());
        // Nothing where a listener published the item's new slot: that view ended the grab
        press.board->ReleaseItem(press.hit.key);
    }

    void ItemGesturesComponent::HoverAt(Vec2 point, uint32_t which) {
        const IntrusivePtr<ItemBoardComponent> board = FindBoard();
        const auto marked = [this](const BoardHit& hit) { return FindRule(ItemGestureKind::Hover, hit).has_value(); };
        const Optional<BoardHit> hit = board ? board->HitTest(BoardRay::ThroughScenePoint(point), 0, marked) : std::nullopt;
        if (!hit) {
            Unhover();
            return;
        }
        const PoolString state = _rules[*FindRule(ItemGestureKind::Hover, *hit)].state;
        if (_hover && (_hover->board != board || _hover->key != hit->key || _hover->state != state)) {
            Unhover();
        }
        // Also for the item marked before: a view may have taken its key away and brought it back
        board->SetItemState(hit->key, state, true);
        _hover = Hover{.board = board, .key = hit->key, .state = state, .which = which};
    }

    void ItemGesturesComponent::Unhover() {
        if (!_hover) {
            return;
        }
        const Hover hover = *_hover;
        _hover.reset();
        hover.board->SetItemState(hover.key, hover.state, false);
    }

    void ItemGesturesComponent::CancelPress() {
        if (!_press) {
            return;
        }
        const Press press = *_press;
        _press.reset();
        if (!press.dragging) {
            return;
        }
        press.board->ReleaseItem(press.hit.key);
        _cancelled.Emit(MakeGesture(press.hit, press.dragAction));
    }

    void ItemGesturesComponent::RegisterActions() const {
        for (const ItemGestureRule& rule : _rules) {
            CoreManager::GetActionsLibrary().Add(rule.action);
        }
    }

}  // namespace BECore
