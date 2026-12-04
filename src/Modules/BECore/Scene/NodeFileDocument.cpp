#include "NodeFileDocument.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        constexpr NodeWriteOptions kNormalForm{.skipGenerated = true, .skipDefaults = true};
        constexpr const char* kRewrittenNote = "the node was rewritten whole: its element in the file cannot be edited to load as the document does";

        String FormOf(const SceneNode& node) {
            pugi::xml_document document;
            AppendNodeElement(document, node, kNormalForm);
            return XmlFieldDiff::CompactText(document.document_element());
        }

        /// The normal form of what @p element, a `<node>`, loads as
        String FormOf(pugi::xml_node element, StringView what) {
            return FormOf(*DeserializeNode(element, what));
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
        return FormOf(root, LogName());
    }

    void NodeFileDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        pugi::xml_document currentForm;
        pugi::xml_document baseForm;
        ParseForm(currentForm, current);
        ParseForm(baseForm, base);
        const String what = LogName();
        PatchNodeElement(root, currentForm.document_element(), baseForm.document_element(), [&what](pugi::xml_node fileNode, pugi::xml_node out) {
            AppendNodeElement(out, *DeserializeNode(fileNode, what), kNormalForm);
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
        return FormOf(root, LogName());
    }

    void NodeFileDocument::AppendSaveNotes(Vector<String>& notes) {
        if (const size_t instances = _countInstances ? _countInstances(_ref) : 0; instances > 0) {
            notes.push_back(Format("the active scene holds {} instance(s) of the node file: they keep the old values until the scene is loaded again, and a scene save before that "
                                   "writes those values as their overrides",
                                   instances));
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
        loaded.root = DeserializeNode(form.document_element(), LogName());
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
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        const auto setLayer = [](SceneNode& node, int32_t layer) { node.SetLayer(layer); };
        // No OnPropertyWritten: the component is attached to nothing. The documents are the editor's, so a new name is content
        if (auto written = WriteDocumentValue(loaded->at, address.path, value, /*authoring=*/true, setLayer); !written) {
            return written;
        }
        // Loaded once more: what is kept is what a load of it gives, so that a save finds the file to load as the document does
        pugi::xml_document form;
        ParseForm(form, FormOf(*loaded->root));
        Commit(FormOf(form.document_element(), LogName()), Format("Set {}", address.path));
        return {};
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
