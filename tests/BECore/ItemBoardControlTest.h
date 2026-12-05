#pragma once

#include <BECore/Board/BoardView.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore::Tests {

    // The .gen.hpp is generated from this header and included in ItemBoardControlTest.cpp only

    /// The payload of the event of BoardModelTestComponent
    struct BoardModelChange {
        BE_EVENT(BoardModelChange)

        BE_REFLECT_FIELD uint32_t moved = 0;
    };

    /// The model of a game as a bindings document sees one: it holds the view of a board and says when that changed
    class BoardModelTestComponent : public IComponent {
        BE_CLASS(BoardModelTestComponent)
    public:
        bool IsFieldSaved(StringView field) const override {
            return field != "view";
        }
        bool HasOnDraw() const override {
            return false;
        }

        BE_FUNCTION void Move(uint32_t key, PoolString zone, int32_t index) {
            for (BoardViewItem& item : _view.items) {
                if (item.key == key) {
                    item.zone = zone;
                    item.index = index;
                }
            }
            _published.Emit(BoardModelChange{.moved = key});
        }

        BE_FUNCTION void Hear(PoolString what, uint32_t key) {
            heard.push_back({what, key});
        }

        struct Heard {
            PoolString what;
            uint32_t key = 0;

            [[nodiscard]] bool operator==(const Heard&) const = default;
        };

        BE_REFLECT_FIELD BoardView _view;
        BE_EVENT_FIELD ObjectEvent<BoardModelChange> _published;
        Vector<Heard> heard;
    };

}  // namespace BECore::Tests
