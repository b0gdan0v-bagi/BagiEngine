#pragma once

#include <BECore/FileSystem/FileWatcher.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <cstddef>

namespace BECore {

    class NodeFileImages;

    /**
     * @brief Takes node files that changed on disk into the instances of the loaded scenes while those are edited. Main thread only
     *
     * The contract: `CLAUDE.md` of this folder, "A changed node file".
     */
    class NodeFileSync : public SubscriptionHolder {
    public:
        /// @p images are those the scenes of CoreManager are made from; they outlive the sync. It requests itself on a changed config and after the scenes were restored
        explicit NodeFileSync(NodeFileImages& images);

        /// Requests on every change below the `config` mount point until StopWatching() or the destruction; @p watcher is stopped or destroyed only after either
        void StartWatching(FileWatcher& watcher);

        void StopWatching() {
            _watch.Reset();
        }

        /// A node file may have changed: the next Update() applies, and a frame is asked for it
        void Request();

        /// Apply() when it was requested; while the scenes are not edited the request waits. Called at a point of the frame where scenes may be replaced
        void Update();

        /**
         * @brief Makes anew, now, the instances of the loaded scenes that a changed node file is part of; each keeps its own difference
         *
         * Nothing outside the edit state of the PlaySession. A replacement sends ScenesWillRestoreEvent and ScenesRestoredEvent around it and drops the steps
         * of the scene history, so it is not for a call inside a group of edits, nor while a scene updates or draws.
         *
         * @return How many instances were replaced
         */
        size_t Apply();

    private:
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnScenesRestored();

        NodeFileImages& _images;
        FileWatchHandle _watch;
        bool _requested = false;
    };

}  // namespace BECore
