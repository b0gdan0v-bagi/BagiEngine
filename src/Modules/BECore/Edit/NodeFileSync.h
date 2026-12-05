#pragma once

#include <cstddef>

namespace BECore {

    class NodeFileImages;

    /**
     * @brief Takes node files that changed on disk into the instances of the loaded scenes while those are edited. Main thread only
     *
     * The contract: `CLAUDE.md` of this folder, "A changed node file".
     */
    class NodeFileSync {
    public:
        /// @p images are those the scenes of CoreManager are made from; they outlive the sync
        explicit NodeFileSync(NodeFileImages& images) : _images(images) {}

        /// A node file may have changed: the next Update() applies
        void Request() {
            _requested = true;
        }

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
        NodeFileImages& _images;
        bool _requested = false;
    };

}  // namespace BECore
