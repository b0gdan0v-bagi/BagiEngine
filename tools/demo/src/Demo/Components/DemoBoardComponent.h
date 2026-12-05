#pragma once

#include <BECore/Board/BoardView.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ObjectEvent.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

}  // namespace BECore

namespace BECore::Demo {

    /// The payload of the events of DemoBoardComponent, which say only that something happened
    struct DemoBoardChange {
        BE_EVENT(DemoBoardChange)
    };

    /**
     * @brief The model of the demo's board: it holds the BoardView in its field `view` and says by the event `published` that it changed. Where an item
     * stands, how it gets there, what it looks like and what the pointer does to it is the scene's, the prefabs' and the bindings document's
     * (config/DemoBoardBindings.xml, BECore/Board/CLAUDE.md)
     *
     * The action DemoBoardNames::stepAction plays the next move of the script, the one after the last starts over; resetAction starts over at once.
     * A start over publishes and then emits `startedOver`. The script is fixed, so every run shows the same.
     *
     * The functions are what a player asks for: each changes the model only into a legal view and publishes it, and a request it refuses publishes
     * nothing. A flip of the squares is no part of a view: it is written into the zone, which the node DemoBoardNames::squaresZone below this one
     * holds, before `published`.
     *
     * The view of the start is there from the attach on, and whoever shows it first reads `view`.
     */
    class DemoBoardComponent : public IComponent {
        BE_CLASS(DemoBoardComponent, ICON = layout - dashboard)
    public:
        DemoBoardComponent() = default;
        ~DemoBoardComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }

        /// The view is what the model publishes, dealt anew at every attach, and no part of a scene file
        bool IsFieldSaved(StringView field) const override;

        void OnAttached() override;

        /// Makes the tile of @p key of the hand the selected one, or takes the selection from it
        BE_FUNCTION void SelectTile(uint32_t key);
        /// Moves the tile of @p key from the hand to the near discards; refused while they are full
        BE_FUNCTION void DiscardTile(uint32_t key);
        /// Moves the piece of @p key to the square @p square, capturing what stands there; refused for its own square
        BE_FUNCTION void MovePiece(uint32_t key, int32_t square);

    private:
        void OnAction(const InputEvents::ActionEvent& event);

        /// Makes the model that of the start
        void Deal();
        /// Plays the next move of the script on the model; false when the script is over
        [[nodiscard]] bool PlayNext();
        void StartOver();
        void Publish();

        void Select();
        void Discard();
        void DrawFromWall();
        void DiscardUnseen();
        void Threaten();
        void Capture();
        void TurnRing();

        /// Takes the selection from every tile of the hand and gives it to @p tile, when there is one
        void SelectOnly(BoardViewItem* tile);
        /// Puts @p tile of the hand behind the near discards and closes the hand up; false when they are full
        bool MoveToNearDiscards(BoardViewItem& tile);

        void Add(PoolString zone, int32_t index, PoolString face, PoolString prefab = {});
        /// The item of the slot, null when it holds none; valid until the view gets or loses an item
        [[nodiscard]] BoardViewItem* FindAt(PoolString zone, int32_t index);
        /// The item of @p key while it is in @p zone, null otherwise; valid as that of FindAt()
        [[nodiscard]] BoardViewItem* FindIn(PoolString zone, uint32_t key);
        [[nodiscard]] int32_t CountIn(PoolString zone) const;
        /// The face of the next tile that is turned up
        [[nodiscard]] PoolString TakeFace();

        BE_REFLECT_FIELD BoardView _view;  // the model: what is published is all there is
        BE_EVENT_FIELD ObjectEvent<DemoBoardChange> _published;
        BE_EVENT_FIELD ObjectEvent<DemoBoardChange> _startedOver;
        uint32_t _lastKey = 0;
        size_t _facesTaken = 0;
        size_t _movesPlayed = 0;
        bool _flipped = false;
    };

}  // namespace BECore::Demo
