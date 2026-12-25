// The way back of one ApplyToPrefab(): the node files to the history steps the apply started from, the instances it wrote from to their snapshots.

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
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    namespace {

        constexpr const char* kNothingToTakeBack = "there is nothing to take back";
        constexpr const char* kOtherScene = "the apply was made in another scene";
        constexpr const char* kFileMoved = "the node file changed since the apply";

        void CollectRuntimeIds(const SceneNode& node, Vector<uint64_t>& out) {
            out.push_back(node.GetRuntimeId());
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                CollectRuntimeIds(*child, out);
            }
        }

        /// Makes @p instance again from its snapshot where the live node of its runtime id stands; false when the node is gone or could not be made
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
            live->GetParent()->RemoveChild(live);
            scene.PrepareForSave();
            CoreManager::GetDrawWriteLedger().Forget(Span<const uint64_t>(ids.data(), ids.size()));
            if (snapshot.Restore(scene) == nullptr) {
                notes.push_back(Format("the instance '{}' could not be made again", old->GetName().ToStringView()));
                return false;
            }
            return true;
        }

    }  // namespace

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

        // The old files first: the instances are made from them
        for (size_t i = 0; i < opened.size(); ++i) {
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
                for (size_t back = 0; back <= i; ++back) {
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

        if (!record._instances.empty()) {
            ScenesWillRestoreEvent::Emit();
            {
                const Scene::ReferenceCheckHold hold(scene);
                for (const PrefabApplyUndo::Instance& instance : record._instances) {
                    result.restored += PutBack(scene, instance.id, instance.snapshot, result.notes) ? 1u : 0u;
                }
            }
            // The steps of a list address by index, which may name another element now
            CoreManager::GetSceneEditHistory().DropSteps();
            ScenesRestoredEvent::Emit();
        }
        for (const EditKey& key : record._forgotten) {
            journal.Add(key);
        }
        record = PrefabApplyUndo();
        return result;
    }

}  // namespace BECore
