#include "TodoSelectionWatch.h"

#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/SceneEditor/ISceneEditorHost.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>

namespace BECore {

    void TodoSelectionWatch::Start() {
        if (_started) {
            return;
        }
        _started = true;
        Subscribe<SceneNodeSelectedEvent, &TodoSelectionWatch::OnNodeSelected>(this);
        Subscribe<SceneSelectionChangedEvent, &TodoSelectionWatch::OnSelectionChanged>(this);
        Subscribe<AssetSelectedEvent, &TodoSelectionWatch::OnAssetSelected>(this);
    }

    void TodoSelectionWatch::Update() {
        if (!_selectionMoved) {
            return;
        }
        _selectionMoved = false;
        String node;
        if (ISceneEditorHost* host = SceneEditorHostRegistry::GetInstance().Get()) {
            const SceneSelectionRead selection = host->ReadSelection();
            if (!selection.nodes.empty()) {
                node = selection.nodes.back().path;
            }
        }
        if (node != _node) {
            _node = std::move(node);
            ++_version;
        }
    }

    void TodoSelectionWatch::OnNodeSelected(const SceneNodeSelectedEvent& /*event*/) {
        _selectionMoved = true;
    }

    void TodoSelectionWatch::OnSelectionChanged(const SceneSelectionChangedEvent& /*event*/) {
        _selectionMoved = true;
    }

    void TodoSelectionWatch::OnAssetSelected(const AssetSelectedEvent& event) {
        if (event.path.ToStringView() != _asset) {
            _asset = String(event.path.ToStringView());
            ++_version;
        }
    }

}  // namespace BECore
