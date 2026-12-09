#include "NodeFileDocument.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Edit/NodeFileSync.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        constexpr const char* kRewrittenNote = "the node was rewritten whole: its element in the file cannot be edited to load as the document does";

        /// The normal form of @p node, the node of a node file whose chain is @p chain: the instances below it as `<node ref>`, in @p lost those it cannot keep so
        String FormOf(const SceneNode& node, NodeFileLoaderRef loader, NodeFileChain chain, Vector<LostNodeLink>& lost) {
            pugi::xml_document document;
            AppendInlineNodeElement(document, node, loader, chain, lost);
            return XmlFieldDiff::CompactText(document.document_element());
        }

    }  // namespace

    String NodeFileDocument::LogName() const {
        return Format("Node file '{}'", _ref.ToStringView());
    }

    String NodeFileDocument::ClientName() const {
        return Format("the node file '{}'", _ref.ToStringView());
    }

    std::expected<Path, String> NodeFileDocument::FindFile() const {
        return FindEditableNodeFile(GetFileSystem(), _ref.ToStringView());
    }

    std::expected<String, String> NodeFileDocument::LoadForm(pugi::xml_node root, StringView /*text*/) const {
        if (const auto checked = CheckNodeFileRoot(root, Format("{}/{}{}", kNodeFilesMountPoint, _ref.ToStringView(), kNodeFileExtension)); !checked) {
            return std::unexpected(checked.error());
        }
        return FormOfElement(root);
    }

    String NodeFileDocument::FormOfElement(pugi::xml_node element) const {
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        Vector<String> dropped;
        const IntrusivePtr<SceneNode> node = LoadFileNode(element, files, _chain, LogName(), &dropped);
        for (const String& message : dropped) {
            LOG_ERROR("{}: {}", LogName(), message);
        }
        Vector<LostNodeLink> unheard;
        return FormOf(*node, files, _chain, unheard);
    }

    std::expected<String, String> NodeFileDocument::ReadDependencies(StringView text) {
        XmlDocument document;
        if (!document.LoadFromString(text)) {
            return String();  // the read of the file says why
        }
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        String read;
        const auto recorded = [&files, &read](StringView ref, pugi::xml_document& out, String& error) {
            const bool loaded = files(ref, out, error);
            read += Format("{}\n{}\n", ref, loaded ? XmlFieldDiff::CompactText(out.document_element()) : error);
            return loaded;
        };
        pugi::xml_document copy;
        NodeExpansion nested = ExpandChildReferences(copy.append_copy(document.GetRoot().GetPugiNode()), recorded, _chain);
        // A patch cannot find an instance that does not load: it would append what was edited beside the reference that is there
        for (const String& message : nested.errors) {
            if (HasUnsavedEdits() && eastl::find(_dropped.begin(), _dropped.end(), message) == _dropped.end()) {
                return std::unexpected(Format("{}; the unsaved edits wait until it loads again", message));
            }
        }
        _dropped = std::move(nested.errors);
        return read;
    }

    void NodeFileDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        pugi::xml_document currentForm;
        pugi::xml_document baseForm;
        ParseForm(currentForm, current);
        ParseForm(baseForm, base);
        const String what = LogName();
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        PatchNodeElement(root, currentForm.document_element(), baseForm.document_element(), [&](pugi::xml_node fileNode, pugi::xml_node out) {
            const IntrusivePtr<SceneNode> node = LoadFileNode(fileNode, files, _chain, what);
            if (!node) {
                return false;
            }
            Vector<LostNodeLink> unheard;
            AppendChildNodeElement(out, *node, files, _chain, unheard);
            return true;
        });
    }

    Optional<String> NodeFileDocument::RewriteRoot(pugi::xml_node root, StringView form) {
        pugi::xml_document parsed;
        ParseForm(parsed, form);
        pugi::xml_node parent = root.parent();
        pugi::xml_node whole = parent.insert_copy_before(parsed.document_element(), root);
        // The form holds no content version, which is the file's
        if (const pugi::xml_attribute version = root.attribute(kContentVersionAttribute.data())) {
            whole.append_copy(version);
        }
        parent.remove_child(root);
        return String(kRewrittenNote);
    }

    String NodeFileDocument::TakeInChange(pugi::xml_node root, StringView current, StringView base, const String& /*loaded*/) {
        // Another writer changed the file: the unsaved edits move onto its node
        PatchRoot(root, current, base);
        return FormOfElement(root);
    }

    void NodeFileDocument::AppendSaveNotes(Vector<String>& notes) {
        CoreManager::GetNodeFileSync().Request();
        const PlaySession& play = CoreManager::GetPlaySession();
        if (play.IsEditing()) {
            return;  // the instances take the change in the next frame
        }
        if (const size_t instances = _countInstances ? _countInstances(_ref) : 0; instances > 0) {
            const StringView until = play.IsSaveBlocked() ? StringView("they take the change at the Stop") : StringView("they keep the old values until the scene is loaded again");
            notes.push_back(Format("the active scene holds {} instance(s) of the node file: {}", instances, until));
        }
    }

    std::expected<NodeFileDocument::Loaded, ControlError> NodeFileDocument::Load(const ContentAddress& address) {
        if (address.node && address.node->id != 0) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "a node of a node file is named by its path below the file's node: it has no id"));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        pugi::xml_document form;
        ParseForm(form, GetForm());
        Loaded loaded;
        loaded.root = LoadFileNode(form.document_element(), MakeFileSystemNodeLoader(GetFileSystem()), _chain, LogName());
        auto at = RequireDocumentTarget(*loaded.root, address, "node file", _ref.ToStringView());
        if (!at) {
            return std::unexpected(std::move(at.error()));
        }
        loaded.at = std::move(*at);
        return loaded;
    }

    EditorDocumentState NodeFileDocument::GetInfo() const {
        EditorDocumentState state = MakeNodeFileDocument(GetFileSystem(), _ref);
        state.dirty = HasUnsavedEdits();
        return state;
    }

    std::expected<PropertyValue, ControlError> NodeFileDocument::Get(const ContentAddress& address) {
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        return ReadDocumentValue(loaded->at, address.path);
    }

    std::expected<void, ControlError> NodeFileDocument::Set(const ContentAddress& address, const PropertyValue& value) {
        const ContentWrite write{address.path, value};
        return WriteLeaves(address, Span<const ContentWrite>(&write, 1), Format("Set {}", address.path));
    }

    std::expected<void, ControlError> NodeFileDocument::SetMany(const ContentAddress& where, Span<const ContentWrite> writes) {
        return WriteLeaves(where, writes, Format("Set {} values", writes.size()));
    }

    std::expected<void, ControlError> NodeFileDocument::WriteLeaves(const ContentAddress& where, Span<const ContentWrite> writes, StringView label) {
        const auto loaded = Load(where);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        const auto setLayer = [](SceneNode& node, int32_t layer) { node.SetLayer(layer); };
        for (const ContentWrite& write : writes) {
            // No OnPropertyWritten: the component is attached to nothing. The documents are the editor's, so a new name is content
            if (auto written = WriteDocumentValue(loaded->at, write.path, write.value, /*authoring=*/true, setLayer); !written) {
                return written;
            }
        }
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        Vector<LostNodeLink> lost;
        const String changed = FormOf(*loaded->root, files, _chain, lost);
        if (!lost.empty()) {
            return std::unexpected(
                MakePropertyControlError({PropertyErrorCode::read_only, Format("the nested instance '{}' cannot hold this as an override of its <node ref>: {}. Edit its node file instead",
                                                                               lost.front().node->GetName().CStr(), lost.front().reason)}));
        }
        // Loaded once more: what is kept is what a load of it gives, so that a save finds the file to load as the document does
        pugi::xml_document form;
        ParseForm(form, changed);
        Commit(FormOfElement(form.document_element()), label);
        return {};
    }

    std::expected<pugi::xml_node, ControlError> NodeFileDocument::FindFormNode(pugi::xml_node form, StringView path) const {
        const auto refuseInstance = [&](StringView name) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{}: the node '{}' is an instance of another node file: change it in that file", ClientName(), name)));
        };
        const auto segments = SplitSceneNodePath(path);
        if (!segments) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'node': {}", segments.error())));
        }
        pugi::xml_node node = form;
        for (const SceneNodePathSegment& segment : *segments) {
            uint32_t left = segment.sibling;
            pugi::xml_node found;
            for (pugi::xml_node child = node.child(kChildrenElementName.data()).child(kNodeElementName.data()); child && !found; child = child.next_sibling(kNodeElementName.data())) {
                if (StringView{child.attribute("name").value()} == StringView(segment.name) && left-- == 0) {
                    found = child;
                }
            }
            if (!found) {
                return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("there is no node '{}' in {}", ShownClientText(path), ClientName())));
            }
            if (found.attribute(kNodeRefAttribute.data())) {
                return refuseInstance(segment.name);
            }
            node = found;
        }
        return node;
    }

    std::expected<void, ControlError> NodeFileDocument::ChangeForm(const ContentAddress& where, FunctionRef<StructureEdit(NodeFormEdit&)> change, StringView label) {
        if (where.node && where.node->id != 0) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "a node of a node file is named by its path below the file's node: it has no id"));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        pugi::xml_document form;
        ParseForm(form, GetForm());
        const std::expected<pugi::xml_node, ControlError> element = where.node ? FindFormNode(form.document_element(), where.node->path) : form.document_element();
        if (!element) {
            return std::unexpected(element.error());
        }
        const NodeFileLoader files = MakeFileSystemNodeLoader(GetFileSystem());
        NodeFormEdit edit{*element, files, _chain};
        if (const StructureEdit changed = change(edit); !changed) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{} cannot be changed: {}", ClientName(), changed.error())));
        }
        // What is kept is what a load of the splice gives, which must be the splice: a component that does not load would come back as another one
        const String spliced = XmlFieldDiff::CompactText(form.document_element());
        pugi::xml_document again;
        ParseForm(again, spliced);
        String loaded = FormOfElement(again.document_element());
        if (loaded != spliced) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("{} cannot be changed: the node file would not load as it was written", ClientName())));
        }
        Commit(std::move(loaded), label);
        return {};
    }

    IntrusivePtr<SceneNode> NodeFileDocument::MakeView() const {
        if (GetForm().empty()) {
            return {};
        }
        pugi::xml_document form;
        ParseForm(form, GetForm());
        return LoadFileNode(form.document_element(), MakeFileSystemNodeLoader(GetFileSystem()), _chain, LogName());
    }

    std::expected<void, ControlError> NodeFileDocument::Validate(const ContentCheckSources& sources, ContentFindings& findings) {
        // The text a save leaves, not the normal form: that holds nothing a load of the file drops or does not know
        const std::expected<String, ControlError> text = DryRunSave(findings);
        if (!text) {
            return std::unexpected(text.error());
        }
        ValidateNodeFileContent(_ref, StringView(*text), sources, findings);
        return {};
    }

    std::expected<void, ControlError> NodeFileDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        return WriteDocumentSnapshot(loaded->at, address.path, writer);
    }

}  // namespace BECore
