#pragma once

#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class SceneManager;

    /**
     * @brief What every loaded scene held at one moment, to bring them all back to it: the authored top-level nodes as data (NodeSnapshot) and the name of the active scene
     *
     * What comes back and what does not: `CLAUDE.md` of this folder, "Play session".
     */
    class SceneStateSnapshot {
    public:
        /// Holds no scene: Restore() changes nothing
        SceneStateSnapshot() = default;

        [[nodiscard]] static SceneStateSnapshot Capture(const SceneManager& scenes);

        /**
         * @brief Removes every top-level node of the captured scenes, the generated ones too, makes the captured ones again and activates the scene that was active
         *
         * The removed objects die here unless somebody holds them, so whoever keeps a pointer into these scenes drops it first. Not to be called while a scene
         * updates or draws.
         *
         * @param scenes The manager the snapshot was taken of
         * @return false when a node or a scene did not come back: each is one LOG_ERROR and the rest is restored
         */
        [[nodiscard]] bool Restore(SceneManager& scenes) const;

    private:
        struct KeptNode {
            PoolString name;  ///< for the message of a node that does not come back
            NodeSnapshot snapshot;
        };

        struct KeptScene {
            PoolString name;
            uint64_t root = 0;  ///< the runtime id of the root node, which a restore leaves in place
            Vector<KeptNode> nodes;
        };

        /// False when a node did not come back
        [[nodiscard]] static bool RestoreNodes(Scene& scene, const Vector<KeptNode>& nodes);

        Vector<KeptScene> _scenes;
        PoolString _activeScene;
    };

}  // namespace BECore
