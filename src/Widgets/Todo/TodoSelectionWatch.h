#pragma once

#include <BECore/Types/Types.h>
#include <Events/SubscriptionHolder.h>
#include <cstdint>

namespace BECore {

    struct SceneNodeSelectedEvent;
    struct SceneSelectionChangedEvent;
    struct AssetSelectedEvent;

    /**
     * @brief The primary selected node's path and the Asset Browser's selected asset, kept up to date from the editor's selection events.
     *
     * The events' pointers are valid for the frame of the event only, so a handler sets a flag and Update() asks `ISceneEditorHost::ReadSelection()`
     * (which copies) once per move, never in a settled frame. GetVersion() moves only when the node's path or the asset's path differs from what was
     * seen, so a click that selects the same node again wakes nothing.
     */
    class TodoSelectionWatch : public SubscriptionHolder {
    public:
        /// Subscribes to the three events; a second call does nothing
        void Start();

        /// Reads the selection when an event moved it
        void Update();

        [[nodiscard]] const String& GetNode() const {
            return _node;
        }

        [[nodiscard]] const String& GetAsset() const {
            return _asset;
        }

        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

    private:
        void OnNodeSelected(const SceneNodeSelectedEvent& event);
        void OnSelectionChanged(const SceneSelectionChangedEvent& event);
        void OnAssetSelected(const AssetSelectedEvent& event);

        String _node;
        String _asset;
        uint32_t _version = 0;
        bool _started = false;
        bool _selectionMoved = true;
    };

}  // namespace BECore
