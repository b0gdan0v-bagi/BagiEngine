// The way back of one ApplyToPrefab(): the node files to the history steps the apply started from, the instances it wrote from to their snapshots unless
// they were changed since, and so the other instances of the files where following those back would not do.

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/EditInternal.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Edit/InstanceOverrides.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr const char* kNothingToTakeBack = "there is nothing to take back";
        constexpr const char* kOtherScene = "the apply was made in another scene";
        constexpr const char* kFileMoved = "the node file changed since the apply";
        constexpr const char* kInstanceGone = "an instance the apply was made from is no longer in the scene: bring it back first";

        /// What an instance of a record comes back from
        struct PuttingBack {
            uint64_t id = 0;
            NodeSnapshot snapshot;
            PoolString changed;  // the name of an instance that keeps what it is now; empty for one that is taken back
            size_t depth = 0;    // of the live node below the root of the scene
            Scene* scene = nullptr;
            bool onlyIfDiffers = false;  // of an instance the apply was not made from: left alone when following the files gave it back
        };

        /// Whether the live instance of @p entry is what it is to be put back to
        bool HoldsItAlready(const PuttingBack& entry) {
            const AuthoredView authored(*entry.scene);
            const SceneNode* const live = FindNodeByRuntimeId(entry.scene->GetRootNode(), entry.id);
            return live == nullptr || live->GetParent() == nullptr || NodeSnapshot::Of(*live).HoldsSameContent(entry.snapshot);
        }

        size_t DepthOf(const SceneNode& node) {
            size_t depth = 0;
            for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
                ++depth;
            }
            return depth;
        }

        void CollectRuntimeIds(const SceneNode& node, Vector<uint64_t>& out) {
            out.push_back(node.GetRuntimeId());
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                CollectRuntimeIds(*child, out);
            }
        }

        /// Makes @p instance again from its snapshot where the live node of its runtime id stands; false, with the live node left there, when it could not be made
        bool PutBack(Scene& scene, uint64_t id, const NodeSnapshot& snapshot, Vector<String>& notes) {
            SceneNode* const live = FindNodeByRuntimeId(scene.GetRootNode(), id);
            if (live == nullptr || live->GetParent() == nullptr) {
                notes.push_back("an instance that the apply was made from is no longer in the scene");
                return false;
            }
            Vector<uint64_t> ids;
            CollectRuntimeIds(*live, ids);
            // Held until the new one stands: the destructors of its components must find the tree whole
            const IntrusivePtr<SceneNode> old(live);
            SceneNode* const parent = live->GetParent();
            const NodePlace place = BECore::PlaceOf(*live);
            parent->RemoveChild(live);
            if (snapshot.At(place).Restore(scene) == nullptr) {
                static_cast<void>(scene.InsertNode(old, parent, place.index));
                notes.push_back(Format("the instance '{}' could not be made again", old->GetName().ToStringView()));
                return false;
            }
            // Only now: the old node, put back after a failure, still holds the drawn values its records keep out of a save
            CoreManager::GetDrawWriteLedger().Forget(Span<const uint64_t>(ids.data(), ids.size()));
            return true;
        }

    }  // namespace

    Scene* FindLoadedScene(uint64_t root) {
        const SceneManager* const scenes = CoreManager::FindSceneManager();
        if (scenes == nullptr) {
            return nullptr;
        }
        for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
            if (scene && scene->GetRootNode().GetRuntimeId() == root) {
                return scene.Get();
            }
        }
        return nullptr;
    }

    Vector<String> PrefabApplyUndo::GetFiles() const {
        Vector<String> files;
        for (const File& file : _files) {
            files.push_back(String(file.ref.ToStringView()));
        }
        return files;
    }

    PrefabUndoResult InstanceOverrides::UndoApplyToPrefab(Scene& scene, PrefabApplyUndo& record, EditJournal& journal, ContentDocuments& documents, NodeFileSync& sync) {
        PrefabUndoResult result;
        if (record.Empty()) {
            result.error = kNothingToTakeBack;
            return result;
        }
        if (!CoreManager::GetPlaySession().IsEditing()) {
            result.error = kNotWhilePlaying;
            return result;
        }
        if (scene.GetRootNode().GetRuntimeId() != record._scene) {
            result.error = kOtherScene;
            return result;
        }
        // Everything is asked before anything is changed
        Vector<NodeFileDocument*> opened;
        for (const PrefabApplyUndo::File& file : record._files) {
            String why;
            NodeFileDocument* const document = OpenNodeFile(documents, file.ref, why);
            if (document == nullptr || document->PeekHistory().GetStepNumber() != file.after || !document->PeekHistory().FindPositionOf(file.before)) {
                result.error = Format("{}: {}", file.ref.ToStringView(), document == nullptr ? StringView(why) : StringView(kFileMoved));
                return result;
            }
            opened.push_back(document);
        }
        // What each instance comes back from is settled ahead of the files, which change it
        Vector<PuttingBack> puttingBack;
        {
            const AuthoredView authored(scene);
            for (const PrefabApplyUndo::Instance& instance : record._instances) {
                const SceneNode* const live = FindNodeByRuntimeId(scene.GetRootNode(), instance.id);
                if (live == nullptr || live->GetParent() == nullptr) {
                    const SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                    result.error = kInstanceGone;
                    result.retryable = history.IsBoundTo(scene) && history.GetSteps().CanUndo();
                    return result;
                }
                NodeSnapshot now = NodeSnapshot::Of(*live);
                const bool same = now.HoldsSameContent(instance.left);
                puttingBack.push_back({instance.id, same ? instance.snapshot.WithEditorFlagsOf(now) : eastl::move(now), same ? PoolString{} : live->GetName(), DepthOf(*live), &scene});
            }
        }
        for (const PrefabApplyUndo::Instance& other : record._others) {
            Scene* const there = FindLoadedScene(other.scene);
            if (there == nullptr) {
                continue;
            }
            const AuthoredView authored(*there);
            const SceneNode* const live = FindNodeByRuntimeId(there->GetRootNode(), other.id);
            if (live == nullptr || live->GetParent() == nullptr) {
                continue;
            }
            NodeSnapshot now = NodeSnapshot::Of(*live);
            const bool same = now.HoldsSameContent(other.left);
            // One that followed the apply and was changed since follows the file back, and keeps those changes as it does
            if (same || other.snapshot.HoldsSameContent(other.left)) {
                puttingBack.push_back({other.id, same ? other.snapshot.WithEditorFlagsOf(now) : eastl::move(now), same ? PoolString{} : live->GetName(), DepthOf(*live), there, true});
            }
        }
        // An instance inside another one comes back after it, which would else overwrite it
        eastl::insertion_sort(puttingBack.begin(), puttingBack.end(), [](const PuttingBack& left, const PuttingBack& right) { return left.depth < right.depth; });

        // The old files first: the instances are made from them. The last written goes back first, ahead of the nested files it was made with
        for (size_t i = opened.size(); i-- > 0;) {
            NodeFileDocument& document = *opened[i];
            String why;
            Vector<String> saved;
            if (const auto jumped = document.JumpTo(*document.PeekHistory().FindPositionOf(record._files[i].before)); !jumped) {
                why = jumped.error().message;
            } else if (document.RestoreFileText(record._files[i].text)) {
                // The bytes it had: the layout of the file, comments and spelling, are back too
            } else if (auto written = document.Save(); !written) {
                why = written.error().message;
            } else {
                saved = eastl::move(*written);
            }
            if (!why.empty()) {
                // What was taken back is put forward again, as far as it goes: a file must not be left half-way
                for (size_t back = i; back < opened.size(); ++back) {
                    const Optional<size_t> after = opened[back]->PeekHistory().FindPositionOf(record._files[back].after);
                    if (after && opened[back]->JumpTo(*after).has_value()) {
                        static_cast<void>(opened[back]->Save());
                    }
                }
                result.error = Format("{}: it could not be taken back: {}", record._files[i].ref.ToStringView(), why);
                result.files.clear();
                result.notes.clear();
                return result;
            }
            result.files.push_back(String(record._files[i].ref.ToStringView()));
            for (const String& note : saved) {
                result.notes.push_back(Format("{}: {}", record._files[i].ref.ToStringView(), note));
            }
        }
        result.replaced = sync.Apply();

        eastl::erase_if(puttingBack, [](const PuttingBack& entry) { return entry.onlyIfDiffers && HoldsItAlready(entry); });

        if (!puttingBack.empty()) {
            ScenesWillRestoreEvent::Emit();
            Vector<Scene*> restored;
            {
                Vector<Scene::ReferenceCheckHold> holds;
                holds.reserve(puttingBack.size());
                for (const PuttingBack& instance : puttingBack) {
                    holds.emplace_back(*instance.scene);
                }
                for (const PuttingBack& instance : puttingBack) {
                    if (PutBack(*instance.scene, instance.id, instance.snapshot, result.notes)) {
                        ++result.restored;
                        restored.push_back(instance.scene);
                        if (!instance.changed.Empty()) {
                            result.notes.push_back(Format("'{}' was changed after the apply: it keeps what it is now", instance.changed.ToStringView()));
                        }
                    }
                }
            }
            // The steps of a list address by index, which may name another element now
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            history.DropSteps();
            // A scene saved since the apply holds no override that has just come back
            for (Scene* const changed : restored) {
                history.MarkChangedOutside(*changed);
            }
            ScenesRestoredEvent::Emit();
        }
        for (const EditKey& key : record._forgotten) {
            journal.Add(key);
        }
        record = PrefabApplyUndo();
        return result;
    }

}  // namespace BECore
