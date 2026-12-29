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

    }  // namespace

    void RemoveTopLevelNodes(Scene& scene) {
        SceneNode& root = scene.GetRootNode();
        while (!root.GetChildren().empty()) {
            // Held until it has left the list: the destructors of its components must find the tree whole
            const IntrusivePtr<SceneNode> node = root.GetChildren().back();
            root.RemoveChild(node.Get());
        }
    }

    SceneStateSnapshot::KeptScene SceneStateSnapshot::Keep(Scene& scene) {
        KeptScene kept;
        kept.name = scene.GetName();
        kept.root = scene.GetRootNode().GetRuntimeId();
        kept.origin = scene.GetOrigin();
        kept.cutByLimit = scene.IsCutByLimit();
        kept.unloaded.assign(scene.GetUnloadedReferences().begin(), scene.GetUnloadedReferences().end());
        for (const IntrusivePtr<SceneNode>& node : scene.GetRootNode().GetChildren()) {
            if (!node->IsGenerated()) {
                kept.nodes.push_back({node->GetName(), NodeSnapshot::Of(*node)});
            }
        }
        return kept;
    }

    SceneStateSnapshot SceneStateSnapshot::Capture(const SceneManager& scenes) {
        SceneStateSnapshot snapshot;
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            if (scene) {
                snapshot._scenes.push_back(Keep(*scene));
            }
        }
        if (const Scene* const active = scenes.GetActiveScene()) {
            snapshot._activeScene = active->GetName();
        }
        return snapshot;
    }

    SceneStateSnapshot SceneStateSnapshot::CaptureScene(const SceneManager& scenes, PoolString name) {
        SceneStateSnapshot snapshot;
        if (Scene* const scene = scenes.GetSceneByName(name)) {
            snapshot._scenes.push_back(Keep(*scene));
        }
        return snapshot;
    }

    bool SceneStateSnapshot::RestoreByName(SceneManager& scenes) const {
        bool complete = true;
        Vector<Scene*> found;
        for (const KeptScene& kept : _scenes) {
            Scene* const scene = scenes.GetSceneByName(kept.name);
            if (scene == nullptr) {
                LOG_ERROR("SceneStateSnapshot: scene '{}' is not loaded, so it is not restored", kept.name.CStr());
                complete = false;
            }
            found.push_back(scene);
        }
        for (Scene* const scene : found) {
            if (scene != nullptr) {
                RemoveTopLevelNodes(*scene);
            }
        }
        for (size_t i = 0; i < _scenes.size(); ++i) {
            if (found[i] == nullptr) {
                continue;
            }
            Vector<KeptNode> nodes;
            for (const KeptNode& node : _scenes[i].nodes) {
                nodes.push_back({node.name, node.snapshot.Reparented(found[i]->GetRootNode().GetRuntimeId())});
            }
            found[i]->RestoreOrigin(_scenes[i].origin);
            found[i]->SetCutByLimit(_scenes[i].cutByLimit);
            found[i]->SetUnloadedReferences(_scenes[i].unloaded);
            complete = RestoreNodes(*found[i], nodes) && complete;
            found[i]->PrepareForSave();
        }
        return complete;
    }

    bool SceneStateSnapshot::Restore(SceneManager& scenes) const {
        // Every old node goes before the first one comes back, so a component that is attached meets nothing of the state being left
        for (const KeptScene& kept : _scenes) {
            if (Scene* const scene = FindSceneOfRoot(scenes, kept.root)) {
                RemoveTopLevelNodes(*scene);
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
            scene->RestoreOrigin(kept.origin);
            scene->SetCutByLimit(kept.cutByLimit);
            scene->SetUnloadedReferences(kept.unloaded);
            complete = RestoreNodes(*scene, kept.nodes) && complete;
            scene->PrepareForSave();
        }
        scenes.SetActiveScene(_activeScene);
        return complete;
    }

    bool SceneStateSnapshot::RestoreNodes(Scene& scene, const Vector<KeptNode>& nodes) {
        bool complete = true;
        IntrusivePtr<SceneNode> previous;
        const Scene::ReferenceCheckHold hold(scene);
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
