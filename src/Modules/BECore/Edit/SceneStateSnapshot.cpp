#include "SceneStateSnapshot.h"

#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        Scene* FindSceneOfRoot(const SceneManager& scenes, uint64_t root) {
            const auto all = scenes.GetScenes();
            const auto found = eastl::find_if(all.begin(), all.end(), [root](const IntrusivePtr<Scene>& scene) { return scene && scene->GetRootNode().GetRuntimeId() == root; });
            return found == all.end() ? nullptr : found->Get();
        }

        void RemoveAllNodes(Scene& scene) {
            SceneNode& root = scene.GetRootNode();
            while (!root.GetChildren().empty()) {
                // Held until it has left the list: the destructors of its components must find the tree whole
                const IntrusivePtr<SceneNode> node = root.GetChildren().back();
                root.RemoveChild(node.Get());
            }
            scene.PrepareForSave();  // the scene lets go of the authored nodes too
        }

    }  // namespace

    SceneStateSnapshot SceneStateSnapshot::Capture(const SceneManager& scenes) {
        SceneStateSnapshot snapshot;
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            if (!scene) {
                continue;
            }
            KeptScene& kept = snapshot._scenes.emplace_back();
            kept.name = scene->GetName();
            kept.root = scene->GetRootNode().GetRuntimeId();
            for (const IntrusivePtr<SceneNode>& node : scene->GetRootNode().GetChildren()) {
                if (!node->IsGenerated()) {
                    kept.nodes.push_back({node->GetName(), NodeSnapshot::Of(*node)});
                }
            }
        }
        if (const Scene* const active = scenes.GetActiveScene()) {
            snapshot._activeScene = active->GetName();
        }
        return snapshot;
    }

    bool SceneStateSnapshot::Restore(SceneManager& scenes) const {
        // Every old node goes before the first one comes back, so a component that is attached meets nothing of the state being left
        for (const KeptScene& kept : _scenes) {
            if (Scene* const scene = FindSceneOfRoot(scenes, kept.root)) {
                RemoveAllNodes(*scene);
            }
        }
        bool complete = true;
        for (const KeptScene& kept : _scenes) {
            Scene* const scene = FindSceneOfRoot(scenes, kept.root);
            if (scene == nullptr) {
                LOG_ERROR("SceneStateSnapshot: scene '{}' is not loaded, so it is not restored", kept.name.CStr());
                complete = false;
                continue;
            }
            complete = RestoreNodes(*scene, kept.nodes) && complete;
            scene->PrepareForSave();
        }
        scenes.SetActiveScene(_activeScene);
        return complete;
    }

    bool SceneStateSnapshot::RestoreNodes(Scene& scene, const Vector<KeptNode>& nodes) {
        bool complete = true;
        IntrusivePtr<SceneNode> previous;
        for (const KeptNode& kept : nodes) {
            SceneNode* const node = kept.snapshot.Restore(scene);
            if (node == nullptr) {
                LOG_ERROR("SceneStateSnapshot: scene '{}': node '{}' cannot be restored", scene.GetName().CStr(), kept.name.CStr());
                complete = false;
                continue;
            }
            // A component may have made or moved a node while it was attached, which shifts what the kept index points at
            if (previous && PlaceOf(*node).index < PlaceOf(*previous).index) {
                scene.MoveNode(*node, nullptr, PlaceOf(*previous).index);
            }
            previous = IntrusivePtr<SceneNode>(node);
        }
        return complete;
    }

}  // namespace BECore
