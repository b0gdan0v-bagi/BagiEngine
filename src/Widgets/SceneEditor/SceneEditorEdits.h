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
        Vector<SceneEditCapture> _cards;
        uint64_t _node = 0;  // the runtime id of the node the cards are of; 0 while they hold nothing
        EditGesture _gesture;
        uint64_t _textCommits = 0;  // GetTextCommitCount() ahead of the draw of the card
    };

}  // namespace BECore
