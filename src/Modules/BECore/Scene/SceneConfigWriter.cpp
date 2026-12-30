#include "SceneConfigWriter.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneUnloadedReferences.h>

namespace BECore {

    namespace {

        constexpr StringView kNameAttribute = "name";
        constexpr const char* kTypeAttribute = "type";
        constexpr const char* kScenesElement = "scenes";
        constexpr const char* kSceneElement = "scene";
        constexpr const char* kRewrittenNote = "the scene was rewritten whole: its element in the file cannot be edited to load as the scene does";
        constexpr const char* kNoLoaderReason = "no node file loader was given";
        constexpr StringView kPlayingReason = "the app is playing and the scene holds what it did to it: Stop first";
        constexpr StringView kCookedReason = "SceneConfig is a cooked file, which is read only";
        constexpr StringView kNoConfigReason = "there is no SceneConfig";
        constexpr StringView kShiftedReason = "the origin of the scene was shifted, so its positions are not the places a file holds";
        constexpr StringView kChangedConfigReason = "SceneConfig changed on disk since it was read";
        constexpr StringView kGoneConfigReason = "SceneConfig was deleted or moved on disk: save again to write it anew";
        constexpr StringView kChangedSceneReason = "the scene changed on disk since it was loaded";
        constexpr StringView kCutSceneReason = "the scene in the file holds content past a size or nesting limit, which a save would drop: the log says what";
        constexpr StringView kTooDeepSceneReason = "the scene would be nested deeper than a content file may be";
        constexpr StringView kTooBigSceneReason = "the scene would be over the size a content file may have";
        constexpr StringView kLoadedCutReason = "the scene was built without content past a size or nesting limit, which a save would drop: load the scene again";

        /// The reason of a refusal of ConfigManager::CheckSave
        StringView RefusalReason(ConfigDiskState state) {
            return state == ConfigDiskState::Gone ? kGoneConfigReason : kChangedConfigReason;
        }

