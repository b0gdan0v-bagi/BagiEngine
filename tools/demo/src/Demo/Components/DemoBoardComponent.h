#pragma once

#include <BECore/Board/BoardView.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    namespace InputEvents {
        struct ActionEvent;
    }  // namespace InputEvents

    namespace SceneEvents {
        struct SceneUpdateEvent;
    }  // namespace SceneEvents

}  // namespace BECore

namespace BECore::Demo {

    /**
     * @brief The game side of the demo's board: a scripted model that publishes BoardViews to the ItemBoardComponent of its node. Where an item stands,
     * how it gets there and what it looks like is the scene's and the prefabs' (BECore/Board/CLAUDE.md)
     *
     * The action DemoBoardNames::stepAction plays the next move of the script, the one after the last starts over; resetAction starts over at once.
     * The script is fixed, so every run shows the same. A flip of the squares is no part of a view: it is written into the zone, which the node
     * DemoBoardNames::squaresZone below this one holds.
     *
     * The first view is published at the first update of the scene, so the scene that does not run makes no items.
     */
    class DemoBoardComponent : public IComponent {
        BE_CLASS(DemoBoardComponent, ICON = layout - dashboard)
    public:
        DemoBoardComponent() = default;
        ~DemoBoardComponent() override = default;

        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;

    private:
        void OnUpdate(const SceneEvents::SceneUpdateEvent& event);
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

        void Add(PoolString zone, int32_t index, PoolString face, PoolString prefab = {});
        /// The item of the slot, null when it holds none; valid until the view gets or loses an item
        [[nodiscard]] BoardViewItem* FindAt(PoolString zone, int32_t index);
        [[nodiscard]] int32_t CountIn(PoolString zone) const;
        /// The face of the next tile that is turned up
        [[nodiscard]] PoolString TakeFace();

        BoardView _view;  // the model: what is published is all there is
        uint32_t _lastKey = 0;
        size_t _facesTaken = 0;
        size_t _movesPlayed = 0;
        bool _flipped = false;
        bool _published = false;
    };

}  // namespace BECore::Demo
