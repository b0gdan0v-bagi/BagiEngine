#include "NodeFileDocument.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        constexpr NodeWriteOptions kNormalForm{.skipGenerated = true, .skipDefaults = true};
        constexpr const char* kRewrittenNote = "the node was rewritten whole: its element in the file cannot be edited to load as the document does";

        /// What a step of the history holds: the current form on each side of one write
        struct NodeFormCommand final : IEditCommand {
            NodeFormCommand(String beforeForm, String afterForm) : before(std::move(beforeForm)), after(std::move(afterForm)) {}

            String before;
            String after;
        };

        String FormOf(const SceneNode& node) {
            pugi::xml_document document;
            AppendNodeElement(document, node, kNormalForm);
            return XmlFieldDiff::CompactText(document.document_element());
        }

        /// The normal form of what @p element, a `<node>`, loads as
        String FormOf(pugi::xml_node element, StringView what) {
            return FormOf(*DeserializeNode(element, what));
        }

        /// Parses a normal form, which this file wrote, into @p out
        void ParseForm(pugi::xml_document& out, StringView form) {
            [[maybe_unused]] const pugi::xml_parse_result parsed = out.load_buffer(form.data(), form.size(), pugi::parse_default, pugi::encoding_utf8);
            ASSERT(parsed);
        }

        /// Edits @p element, the `<node>` of a file, by what differs between the two forms (PatchNodeElement)
        void PatchNodeByForms(pugi::xml_node element, StringView current, StringView base, StringView what) {
            pugi::xml_document currentForm;
            pugi::xml_document baseForm;
            ParseForm(currentForm, current);
            ParseForm(baseForm, base);
            PatchNodeElement(element, currentForm.document_element(), baseForm.document_element(), [what](pugi::xml_node fileNode, pugi::xml_node out) {
                AppendNodeElement(out, *DeserializeNode(fileNode, what), kNormalForm);
                return true;
            });
        }

        /// Puts the form @p form in the place of @p element, the root of a node file; the content version stays
        void ReplaceNode(pugi::xml_node element, StringView form) {
            pugi::xml_document parsed;
            ParseForm(parsed, form);
            pugi::xml_node parent = element.parent();
            pugi::xml_node whole = parent.insert_copy_before(parsed.document_element(), element);
            if (const pugi::xml_attribute version = element.attribute(kContentVersionAttribute.data())) {
                whole.append_copy(version);
            }
            parent.remove_child(element);
        }

        String LogName(PoolString ref) {
            return Format("Node file '{}'", ref.ToStringView());
        }

    }  // namespace

    std::expected<void, ControlError> NodeFileDocument::Refresh() {
        if (auto read = ReadFile(); !read) {
            return std::unexpected(std::move(read.error()));
        }
        return {};
    }

    std::expected<Path, ControlError> NodeFileDocument::ReadFile() {
        const auto refuse = [this](StringView reason) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, Format("the node file '{}' cannot be edited: {}", _ref.ToStringView(), reason)));
        };
        std::expected<Path, String> file = FindEditableNodeFile(_fileSystem, _ref.ToStringView());
        if (!file) {
            return refuse(file.error());
        }
        Optional<String> text = XmlDocument::ReadFileBytes(*file);
        if (!text) {
            return refuse("it cannot be read");
        }
        // Before the first read there is no text to compare with, and an empty file must still be refused
        if (!_fileText.empty() && *text == _fileText) {
            return std::move(*file);
        }
        XmlDocument document;
        if (!document.LoadFromString(*text)) {
            return refuse("it does not parse");
        }
        const pugi::xml_node root = document.GetRoot().GetPugiNode();
        if (const auto checked = CheckNodeFileRoot(root, Format("{}/{}{}", kNodeFilesMountPoint, _ref.ToStringView(), kNodeFileExtension)); !checked) {
            return refuse(checked.error());
        }
        const String what = LogName(_ref);
        String loaded = FormOf(root, what);
        if (HasUnsavedEdits()) {
            // Another writer changed the file: the unsaved edits move onto its node
            PatchNodeByForms(root, _current, _base, what);
            _current = FormOf(root, what);
        } else {
            _current = loaded;
        }
        _base = std::move(loaded);
        _fileText = std::move(*text);
        // The steps hold forms of the old file: applying one would take the other writer's change back
        _history.Clear();
        return std::move(*file);
    }

    std::expected<NodeFileDocument::Loaded, ControlError> NodeFileDocument::Load(const ContentAddress& address) {
        if (address.node && address.node->id != 0) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "a node of a node file is named by its path below the file's node: it has no id"));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        pugi::xml_document form;
        ParseForm(form, _current);
        Loaded loaded;
        loaded.root = DeserializeNode(form.document_element(), LogName(_ref));
        auto at = RequireDocumentTarget(*loaded.root, address, "node file", _ref.ToStringView());
        if (!at) {
            return std::unexpected(std::move(at.error()));
        }
        loaded.at = std::move(*at);
        return loaded;
    }

    EditorDocumentState NodeFileDocument::GetInfo() const {
        EditorDocumentState state = MakeNodeFileDocument(_fileSystem, _ref);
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
        String after = FormOf(form.document_element(), LogName(_ref));
        if (after == _current) {
            return {};
        }
        EditStep step;
        step.label = Format("Set {}", address.path);
        step.commands.push_back(MakeUnique<NodeFormCommand>(_current, after));
        _history.Push(std::move(step));
        _current = std::move(after);
        return {};
    }

    std::expected<void, ControlError> NodeFileDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        const auto loaded = Load(address);
        if (!loaded) {
            return std::unexpected(loaded.error());
        }
        return WriteDocumentSnapshot(loaded->at, address.path, writer);
    }

    std::expected<Vector<String>, ControlError> NodeFileDocument::Save() {
        const std::expected<Path, ControlError> file = ReadFile();
        if (!file) {
            return std::unexpected(file.error());
        }
        Vector<String> notes;
        if (!HasUnsavedEdits()) {
            return notes;
        }
        const String what = LogName(_ref);
        XmlDocument document;
        [[maybe_unused]] const bool parsed = document.LoadFromString(_fileText);
        ASSERT(parsed);
        const pugi::xml_node root = document.GetRoot().GetPugiNode();
        PatchNodeByForms(root, _current, _base, what);
        // The patch reads the file as the writers spell it, the loader may take more: only its own reading says that nothing is lost
        if (FormOf(root, what) != _current) {
            ReplaceNode(root, _current);
            notes.push_back(kRewrittenNote);
            LOG_WARNING("{}: {}", what, kRewrittenNote);
        }
        const Path target = PrepareConfigWrite(_fileSystem, *file);
        if (!document.SaveToFile(target)) {
            return std::unexpected(MakeControlError(ContentDocumentErrors::kSaveFailed, Format("the node file '{}' cannot be written", _ref.ToStringView())));
        }
        // Read back, because the text keeps the layout of the file; one that cannot be read is taken in by the next operation
        if (Optional<String> text = XmlDocument::ReadFileBytes(target)) {
            _fileText = std::move(*text);
        }
        _base = _current;
        LOG_INFO("{}: saved to {}", what, target.View());
        if (const size_t instances = _countInstances ? _countInstances(_ref) : 0; instances > 0) {
            notes.push_back(Format("the active scene holds {} instance(s) of the node file: they keep the old values until the scene is loaded again, and a scene save before that "
                                   "writes those values as their overrides",
                                   instances));
        }
        return notes;
    }

    std::expected<EditResult, ControlError> NodeFileDocument::Undo() {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return _history.Undo([this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    std::expected<EditResult, ControlError> NodeFileDocument::Redo() {
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(std::move(fresh.error()));
        }
        return _history.Redo([this](IEditCommand& command, EditSide side) { return Apply(command, side); });
    }

    bool NodeFileDocument::Apply(IEditCommand& command, EditSide side) {
        const NodeFormCommand& forms = static_cast<const NodeFormCommand&>(command);
        _current = side == EditSide::Before ? forms.before : forms.after;
        return true;
    }

}  // namespace BECore
