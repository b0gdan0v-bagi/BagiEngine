#include "SceneSelectionAnnouncer.h"

#include <Widgets/SceneEditor/SceneSelectionEvents.h>

namespace BECore {

    void SceneSelectionAnnouncer::AnnounceNodes(const Scene* scene, const SceneNode* primary, const SceneSelection& selection) {
        if (_primary.Changed(scene, primary)) {
            SceneNodeSelectedEvent::Emit(scene, primary);
        }
        // Read after the event above: its handler may have changed the set
        const Span<SceneNode* const> nodes = selection.Nodes();
        if (scene != _nodesScene || nodes.size() != _nodes.size() || !eastl::equal(nodes.begin(), nodes.end(), _nodes.begin())) {
            _nodesScene = scene;
            _nodes.assign(nodes.begin(), nodes.end());
            SceneSelectionChangedEvent::Emit(scene, nodes);
        }
    }

    void SceneSelectionAnnouncer::AnnounceElement(const Scene* scene, const SceneNode* node, const UIElement* element) {
        if (scene == _elementScene && node == _elementNode && element == _element) {
            return;
        }
        _elementScene = scene;
        _elementNode = node;
        _element = element;
        UIElementSelectedEvent::Emit(scene, node, element);
    }

    void SceneSelectionAnnouncer::Forget() {
        _primary = {};
        _nodesScene = nullptr;
        _elementScene = nullptr;
    }

}  // namespace BECore