        /// Calls @p visit for the topmost authored node of every subtree whose parent was made at run time (that parent is not written, so neither is the node),
        /// without entering a node @p skip answers true for
        void ForEachOrphan(const SceneNode& node, bool underGenerated, FunctionRef<bool(const SceneNode&)> skip, FunctionRef<void(const SceneNode&)> visit) {
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated() && underGenerated) {
                    visit(*child);
                } else if (!skip(*child)) {
                    ForEachOrphan(*child, child->IsGenerated(), skip, visit);
                }
            }
        }

        void NoteOrphans(const SceneNode& root, Vector<SceneWriteNote>& notes) {
            const auto everywhere = [](const SceneNode&) { return false; };
            const auto note = [&notes](const SceneNode& node) {
                notes.push_back({SceneWriteNoteKind::NotSaved, &node, Format("node '{}': not saved, its parent was made at run time", node.GetName().CStr())});
            };
            ForEachOrphan(root, false, everywhere, note);
        }

        /// The `<scene>` of @p scenesEl whose `name` is @p name, or an invalid node
        pugi::xml_node FindInScenes(pugi::xml_node scenesEl, StringView name) {
            for (pugi::xml_node el = scenesEl.child(kSceneElement); el; el = el.next_sibling(kSceneElement)) {
                if (StringView{el.attribute("name").as_string()} == name) {
                    return el;
                }
            }
            return {};
        }

        /// One top-level node into @p nodesEl: an instance of a node file as its `<node ref>` with the overrides, any other node (and an instance that
        /// cannot be written that way, with a note) inline. The instances below it get a note where their link is not kept
        void AppendNode(pugi::xml_node nodesEl, const SceneNode& node, NodeFileLoaderRef loader, Vector<SceneWriteNote>* notes) {
            const auto note = [notes](SceneWriteNoteKind kind, const SceneNode& about, StringView reason) {
                if (notes) {
                    notes->push_back({kind, &about, Format("node '{}': written inline, {}", about.GetName().CStr(), reason)});
                }
            };
            Vector<LostNodeLink> lost;
            String reason;
            if (node.GetSourceRef().Empty() || !BuildNodeReference(node, loader, nodesEl, reason, {}, &lost)) {
                if (!node.GetSourceRef().Empty()) {
                    note(SceneWriteNoteKind::WrittenInline, node, reason);
                }
                AppendInlineNodeElement(nodesEl, node, loader, {}, lost);
            }
            for (const LostNodeLink& link : lost) {
                note(SceneWriteNoteKind::NestedLink, *link.node, link.reason);
            }
        }

        /// Why an instance that @p notes say is written inline would lose what its node file nests; empty when none would
        String FindLossOfInlineInstance(Span<const SceneWriteNote> notes, NodeFileLoaderRef loader) {
            for (const SceneWriteNote& note : notes) {
                const bool isInline = note.kind == SceneWriteNoteKind::WrittenInline || note.kind == SceneWriteNoteKind::NestedLink;
                if (!isInline || note.node->GetSourceRef().Empty()) {
                    continue;
                }
                pugi::xml_document bare;
                bare.append_child(kNodeElementName.data()).append_attribute(kNodeRefAttribute.data()).set_value(note.node->GetSourceRef().CStr());
                pugi::xml_document expanded;
                String error;
                NestedNodeFindings nested;
                if (ExpandNodeReference(bare.document_element(), loader, false, expanded, error, nullptr, &nested) && !nested.errors.empty()) {
                    return Format("node '{}' would be written inline, without what node file '{}' nests and does not load: {}", note.node->GetName().CStr(), note.node->GetSourceRef().CStr(),
                                  nested.errors.front());
                }
            }
            return {};
        }

        /// Why @p scene, written as @p notes say, would lose a reference it was built without, whatever the file holds; empty when it would not
        String FindLossOfUnloaded(const Scene& scene, Span<const SceneWriteNote> notes, NodeFileLoaderRef loader) {
            if (const UnloadedReference* reference = FindReferenceThatLoadsNow(scene.GetUnloadedReferences(), loader)) {
                const String file = reference->chain.empty() ? String() : Format(" in node file '{}'", reference->chain.back());
                return Format("node reference '{}'{} loads now, but the scene was built without it: load the scene again", reference->ref, file);
            }
            return FindLossOfInlineInstance(notes, loader);
        }

        /// The reason of a refusal for @p lost, a reference of the file that the patch of the scene cannot keep
        String LostReason(const UnloadedReference& lost) {
            return Format("node reference '{}' did not load, and what holds it in the file would be moved, removed or written anew: {}", lost.ref, lost.reason);
        }

        /// Appends to @p parent the `<scene>` of @p scene in the normal form, without its `<nodes>`
        pugi::xml_node AppendSceneFields(pugi::xml_node parent, const Scene& scene) {
            pugi::xml_node sceneEl = parent.append_child(kSceneElement);
            sceneEl.append_attribute(kTypeAttribute).set_value(scene.GetTypeMeta().typeName.data());

            // The attributes of the serialized scene and its other children (`viewVariants`) are taken. Its <nodes> child is left behind
            // on purpose: Serialize writes every node with its `type` and every default, and the file keeps its shorter shape (AppendNodeElement)
            XmlSerializer s;
            scene.Serialize(s);
            const auto& srcRoot = s.GetRootNode();
            // A default scene of the class serializes the attributes of an unedited one: an attribute that has the same value there loads as that value, so the
            // file leaves it out
            IntrusivePtr<Scene> defaults = AbstractFactory<Scene>::GetInstance().Create(scene.GetTypeMeta().typeName);
            if (!defaults) {
                defaults = New<Scene>();
            }
            XmlSerializer defaultSerializer;
            defaults->Serialize(defaultSerializer);
            const auto& defaultRoot = defaultSerializer.GetRootNode();
            for (auto attr = srcRoot.first_attribute(); attr; attr = attr.next_attribute()) {
                const bool alwaysWritten = StringView{attr.name()} == kNameAttribute;
                const pugi::xml_attribute defaultAttr = defaultRoot.attribute(attr.name());
                if (!alwaysWritten && defaultAttr && StringView{defaultAttr.value()} == StringView{attr.value()}) {
                    continue;
                }
                sceneEl.append_attribute(attr.name()).set_value(attr.value());
            }
            for (auto child = srcRoot.first_child(); child; child = child.next_sibling()) {
                if (StringView{child.name()} != kNodesElementName) {
                    sceneEl.append_copy(child);
                }
            }
            return sceneEl;
        }

        /**
         * @brief Appends to @p parent the normal form of what @p fileNode, a node element of a scene file, loads as: the node it makes, written as a live one
         *
         * The node of `<nodes>` is written as a top-level one, any other as a child. References are expanded wherever they stand, as the loader
         * does. Nothing is attached, so no scene changes.
         *
         * @return false when it loads as nothing: a reference that cannot be used
         */
        bool AppendFileNode(pugi::xml_node parent, pugi::xml_node fileNode, NodeFileLoaderRef loader, StringView what) {
            const IntrusivePtr<SceneNode> node = LoadFileNode(fileNode, loader, {}, what);
            if (!node) {
                return false;
            }
            if (StringView{fileNode.parent().name()} == kNodesElementName) {
                AppendNode(parent, *node, loader, nullptr);
            } else {
                Vector<LostNodeLink> unheard;
                AppendChildNodeElement(parent, *node, loader, {}, unheard);
            }
            return true;
        }

        /// The fields of @p sceneEl, without its nodes, as a load of it reads them
        IntrusivePtr<Scene> ReadSceneFields(pugi::xml_node sceneEl) {
            return ReadSceneFieldsDetached(sceneEl, DiagnosticsMode::Off).scene;
        }

        /// Appends to @p parent the normal form of what the `<scene>` @p sceneEl of a file loads as
        pugi::xml_node AppendLoadedScene(pugi::xml_node parent, pugi::xml_node sceneEl, NodeFileLoaderRef loader, StringView what) {
            pugi::xml_node out = AppendSceneFields(parent, *ReadSceneFields(sceneEl));
            pugi::xml_node nodesEl = out.append_child(kNodesElementName.data());
            const pugi::xml_node fileNodes = sceneEl.child(kNodesElementName.data());
            // A load makes a node of every element here, whatever its name
            for (const pugi::xml_node node : fileNodes.children()) {
                if (node.type() == pugi::node_element) {
                    AppendFileNode(nodesEl, node, loader, what);
                }
            }
            return out;
        }

        /// Edits @p sceneEl, a `<scene>` of a file, so that it loads as the normal form @p current; false when the result does not, and @p sceneEl is then of no use
        bool PatchToLoadAs(pugi::xml_node sceneEl, pugi::xml_node current, NodeFileLoaderRef loader, StringView what) {
            pugi::xml_document loaded;
            const pugi::xml_node base = AppendSceneFields(loaded, *ReadSceneFields(sceneEl));
            if (StringView{base.attribute(kTypeAttribute).value()} != current.attribute(kTypeAttribute).value()) {
                return false;
            }
            PatchSceneElement(sceneEl, current, base, [&](pugi::xml_node fileNode, pugi::xml_node out) { return AppendFileNode(out, fileNode, loader, what); });

            // The patch reads the file as the writers spell it, the loader may take more: only its own reading says that nothing is lost
            pugi::xml_document result;
            return XmlFieldDiff::CompactText(AppendLoadedScene(result, sceneEl, loader, what)) == XmlFieldDiff::CompactText(current);
        }

        /// Whether a load of @p sceneEl, the `<scene>` of the file, drops something for a size or nesting limit. The errors of the load are then logged
        bool LoadsCutByLimit(pugi::xml_node sceneEl, NodeFileLoaderRef nodeFiles) {
            if (!sceneEl) {
                return false;
            }
            // At the depth it has in the file
            pugi::xml_document document;
            pugi::xml_node root = document.append_child("SceneManager");
            root.append_child(kScenesElement).append_copy(sceneEl);
            const NodeExpansion expansion = ExpandNodeReferences(root, nodeFiles);
            if (!expansion.cutByLimit) {
                return false;
            }
            for (const String& error : expansion.errors) {
                LOG_ERROR("Scene save: {}", error);
            }
            return true;
        }

        /// Appends the text of @p collected to @p notes and the notes themselves to @p details, where each is given
        void HandOutNotes(Vector<SceneWriteNote>& collected, Vector<String>* notes, Vector<SceneWriteNote>* details) {
            for (SceneWriteNote& note : collected) {
                if (notes) {
                    notes->push_back(note.text);
                }
                if (details) {
                    details->push_back(eastl::move(note));
                }
            }
        }

    }  // namespace

    pugi::xml_node FindSceneElement(pugi::xml_node configRoot, StringView sceneName) {
        return FindInScenes(configRoot.child(kScenesElement), sceneName);
    }

    void NoteSceneSources(SceneManager& scenes, pugi::xml_node configRoot) {
        for (const IntrusivePtr<Scene>& scene : scenes.GetScenes()) {
            scene->SetSourceElement(XmlFieldDiff::CompactText(FindSceneElement(configRoot, scene->GetName().ToStringView())));
        }
    }

    bool SceneSourceChanged(const ConfigManager& configs, const Scene& scene) {
        const StringView source = scene.GetSourceElement();
        if (source.empty()) {
            return false;
        }
        const XmlNode root = configs.GetConfig(ConfigNames::scene);
        return XmlFieldDiff::CompactText(FindSceneElement(root.GetPugiNode(), scene.GetName().ToStringView())) != source;
    }

    bool SameSceneFields(const Scene& first, const Scene& second) {
        pugi::xml_document document;
        const pugi::xml_node firstFields = AppendSceneFields(document, first);
        const pugi::xml_node secondFields = AppendSceneFields(document, second);
        return XmlFieldDiff::CompactText(firstFields) == XmlFieldDiff::CompactText(secondFields);
    }

    bool WriteSceneToConfig(pugi::xml_node configRoot, Scene& scene, const NodeFileLoader* loader, Vector<String>* notes, Vector<SceneWriteNote>* details, StringView logName) {
        if (!configRoot) {
            return false;
        }
        const NodeFileLoader noLoader = MakeFailingNodeLoader(kNoLoaderReason);
        const NodeFileLoaderRef files = loader ? NodeFileLoaderRef(*loader) : NodeFileLoaderRef(noLoader);

        scene.PrepareForSave();

        pugi::xml_node scenesEl = configRoot.child(kScenesElement);
        Vector<SceneWriteNote> collected;
        const auto refuse = [&](String reason) {
            collected.push_back({SceneWriteNoteKind::Refused, nullptr, eastl::move(reason)});
            HandOutNotes(collected, notes, details);
            return false;
        };

        // The normal form: what is appended for a new scene, and what the element of the file has to load as
        pugi::xml_document normal;
        pugi::xml_node current = AppendSceneFields(normal, scene);
        pugi::xml_node nodesEl = current.append_child(kNodesElementName.data());
        for (const auto& nodePtr : scene.GetRootNode().GetChildren()) {
            if (!nodePtr->IsGenerated()) {
                AppendNode(nodesEl, *nodePtr.Get(), files, &collected);
            }
        }
        NoteOrphans(scene.GetRootNode(), collected);
        if (String reason = FindLossOfUnloaded(scene, collected, files); !reason.empty()) {
            return refuse(eastl::move(reason));
        }

        const pugi::xml_node oldEl = FindInScenes(scenesEl, scene.GetName().CStr());
        if (!oldEl) {
            (scenesEl ? scenesEl : configRoot.append_child(kScenesElement)).append_copy(current);
        } else {
            // A copy is edited and takes the place of the element only when it holds, so the document is never left half patched
            pugi::xml_document edited;
            const pugi::xml_node patched = edited.append_copy(oldEl);
            HeldReferences held;
            held.TakeOut(patched, scene.GetUnloadedReferences());
            const bool holds = PatchToLoadAs(patched, current, files, Format("{}: scene '{}'", logName, scene.GetName().CStr()));
            // The normal form has no element for what did not load, so a whole rewrite loses all of them
            if (const UnloadedReference* lost = holds ? held.PutBack(patched, collected) : held.GetFirst()) {
                return refuse(LostReason(*lost));
            }
            if (!holds) {
                collected.push_back({SceneWriteNoteKind::RewrittenWhole, nullptr, String(kRewrittenNote)});
            }
            scenesEl.insert_copy_before(holds ? patched : current, oldEl);
            scenesEl.remove_child(oldEl);
        }
        HandOutNotes(collected, notes, details);
        return true;
    }

    size_t CountAuthoredNodesLeftOut(const SceneNode& root) {
        // What a generated instance of a node file holds is read from that file, not flagged generated, and made again by whoever made the instance
        const auto madeInstance = [](const SceneNode& node) { return node.IsGenerated() && !node.GetSourceRef().Empty(); };
        size_t count = 0;
        const auto add = [&count](const SceneNode&) { ++count; };
        ForEachOrphan(root, false, madeInstance, add);
        return count;
    }

    std::expected<Vector<String>, StringView> SaveSceneToConfig(ConfigManager& configs, Scene& scene, SceneSaveMode mode) {
        NodeFileImages& images = CoreManager::GetNodeFileImages();
        const NodeFileLoader nodeFiles = &configs.GetFileSystem() == &images.GetFileSystem() ? images.MakeLoader() : MakeFileSystemNodeLoader(configs.GetFileSystem());
        return SaveSceneToConfig(configs, scene, nodeFiles, mode);
    }

    std::expected<Vector<String>, StringView> SaveSceneToConfig(ConfigManager& configs, Scene& scene, const NodeFileLoader& nodeFiles, SceneSaveMode mode) {
        if (CoreManager::GetPlaySession().IsSaveBlocked()) {
            return std::unexpected(kPlayingReason);
        }
        if (configs.IsBinaryConfig(ConfigNames::scene)) {
            return std::unexpected(kCookedReason);
        }
        if (scene.GetOrigin() != Vec3d{}) {
            return std::unexpected(kShiftedReason);
        }
        XmlNode root = configs.GetConfig(ConfigNames::scene);
        // Before the writer patches the cached document, which a refused save leaves as it is
        if (root && mode == SceneSaveMode::Compare) {
            if (const Optional<ConfigDiskState> state = configs.CheckSave(ConfigNames::scene)) {
                return std::unexpected(RefusalReason(*state));
            }
            if (SceneSourceChanged(configs, scene)) {
                LOG_ERROR("Scene save: scene '{}' changed on disk since it was loaded, nothing is written", scene.GetName().CStr());
                return std::unexpected(kChangedSceneReason);
            }
        }
        const StringView name = scene.GetName().ToStringView();
        // What a limit cut at the load is not in the scene, and the writer would take that for a removal
        if (LoadsCutByLimit(FindSceneElement(root.GetPugiNode(), name), nodeFiles)) {
            return std::unexpected(kCutSceneReason);
        }
        // The files may load whole by now: what the scene was built without is still not in it
        if (scene.IsCutByLimit()) {
            LOG_ERROR("Scene save: scene '{}' is not written: {}", scene.GetName().CStr(), kLoadedCutReason);
            return std::unexpected(kLoadedCutReason);
        }
        pugi::xml_document kept;
        const pugi::xml_node before = kept.append_copy(FindSceneElement(root.GetPugiNode(), name));
        if (!root) {
            return std::unexpected(kNoConfigReason);
        }
        Vector<String> notes;
        Vector<SceneWriteNote> details;
        bool written = false;
        {
            const AuthoredView authored(scene);
            written = WriteSceneToConfig(root.GetPugiNode(), scene, &nodeFiles, &notes, &details);
        }
        if (!written) {
            // The last note of a refused write says why
            const StringView reason = scene.SetSaveRefusal(details.back().text);
            LOG_ERROR("Scene save: scene '{}' is not written: {}", scene.GetName().CStr(), reason);
            return std::unexpected(reason);
        }
        for (const String& note : notes) {
            LOG_WARNING("Scene save: scene '{}': {}", scene.GetName().CStr(), note);
        }
        const pugi::xml_node element = FindSceneElement(root.GetPugiNode(), name);
        // Back to what the file holds, or the next save would take the patch for a change on disk
        const auto putBack = [&element, &before]() {
            if (before) {
                element.parent().insert_copy_before(before, element);
            }
            RemoveSubtree(element);
        };
        if (FindTooDeepElement(root.GetPugiNode())) {
            putBack();
            LOG_ERROR("Scene save: scene '{}' is not written: it would be nested deeper than {} elements", scene.GetName().CStr(), ReaderLimits::kMaxXmlNesting);
            return std::unexpected(kTooDeepSceneReason);
        }
        if (XmlDocument::CanonicalSize(root.GetPugiNode()) > ReaderLimits::kMaxXmlDocumentBytes) {
            putBack();
            LOG_ERROR("Scene save: scene '{}' is not written: the file would be over {} bytes", scene.GetName().CStr(), ReaderLimits::kMaxXmlDocumentBytes);
            return std::unexpected(kTooBigSceneReason);
        }
        // Taken before the save: a listener of its event may read the config again
        String source = XmlFieldDiff::CompactText(element);
        const bool overwrite = mode == SceneSaveMode::Overwrite;
        if (!(overwrite ? configs.SaveConfigOverDisk(ConfigNames::scene) : configs.SaveConfig(ConfigNames::scene))) {
            putBack();
            return std::unexpected(kSceneWriteFailedReason);
        }
        scene.SetSourceElement(std::move(source));
        return notes;
    }

    std::expected<void, StringView> RemoveSceneFromConfig(ConfigManager& configs, StringView sceneName) {
        if (CoreManager::GetPlaySession().IsSaveBlocked()) {
            return std::unexpected(kPlayingReason);
        }
        if (configs.IsBinaryConfig(ConfigNames::scene)) {
            return std::unexpected(kCookedReason);
        }
        const XmlNode root = configs.GetConfig(ConfigNames::scene);
        if (!root) {
            return std::unexpected(kNoConfigReason);
        }
        const pugi::xml_node element = FindSceneElement(root.GetPugiNode(), sceneName);
        if (!element) {
            return {};
        }
        if (const Optional<ConfigDiskState> state = configs.CheckSave(ConfigNames::scene)) {
            return std::unexpected(RefusalReason(*state));
        }
        // A copy and the place, to put the element back when the write fails: the document is the cached one, which the next save writes
        pugi::xml_document kept;
        const pugi::xml_node copy = kept.append_copy(element);
        pugi::xml_node scenesEl = element.parent();
        const pugi::xml_node next = element.next_sibling();
        scenesEl.remove_child(element);
        if (configs.SaveConfig(ConfigNames::scene)) {
            return {};
        }
        if (next) {
            scenesEl.insert_copy_before(copy, next);
        } else {
            scenesEl.append_copy(copy);
        }
        return std::unexpected(kSceneWriteFailedReason);
    }

}  // namespace BECore
