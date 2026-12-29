#pragma once

#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/ItemZoneComponent.h>
#include <BECore/Math/NumberUtils.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <Events/SceneEvents.h>

namespace BECore::Tests {

    // =========================================================================
    // Reflected types of the item board tests. The .gen.hpp is generated from this header and included in ItemZoneTest.cpp only.
    // =========================================================================

    /// A layout as a game writes one: the slots on a slope that a field sets and a run-time state opens, the first slot drawn on top
    class DiagonalTestZoneComponent : public ItemZoneComponent {
        BE_CLASS(DiagonalTestZoneComponent)
    public:
        ItemPlacement PlaceSlot(const ItemSlotQuery& query) const override {
            const ItemSlotQuery slotQuery = Sanitized(query);
            const float x = static_cast<float>(slotQuery.index) * (ResolveSlotSize(slotQuery.itemSize).x + _spread);
            ItemPlacement placement = MakePlacement(slotQuery, {x, -x * BECore::FiniteOrZero(_rise), 0.0f});
            placement.order = slotQuery.count - 1 - slotQuery.index;
            return placement;
        }

        void SetSpread(float spread) {
            if (spread != _spread) {
                _spread = spread;
                Invalidate();
            }
        }

    private:
        BE_REFLECT_FIELD float _rise = 1.0f;
        float _spread = 0.0f;
    };

    /// Counts how often it was attached
    class AttachCountTestComponent : public IComponent {
        BE_CLASS(AttachCountTestComponent)
    public:
        void OnAttached() override {
            ++attaches;
        }

        int attaches = 0;
    };

    /// Counts the writes by name it was told of
    class WriteCountTestComponent : public IComponent {
        BE_CLASS(WriteCountTestComponent)
    public:
        void OnPropertyWritten(StringView field) override {
            writes += field == "label" ? 1 : 0;
        }
        bool HasOnDraw() const override {
            return false;
        }

        BE_REFLECT_FIELD PoolString label;
        int writes = 0;
    };

    /// Publishes a view from a handler of the scene update, once, as the component of a game does
    class ShowOnUpdateTestComponent : public IComponent {
        BE_CLASS(ShowOnUpdateTestComponent)
    public:
        void OnAttached() override {
            SubscribeInScene<SceneEvents::SceneUpdateEvent, &ShowOnUpdateTestComponent::OnUpdate>(this);
        }

        void ShowAtTheNextUpdate(ItemBoardComponent& board, const BoardView& view) {
            _board = &board;
            _view = view;
        }

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
            if (_board) {
                _board->Show(_view);
                _board.Reset();
            }
        }

        IntrusivePtr<ItemBoardComponent> _board;
        BoardView _view;
    };

}  // namespace BECore::Tests
