#include "SceneConfigWriter.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneDetachedRead.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        constexpr StringView kNameAttribute = "name";
        constexpr const char* kTypeAttribute = "type";
        constexpr const char* kScenesElement = "scenes";
        constexpr const char* kSceneElement = "scene";
        constexpr const char* kRewrittenNote = "the scene was rewritten whole: its element in the file cannot be edited to load as the scene does";
        constexpr const char* kNoLoaderReason = "no node file loader was given";
        constexpr const char* kHasChildrenReason = "it has child nodes";

        constexpr NodeWriteOptions kWriteOptions{.skipGenerated = true, .skipDefaults = true};

        bool HasAuthoredChildren(const SceneNode& node) {
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    return true;
                }
            }
            return false;
        }

        /// A note for every written node below @p node that is an instance of a node file: nested nodes are written inline (a reference has no
        /// place among the children), so their link is lost
        void NoteNestedLinks(const SceneNode& node, Vector<SceneWriteNote>& notes) {
            for (const auto& child : node.GetChildren()) {
                if (child->IsGenerated()) {
                    continue;
                }
                if (!child->GetSourceRef().Empty()) {
                    notes.push_back({SceneWriteNoteKind::NestedLink, child.Get(),
                                     Format("node '{}': written inline, it is nested and its link to the node file '{}' is not kept", child->GetName().CStr(), child->GetSourceRef().CStr())});
                }
                NoteNestedLinks(*child, notes);
            }
        }

        /// A note for the topmost authored node of every subtree whose parent was made at run time: the parent is not written, so neither is the node
        void NoteOrphans(const SceneNode& node, bool underGenerated, Vector<SceneWriteNote>& notes) {
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated() && underGenerated) {
                    notes.push_back({SceneWriteNoteKind::NotSaved, child.Get(), Format("node '{}': not saved, its parent was made at run time", child->GetName().CStr())});
                } else {
                    NoteOrphans(*child, child->IsGenerated(), notes);
                }
            }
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
        /// cannot be written that way, with a note) inline. An instance with authored children is inline too: the override language has none
        void AppendNode(pugi::xml_node nodesEl, const SceneNode& node, const NodeFileLoader* loader, Vector<SceneWriteNote>* notes) {
            if (!node.GetSourceRef().Empty()) {
                String reason;
                if (HasAuthoredChildren(node)) {
                    reason = kHasChildrenReason;
                } else if (loader) {
                    if (BuildNodeReference(node, *loader, nodesEl, reason)) {
                        return;
                    }
                } else {
                    reason = kNoLoaderReason;
                }
                if (notes) {
                    notes->push_back({SceneWriteNoteKind::WrittenInline, &node, Format("node '{}': written inline, {}", node.GetName().CStr(), reason.c_str())});
                }
            }
            AppendNodeElement(nodesEl, node, kWriteOptions);
            if (notes) {
                NoteNestedLinks(node, *notes);
            }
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
            // A default Scene serializes the attributes of an unedited one: an attribute that has the same value there loads as that value, so the file leaves it out
            const IntrusivePtr<Scene> defaults = New<Scene>();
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
         * A reference is expanded only in `<nodes>`, as the loader does. Nothing is attached, so no scene changes.
         *
         * @return false when it loads as nothing: a reference that cannot be used, or any reference without @p loader
         */
        bool AppendFileNode(pugi::xml_node parent, pugi::xml_node fileNode, const NodeFileLoader* loader, StringView what) {
            pugi::xml_document expanded;
            pugi::xml_node element = fileNode;
            if (fileNode.attribute(kNodeRefAttribute.data()) && StringView{fileNode.parent().name()} == kNodesElementName) {
                String error;
                if (!loader || !ExpandNodeReference(fileNode, *loader, true, expanded, error)) {
                    return false;
                }
                element = expanded.document_element();
            }
            AppendNode(parent, *DeserializeNode(element, what), loader, nullptr);
            return true;
        }

        /// The fields of @p sceneEl, without its nodes, as a load of it reads them
        IntrusivePtr<Scene> ReadSceneFields(pugi::xml_node sceneEl) {
            return ReadSceneFieldsDetached(sceneEl, DiagnosticsMode::Off).scene;
        }

        /// Appends to @p parent the normal form of what the `<scene>` @p sceneEl of a file loads as
        pugi::xml_node AppendLoadedScene(pugi::xml_node parent, pugi::xml_node sceneEl, const NodeFileLoader* loader, StringView what) {
            pugi::xml_node out = AppendSceneFields(parent, *ReadSceneFields(sceneEl));
            pugi::xml_node nodesEl = out.append_child(kNodesElementName.data());
            const pugi::xml_node fileNodes = sceneEl.child(kNodesElementName.data());
            for (pugi::xml_node node = fileNodes.child(kNodeElementName.data()); node; node = node.next_sibling(kNodeElementName.data())) {
                AppendFileNode(nodesEl, node, loader, what);
            }
            return out;
        }

        /// Edits @p sceneEl, a `<scene>` of a file, so that it loads as the normal form @p current; false when the result does not, and @p sceneEl is then of no use
        bool PatchToLoadAs(pugi::xml_node sceneEl, pugi::xml_node current, const NodeFileLoader* loader, StringView what) {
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

    bool WriteSceneToConfig(pugi::xml_node configRoot, Scene& scene, const NodeFileLoader* loader, Vector<String>* notes, Vector<SceneWriteNote>* details) {
        if (!configRoot) {
            return false;
        }

        scene.PrepareForSave();

        pugi::xml_node scenesEl = configRoot.child(kScenesElement);
        if (!scenesEl) {
            scenesEl = configRoot.append_child(kScenesElement);
        }
        Vector<SceneWriteNote> collected;
        Vector<SceneWriteNote>* const wanted = notes || details ? &collected : nullptr;

        // The normal form: what is appended for a new scene, and what the element of the file has to load as
        pugi::xml_document normal;
        pugi::xml_node current = AppendSceneFields(normal, scene);
        pugi::xml_node nodesEl = current.append_child(kNodesElementName.data());
        for (const auto& nodePtr : scene.GetRootNode().GetChildren()) {
            if (!nodePtr->IsGenerated()) {
                AppendNode(nodesEl, *nodePtr.Get(), loader, wanted);
            }
        }
        if (wanted) {
            NoteOrphans(scene.GetRootNode(), false, *wanted);
        }

        const pugi::xml_node oldEl = FindInScenes(scenesEl, scene.GetName().CStr());
        if (!oldEl) {
            scenesEl.append_copy(current);
        } else {
            // A copy is edited and takes the place of the element only when it holds, so the document is never left half patched
            pugi::xml_document edited;
            const pugi::xml_node patched = edited.append_copy(oldEl);
            const bool holds = PatchToLoadAs(patched, current, loader, Format("Scene save: scene '{}'", scene.GetName().CStr()));
            if (!holds && wanted) {
                wanted->push_back({SceneWriteNoteKind::RewrittenWhole, nullptr, String(kRewrittenNote)});
            }
            scenesEl.insert_copy_before(holds ? patched : current, oldEl);
            scenesEl.remove_child(oldEl);
        }
        HandOutNotes(collected, notes, details);
        return true;
    }

    std::expected<Vector<String>, StringView> SaveSceneToConfig(ConfigManager& configs, Scene& scene) {
        if (CoreManager::GetPlaySession().IsSaveBlocked()) {
            return std::unexpected(StringView("the game is playing and the scene holds what it did to it: Stop first"));
        }
        if (configs.IsBinaryConfig(ConfigNames::scene)) {
            return std::unexpected(StringView("SceneConfig is a cooked file, which is read only"));
        }
        XmlNode root = configs.GetConfig(ConfigNames::scene);
        const NodeFileLoader loader = MakeFileSystemNodeLoader(configs.GetFileSystem());
        Vector<String> notes;
        if (!root || !WriteSceneToConfig(root.GetPugiNode(), scene, &loader, &notes)) {
            return std::unexpected(StringView("there is no SceneConfig"));
        }
        for (const String& note : notes) {
            LOG_WARNING("Scene save: scene '{}': {}", scene.GetName().CStr(), note);
        }
        if (!configs.SaveConfig(ConfigNames::scene)) {
            return std::unexpected(StringView("SceneConfig could not be written, the log says why"));
        }
        return notes;
    }

}  // namespace BECore
