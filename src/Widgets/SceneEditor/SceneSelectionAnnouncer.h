#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/SceneEditor/SceneSelection.h>

namespace BECore {

    class Scene;
    class SceneNode;
    class UIElement;

    /**
     * @brief Sends the events of SceneSelectionEvents.h about the editor's selection, each once per change, and keeps what it last told
     *
     * Kept pointers are compared, never dereferenced. A handler runs inside the call and may change the selection.
     */
    class SceneSelectionAnnouncer {
    public:
        /// Sends SceneNodeSelectedEvent when @p primary (or the scene it belongs to) differs from the last one announced, and SceneSelectionChangedEvent when the set of @p selection does
        void AnnounceNodes(const Scene* scene, const SceneNode* primary, const SceneSelection& selection);

        /// Sends UIElementSelectedEvent when the (node, element) pair, or its scene, differs from the last one announced
        void AnnounceElement(const Scene* scene, const SceneNode* node, const UIElement* element);

        /// Makes the next announcements whatever they hold, for a tree whose nodes may have been made anew at the old addresses
        void Forget();

        /// Lets go of the announced node list, whose nodes are about to be destroyed
        void ClearNodes() {
            _nodes.clear();
        }

    private:
        Vector<SceneNode*> _nodes;  // what SceneSelectionChangedEvent last told
        const Scene* _nodesScene = nullptr;
        HierarchyModel::SelectionTracker _primary;  // what SceneNodeSelectedEvent last told

        // What UIElementSelectedEvent last told
        const Scene* _elementScene = nullptr;
        const SceneNode* _elementNode = nullptr;
        const UIElement* _element = nullptr;
    };

}  // namespace BECore
