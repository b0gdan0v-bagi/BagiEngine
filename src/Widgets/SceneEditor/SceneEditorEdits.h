#pragma once

#include <BECore/Edit/EditGesture.h>
#include <BECore/Edit/SceneEditCapture.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IComponent;
    class Scene;
    class SceneNode;

    /**
     * @brief What the inspector of the Scene Editor records into the scene edit history: a capture per component card, the name and the layer of the node,
     * and where a gesture ends
     *
     * All one gesture (`EditGesture`) changes in a component, or in one property of a node, is one step. A settled frame allocates nothing.
     */
    class SceneEditorEdits {
    public:
        /**
         * @brief Ends the open step of the history when the gesture of the active ImGui item is over
         *
         * Once per frame, ahead of what the frame draws and after the panel models, which apply a typed value a frame later than it was typed.
         */
        void SealFinishedGesture();

        /**
         * @brief Undoes the step of a gesture that still goes on in another scene than @p edited: a switch of scene leaves nothing of it, as of a drag in the viewport
         *
         * After SealFinishedGesture(), which tells whether the gesture goes on, and ahead of whatever binds the history to @p edited and drops the step
         */
        void TakeBackGestureOfAnotherScene(const Scene& edited);

        /// Ahead of the cards of a frame: @p node, with @p cards components, is the inspected one. What was held of another node is let go of
        void InspectCards(const SceneNode& node, size_t cards);

        /// Takes the state of @p component, shown by the card @p card, ahead of whatever the card may write
        void BeginCard(Scene& scene, size_t card, IComponent& component);

        /// SceneEditHistory::MakeReference for a reference that the component of the card @p card holds; between its BeginCard and CommitCard
        [[nodiscard]] Optional<PoolString> MakeReference(Scene& scene, size_t card, const SceneNode& from, SceneNode& target);

        /// Records what the card changed since its BeginCard
        void CommitCard(Scene& scene, size_t card, const IComponent& component);

        /// SceneEditHistory::RenameNode, the changes of a gesture as one step
        void RenameNode(Scene& scene, SceneNode& node, PoolString name);
        /// SceneEditHistory::SetNodeLayer, the same way
        void SetNodeLayer(Scene& scene, SceneNode& node, int32_t layer);

        /// Lets go of the components and canvas elements the cards hold: the node or the scene is no longer inspected
        void Release();

    private:
        /// The step on top of the history of @p scene is of the gesture that goes on
        void NoteStep(Scene& scene);

        Vector<SceneEditCapture> _cards;
        uint64_t _node = 0;  // the runtime id of the node the cards are of; 0 while they hold nothing
        EditGesture _gesture;
        Scene* _stepScene = nullptr;  // of the noted step; dereferenced only while the program still has it loaded
        uint64_t _step = 0;           // EditStep::serial of the noted step; 0 for none
        uint64_t _textCommits = 0;    // GetTextCommitCount() ahead of the draw of the card
    };

}  // namespace BECore
