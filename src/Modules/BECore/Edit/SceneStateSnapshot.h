#pragma once

#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    class Scene;
    class SceneManager;

    /// Takes every top-level node out of @p scene, the generated ones too: the removed objects die here unless somebody holds them
    void RemoveTopLevelNodes(Scene& scene);

    /**
     * @brief What every loaded scene held at one moment, to bring them all back to it: the authored top-level nodes as data (NodeSnapshot), the origin their
     * positions are counted from, what the scene was built without (Scene::IsCutByLimit(), GetUnloadedReferences()) and the name of the active scene
     *
     * What comes back and what does not: `CLAUDE.md` of this folder, "Play session".
     */
    class SceneStateSnapshot {
    public:
        /// Holds no scene: Restore() changes nothing
        SceneStateSnapshot() = default;

        [[nodiscard]] static SceneStateSnapshot Capture(const SceneManager& scenes);

        /// Holds the scene @p name alone and no active scene; none of that name holds nothing, as a default snapshot. For RestoreByName()
        [[nodiscard]] static SceneStateSnapshot CaptureScene(const SceneManager& scenes, PoolString name);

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

        /**
         * @brief Restore() for a manager the snapshot was not taken of: each captured scene goes to the scene of its name in @p scenes, whose root has another id
         *
         * What differs from Restore(): the nodes keep the runtime ids they were captured with (the manager they came from must be gone, or hold them apart from
         * @p scenes), the active scene stays, and the steps of the scene edit history that name the old nodes are the caller's to drop.
         *
         * @return false when a scene is not in @p scenes or a node did not come back: each is one LOG_ERROR and the rest is restored
         */
        [[nodiscard]] bool RestoreByName(SceneManager& scenes) const;

    private:
        struct KeptNode {
            PoolString name;  ///< for the message of a node that does not come back
            NodeSnapshot snapshot;
        };

        struct KeptScene {
            PoolString name;
            uint64_t root = 0;                   ///< the runtime id of the root node, which a restore leaves in place
            Vec3d origin;                        ///< Scene::GetOrigin()
            bool cutByLimit = false;             ///< Scene::IsCutByLimit(), which belongs to what the nodes hold
            Vector<UnloadedReference> unloaded;  ///< Scene::GetUnloadedReferences(), the same
            Vector<KeptNode> nodes;
        };

        /// The authored top-level nodes of @p scene as data
        [[nodiscard]] static KeptScene Keep(Scene& scene);

        /// False when a node did not come back
        [[nodiscard]] static bool RestoreNodes(Scene& scene, const Vector<KeptNode>& nodes);

        Vector<KeptScene> _scenes;
        PoolString _activeScene;
    };

}  // namespace BECore
