#include "NodeFileSync.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Time/FrameDemand.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        using Changes = Vector<NodeFileImages::Change>;

        const NodeFileImages::Change* FindChange(const Changes& changes, StringView ref) {
            const auto found = eastl::find_if(changes.begin(), changes.end(), [ref](const NodeFileImages::Change& change) { return StringView(change.ref) == ref; });
            return found != changes.end() ? &*found : nullptr;
        }

        /// The first authored instance on every path down from @p parent: what a save writes as one reference, with all that is below it
        void CollectOuterInstances(const SceneNode& parent, Vector<IntrusivePtr<SceneNode>>& out) {
            for (const IntrusivePtr<SceneNode>& child : parent.GetChildren()) {
                if (child->IsGenerated()) {
                    continue;
                }
                if (child->GetSourceRef().Empty()) {
                    CollectOuterInstances(*child, out);
                } else {
                    out.push_back(child);
                }
            }
        }

        /// The node files of the authored instances at and below @p node, one entry per instance
        void CollectInstanceRefs(const SceneNode& node, Vector<PoolString>& out) {
            if (!node.GetSourceRef().Empty()) {
                out.push_back(node.GetSourceRef());
            }
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    CollectInstanceRefs(*child, out);
                }
            }
        }

        /// Whether a load of the node file @p ref through @p loader asks for a changed file, @p ref itself or one it nests
        bool LoadReadsChange(PoolString ref, NodeFileLoaderRef loader, const Changes& changes) {
            bool reads = false;
            const auto noting = [&](StringView asked, pugi::xml_document& out, String& error) {
                reads = reads || FindChange(changes, asked) != nullptr;
                return loader(asked, out, error);
            };
            pugi::xml_document bare;
            bare.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(ref.CStr());
            pugi::xml_document expanded;
            String unheard;
            static_cast<void>(ExpandNodeReference(bare.document_element(), noting, false, expanded, unheard));
            return reads;
        }

        /// Whether the scene history holds data that was read from a changed file, to bring back what is not in a scene
        bool HistoryHoldsStaleData(NodeFileLoaderRef before, NodeFileLoaderRef after, const Changes& changes) {
            Vector<PoolString> held;
            CoreManager::GetSceneEditHistory().CollectHeldSources(held);
            eastl::sort(held.begin(), held.end(), [](PoolString left, PoolString right) { return left.ToStringView() < right.ToStringView(); });
            held.erase(eastl::unique(held.begin(), held.end()), held.end());
            return eastl::any_of(held.begin(), held.end(), [&](PoolString ref) { return LoadReadsChange(ref, before, changes) || LoadReadsChange(ref, after, changes); });
        }

        /// Whether a changed file is part of @p instance, as it is, as its node file loaded or as it loads now
        bool IsConcerned(const SceneNode& instance, NodeFileLoaderRef before, NodeFileLoaderRef after, const Changes& changes) {
            Vector<PoolString> held;
            CollectInstanceRefs(instance, held);
            if (eastl::any_of(held.begin(), held.end(), [&changes](PoolString ref) { return FindChange(changes, ref.ToStringView()) != nullptr; })) {
                return true;
            }
            return LoadReadsChange(instance.GetSourceRef(), before, changes) || LoadReadsChange(instance.GetSourceRef(), after, changes);
        }

        /// Whether @p fresh holds fewer instances of some node file than @p old
        bool LacksInstanceOf(const SceneNode& old, const SceneNode& fresh) {
            Vector<PoolString> held;
            CollectInstanceRefs(old, held);
            Vector<PoolString> kept;
            CollectInstanceRefs(fresh, kept);
            return eastl::any_of(held.begin(), held.end(), [&](PoolString ref) { return eastl::count(kept.begin(), kept.end(), ref) < eastl::count(held.begin(), held.end(), ref); });
        }

        /**
         * @brief @p instance of @p scene made anew: its difference to the files of @p before, read with those of @p after
         *
         * Empty when it stays as it is: the new files give it the data it has, or it cannot take them, which a warning and a line of @p kept explain
         */
        IntrusivePtr<SceneNode> MakeAnew(Scene& scene, const SceneNode& instance, NodeFileLoaderRef before, NodeFileLoaderRef after, Vector<String>* kept) {
            const String what = Format("Node files: scene '{}': instance '{}' of '{}'", scene.GetName().CStr(), instance.GetName().CStr(), instance.GetSourceRef().CStr());
            const auto keeps = [&what, kept](StringView reason) {
                String line = Format("{} keeps its values: {}", what, reason);
                LOG_WARNING("{}", line);
                if (kept != nullptr) {
                    kept->push_back(eastl::move(line));
                }
                return IntrusivePtr<SceneNode>();
            };

            // As a save writes it where it stands
            pugi::xml_document written;
            pugi::xml_node list = written.append_child(kChildrenElementName.data());
            Vector<LostNodeLink> lost;
            if (instance.GetParent() == &scene.GetRootNode()) {
                String reason;
                if (!BuildNodeReference(instance, before, list, reason, {}, &lost)) {
                    return keeps(reason);
                }
            } else {
                AppendChildNodeElement(list, instance, before, {}, lost);
            }
            if (!lost.empty()) {
                return keeps(Format("'{}' cannot be said as a reference to its node file: {}", lost.front().node->GetName().CStr(), lost.front().reason));
            }

            pugi::xml_document expanded;
            String error;
            Vector<String> warnings;
            NestedNodeFindings nested;
            if (!ExpandNodeReference(list.first_child(), after, true, expanded, error, &warnings, &nested)) {
                return keeps(Format("what it overrides does not apply to the new node files: {}", error));
            }
            // Made anew it would lack what was cut
            if (nested.cutByLimit) {
                return keeps(Format("the new node files are past a size or nesting limit: {}", nested.errors.front()));
            }
            IntrusivePtr<SceneNode> fresh = DeserializeNode(expanded.document_element(), what);
            if (!nested.errors.empty() && LacksInstanceOf(instance, *fresh)) {
                return keeps(Format("the new node files drop a nested instance: {}", nested.errors.front()));
            }
            const bool changes = !HoldsSameData(instance, *fresh);
            // Else the node made anew would lack what was authored. A skipped removal is not among these: what it would take out is gone
            if (changes && !nested.skippedWrites.empty()) {
                return keeps(Format("the new node files have no place for what it overrides: {}", nested.skippedWrites.front()));
            }
            for (const String& message : nested.errors) {
                LOG_ERROR("{}: {}", what, message);
            }
            for (const Vector<String>* messages : {&warnings, &nested.warnings}) {
                for (const String& message : *messages) {
                    LOG_WARNING("{}: {}", what, message);
                }
            }
            return changes ? fresh : IntrusivePtr<SceneNode>();
        }

        struct Replacement {
            IntrusivePtr<Scene> scene;
            IntrusivePtr<SceneNode> old;
            IntrusivePtr<SceneNode> fresh;
            SceneNode* parent = nullptr;   // an inline node or the root, which stay
            IntrusivePtr<SceneNode> next;  // the first authored node behind `old` that stays: `fresh` goes ahead of it
            size_t index = 0;              // where `old` stood, the place of `fresh` when there is no such node
        };

        /// Whether a changed file is part of an instance of @p scene
        bool PlanScene(Scene& scene, NodeFileLoaderRef before, NodeFileLoaderRef after, const Changes& changes, Vector<Replacement>& out, Vector<String>* kept) {
            Vector<IntrusivePtr<SceneNode>> instances;
            CollectOuterInstances(scene.GetRootNode(), instances);
            eastl::erase_if(instances, [&](const IntrusivePtr<SceneNode>& instance) { return !IsConcerned(*instance, before, after, changes); });
            if (instances.empty()) {
                return false;
            }
            // The difference of an instance is what was authored, so what a draw wrote into it goes with the old objects
            const AuthoredView authored(scene);
            for (const IntrusivePtr<SceneNode>& instance : instances) {
                if (IntrusivePtr<SceneNode> fresh = MakeAnew(scene, *instance, before, after, kept)) {
                    out.push_back({IntrusivePtr<Scene>(&scene), instance, eastl::move(fresh)});
                }
            }
            return true;
        }

        /// A scene a changed file is part of
        struct Concerned {
            IntrusivePtr<Scene> scene;
            bool savedMeansOther = false;  // what its saved `<scene>` loads as has changed with the files
        };

        /// Appends to @p document a `<SceneManager>` that holds alone the `<scene>` @p scene was loaded from or last saved as; none for a scene without one
        pugi::xml_node AppendSource(const Scene& scene, pugi::xml_document& document) {
            const StringView text = scene.GetSourceElement();
            pugi::xml_document source;
            if (text.empty() || !source.load_buffer(text.data(), text.size())) {
                return {};
            }
            pugi::xml_node root = document.append_child("SceneManager");
            root.append_child("scenes").append_copy(source.document_element());
            return root;
        }

        /// What the saved `<scene>` of @p scene loads as through @p loader, as text
        String SavedMeaning(const Scene& scene, NodeFileLoaderRef loader) {
            pugi::xml_document document;
            const pugi::xml_node root = AppendSource(scene, document);
            if (!root) {
                return {};
            }
            static_cast<void>(ExpandNodeReferences(root, loader));
            return XmlFieldDiff::CompactText(root);
        }

        /// Whether a save of @p scene would leave its saved `<scene>` as it is, so that this element still loads as the scene
        bool SavesAsItsSource(Scene& scene, const NodeFileLoader& loader) {
            pugi::xml_document document;
            const pugi::xml_node root = AppendSource(scene, document);
            if (!root) {
                return true;
            }
            const String source = XmlFieldDiff::CompactText(root);
            const AuthoredView authored(scene);
            return WriteSceneToConfig(root, scene, &loader, nullptr, nullptr, "Node files") && XmlFieldDiff::CompactText(root) == source;
        }

        /**
         * @brief Marks the scenes whose file no longer says what they hold: an override written with the node file's own value pins it in the file while the
         * instance follows, and so does an instance that had to keep its values
         */
        void MarkStale(const Vector<Concerned>& concerned, const NodeFileLoader& loader) {
            // A Play's scenes are thrown away; its Stop asks for the files again
            if (!CoreManager::GetPlaySession().IsEditing()) {
                return;
            }
            SceneEditHistory& history = CoreManager::GetSceneEditHistory();
            for (const Concerned& one : concerned) {
                // An unsaved scene may reach its saved point by an undo, which then stands for a file that has come to mean something else
                if (history.IsDirty(*one.scene) ? one.savedMeansOther : !SavesAsItsSource(*one.scene, loader)) {
                    history.MarkChangedOutside(*one.scene);
                }
            }
        }

        void CollectRuntimeIds(const SceneNode& node, Vector<uint64_t>& out) {
            out.push_back(node.GetRuntimeId());
            for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
                CollectRuntimeIds(*child, out);
            }
        }

        void Replace(Vector<Replacement>& replacements) {
            const auto isReplaced = [&replacements](const SceneNode& node) {
                return eastl::any_of(replacements.begin(), replacements.end(), [&node](const Replacement& one) { return one.old.Get() == &node; });
            };
            Vector<uint64_t> replaced;
            for (Replacement& one : replacements) {
                one.parent = one.old->GetParent();
                one.index = PlaceOf(*one.old).index;
                const auto& siblings = one.parent->GetChildren();
                const auto next = eastl::find_if(siblings.begin() + static_cast<ptrdiff_t>(one.index) + 1, siblings.end(),
                                                 [&isReplaced](const IntrusivePtr<SceneNode>& node) { return !node->IsGenerated() && !isReplaced(*node); });
                if (next != siblings.end()) {
                    one.next = *next;
                }
                NodeSnapshot::HandOver(*one.old, *one.fresh);
                CollectRuntimeIds(*one.old, replaced);
            }
            // Every old node goes before the first new one comes, so a component that is attached meets nothing of the old state
            for (Replacement& one : replacements) {
                one.parent->RemoveChild(one.old.Get());
            }
            // A Play's nodes are thrown away at its Stop: the records are of the captured scenes, which come back under the same ids
            if (CoreManager::GetPlaySession().IsEditing()) {
                CoreManager::GetDrawWriteLedger().Forget(replaced);
            }
            for (Replacement& one : replacements) {
                // Released only now: the destructors of its components must find the tree whole
                one.old.Reset();
            }
            // The new nodes go in one at a time and may name each other
            Vector<Scene::ReferenceCheckHold> holds;
            holds.reserve(replacements.size());
            for (const Replacement& one : replacements) {
                holds.emplace_back(*one.scene);
            }
            for (Replacement& one : replacements) {
                const size_t index = one.next && one.next->GetParent() == one.parent ? PlaceOf(*one.next).index : one.index;
                if (!one.scene->InsertNode(one.fresh, one.parent, index)) {
                    LOG_ERROR("Node files: scene '{}': node '{}' made anew cannot be put back", one.scene->GetName().CStr(), one.fresh->GetName().CStr());
                }
                one.scene->PrepareForSave();
            }
        }

    }  // namespace

    NodeFileSync::NodeFileSync(NodeFileImages& images) : _images(images) {
        Subscribe<ConfigEvents::ConfigChangedEvent, &NodeFileSync::OnConfigChanged>(this);
        Subscribe<ScenesCapturedEvent, &NodeFileSync::OnScenesCaptured>(this);
        Subscribe<ScenesWillRestoreEvent, &NodeFileSync::OnScenesWillRestore>(this);
        Subscribe<ScenesRestoredEvent, &NodeFileSync::OnScenesRestored>(this);
    }

    void NodeFileSync::StartWatching(FileWatcher& watcher) {
        _watch = watcher.WatchFolder(PoolString(MountPoints::config).ToStringView(), [this](FileChange&) { Request(); }, "NodeFileSync");
    }

    void NodeFileSync::Request() {
        _requested = true;
        CoreManager::GetFrameDemand().Request();
    }

    void NodeFileSync::OnConfigChanged(const ConfigEvents::ConfigChangedEvent& /*event*/) {
        Request();
    }

    void NodeFileSync::OnScenesCaptured() {
        _imagesAtPlay.clear();
    }

    void NodeFileSync::OnScenesWillRestore() {
        const PlaySession& session = CoreManager::GetPlaySession();
        if (session.IsStopping() || session.IsRestarting()) {
            // The scenes come back as made from these; the request after the restore takes the files into them
            _images.Take(eastl::move(_imagesAtPlay));
        }
    }

    void NodeFileSync::OnScenesRestored() {
        Request();
    }

    void NodeFileSync::KeepImagesAtPlay(const Vector<NodeFileImages::Change>& changes) {
        for (const NodeFileImages::Change& change : changes) {
            if (FindChange(_imagesAtPlay, change.ref) != nullptr) {
                continue;
            }
            if (Optional<NodeFileImages::Change> image = _images.CopyImage(change.ref)) {
                _imagesAtPlay.push_back(eastl::move(*image));
            }
        }
    }

    void NodeFileSync::Update() {
        if (_requested) {
            _requested = false;
            Apply();
        }
    }

    size_t NodeFileSync::Apply(Vector<String>* kept) {
        Changes changes;
        _images.CollectChanges(changes);
        if (changes.empty()) {
            return 0;
        }
        BE_PROFILE_SCOPE("NodeFileSync::Apply");
        if (!CoreManager::GetPlaySession().IsEditing()) {
            KeepImagesAtPlay(changes);
        }
        const auto before = [this](StringView ref, pugi::xml_document& out, String& error) { return _images.Load(ref, out, error); };
        const auto after = [this, &changes](StringView ref, pugi::xml_document& out, String& error) {
            if (const NodeFileImages::Change* const change = FindChange(changes, ref)) {
                out.reset(*change->document);
                return true;
            }
            return _images.Load(ref, out, error);
        };

        // Every new node before the first replacement: each is made against the scenes as they were
        Vector<Replacement> replacements;
        Vector<Concerned> concerned;
        if (const SceneManager* const scenes = CoreManager::FindSceneManager()) {
            for (const IntrusivePtr<Scene>& scene : scenes->GetScenes()) {
                if (scene && PlanScene(*scene, before, after, changes, replacements, kept)) {
                    concerned.push_back({scene, SavedMeaning(*scene, before) != SavedMeaning(*scene, after)});
                }
            }
        }
        if (replacements.empty()) {
            // Asked ahead of Take(): the loads need both sides
            const bool stale = HistoryHoldsStaleData(before, after, changes);
            _images.Take(eastl::move(changes));
            if (stale) {
                // Brought back, the old values would be written as overrides of the new file
                CoreManager::GetSceneEditHistory().DropSteps();
                LOG_INFO("Node files: the undo history is dropped: it holds removed content of a changed file");
            }
            MarkStale(concerned, _images.MakeLoader());
            return 0;
        }

        ScenesWillRestoreEvent::Emit();
        _images.Take(eastl::move(changes));
        Replace(replacements);
        // The steps of a list address by index, which may name another element now
        CoreManager::GetSceneEditHistory().DropSteps();
        MarkStale(concerned, _images.MakeLoader());
        ScenesRestoredEvent::Emit();
        _requested = false;  // by the event above: what changed is taken in
        LOG_INFO("Node files: {} instance(s) made anew from changed files", replacements.size());
        return replacements.size();
    }

}  // namespace BECore
