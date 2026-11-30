#include "UIFileDocument.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        // The names a screen file spells its lists with
        constexpr const char* kElementsName = "elements";
        constexpr const char* kElementName = "element";
        constexpr const char* kChildrenName = "children";
        constexpr const char* kComponentsName = "components";
        constexpr const char* kComponentName = "component";
        constexpr const char* kTypeName = "type";

        /// Remembers where in the document the first error of a load is
        class PlacingDeserializer final : public XmlDeserializer {
        public:
            /// The offset of the element the first error is in, as pugixml counts it; negative while there is none
            [[nodiscard]] ptrdiff_t GetErrorOffset() const {
                return _errorOffset;
            }

        protected:
            void AddError(StringView path, StringView message, int32_t line) override {
                if (_errorOffset < 0) {
                    _errorOffset = GetCurrentNode().offset_debug();
                }
                XmlDeserializer::AddError(path, message, line);
            }

        private:
            ptrdiff_t _errorOffset = -1;
        };

        /// The line, from 1, of the byte @p offset of @p text
        size_t LineAt(StringView text, ptrdiff_t offset) {
            const size_t end = eastl::min(static_cast<size_t>(eastl::max(offset, ptrdiff_t{0})), static_cast<size_t>(text.size()));
            return 1 + static_cast<size_t>(eastl::count(text.begin(), text.begin() + end, '\n'));
        }

        String FormOf(const UIScreenContent& content) {
            XmlSerializer serializer;
            content.Serialize(serializer);
            return XmlFieldDiff::CompactText(serializer.GetRootNode());
        }

        /// Loads a text a serializer wrote into @p out; false when it loads with an error
        bool LoadContent(StringView form, UIScreenContent& out) {
            XmlDeserializer deserializer;
            if (!deserializer.LoadFromString(form)) {
                return false;
            }
            out.Deserialize(deserializer);
            return !deserializer.HasErrors();
        }

        void WriteContent(const UIScreenContent& content, JsonWriter& writer) {
            JsonStreamSerializer serializer(writer);
            content.Serialize(serializer);
            serializer.Finish();
        }

        /// Whether a factory list loads @p element: one that is switched off is skipped
        bool IsLoaded(pugi::xml_node element) {
            XmlDeserializer deserializer;
            bool enabled = true;
            if (deserializer.LoadFromXmlNode(XmlNode{element})) {
                deserializer.ReadAttribute("enabled", enabled);
            }
            return enabled;
        }

        void PatchElements(pugi::xml_node list, pugi::xml_node current, pugi::xml_node base);

        /// Patches the components of an element by type: an element holds one of each, the first of the file that is switched on
        void PatchComponents(pugi::xml_node list, pugi::xml_node current, pugi::xml_node base) {
            pugi::xml_node was = base.child(kComponentName);
            for (pugi::xml_node now = current.child(kComponentName); now && was; now = now.next_sibling(kComponentName), was = was.next_sibling(kComponentName)) {
                const StringView type = now.attribute(kTypeName).value();
                const pugi::xml_node element =
                    list.find_child([type](pugi::xml_node child) { return StringView(child.name()) == kComponentName && StringView(child.attribute(kTypeName).value()) == type && IsLoaded(child); });
                if (element) {
                    XmlFieldDiff::PatchChangedFields(now, was, element);
                }
            }
        }

        /// Edits @p element, an element of the file, by what differs between its two forms
        void PatchElement(pugi::xml_node element, pugi::xml_node current, pugi::xml_node base) {
            // Its own fields: the two lists are walked here, because a list patched whole would drop what the file holds and does not load
            pugi::xml_document currentCopy;
            pugi::xml_document baseCopy;
            pugi::xml_node currentFields = currentCopy.append_copy(current);
            pugi::xml_node baseFields = baseCopy.append_copy(base);
            for (const char* list : {kChildrenName, kComponentsName}) {
                currentFields.remove_child(list);
                baseFields.remove_child(list);
            }
            XmlFieldDiff::PatchChangedFields(currentFields, baseFields, element);
            PatchElements(element.child(kChildrenName), current.child(kChildrenName), base.child(kChildrenName));
            PatchComponents(element.child(kComponentsName), current.child(kComponentsName), base.child(kComponentsName));
        }

        /// Patches a list of elements: the forms hold the elements of the file that load, in its order
        void PatchElements(pugi::xml_node list, pugi::xml_node current, pugi::xml_node base) {
            pugi::xml_node element = list.child(kElementName);
            pugi::xml_node was = base.child(kElementName);
            for (pugi::xml_node now = current.child(kElementName); now && was; now = now.next_sibling(kElementName), was = was.next_sibling(kElementName)) {
                while (element && !IsLoaded(element)) {
                    element = element.next_sibling(kElementName);
                }
                if (!element) {
                    return;
                }
                PatchElement(element, now, was);
                element = element.next_sibling(kElementName);
            }
        }

    }  // namespace

    String UIFileDocument::LogName() const {
        return Format("Screen file '{}'", _path.ToStringView());
    }

    String UIFileDocument::ClientName() const {
        return Format("the screen file '{}'", _path.ToStringView());
    }

    std::expected<Path, String> UIFileDocument::FindFile() const {
        Path file = GetFileSystem().ResolvePath(_path.ToStringView());
        if (file.Empty()) {
            return std::unexpected(String("the file does not exist"));
        }
        return file;
    }

    String UIFileDocument::DescribeParseError(StringView text) const {
        pugi::xml_document document;
        const pugi::xml_parse_result parsed = document.load_buffer(text.data(), text.size(), pugi::parse_default, pugi::encoding_utf8);
        return Format("it does not parse: line {}: {}", LineAt(text, parsed.offset), parsed.description());
    }

    std::expected<String, String> UIFileDocument::LoadForm(pugi::xml_node root, StringView text) const {
        PlacingDeserializer deserializer;
        UIScreenContent content;
        if (deserializer.LoadFromXmlNode(XmlNode{root})) {
            content.Deserialize(deserializer);
        }
        // A part that did not load is not in the form, so no edit of the file could be checked against it
        if (deserializer.HasErrors()) {
            const DeserializeError& first = deserializer.GetErrors().front();
            return std::unexpected(Format("it loads with an error: line {}: {} ({})", LineAt(text, deserializer.GetErrorOffset()), first.errorMessage, first.path));
        }
        return FormOf(content);
    }

    void UIFileDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        pugi::xml_document currentForm;
        pugi::xml_document baseForm;
        ParseForm(currentForm, current);
        ParseForm(baseForm, base);
        // The variants take no write, so the elements alone can differ
        PatchElements(root.child(kElementsName), currentForm.document_element().child(kElementsName), baseForm.document_element().child(kElementsName));
    }

    Optional<String> UIFileDocument::RewriteRoot(pugi::xml_node /*root*/, StringView /*form*/) {
        // A whole write would drop the comments and every element that does not load
        return std::nullopt;
    }

    String UIFileDocument::TakeInChange(pugi::xml_node /*root*/, StringView /*current*/, StringView /*base*/, const String& loaded) {
        // No merge: the forms pair elements by their place, which the change may have moved
        constexpr StringView kDroppedNote = "the file changed on disk while the document had unsaved edits: they were dropped";
        LOG_WARNING("{}: {}", LogName(), kDroppedNote);
        NoteForNextSave(kDroppedNote);
        return loaded;
    }

    void UIFileDocument::AppendSaveNotes(Vector<String>& notes) {
        if (_afterSave) {
            _afterSave(_path, notes);
        }
    }

    std::expected<void, ControlError> UIFileDocument::Load(const ContentAddress& address, UIScreenContent& out) {
        if (auto pathOnly = RequirePathAddress(address); !pathOnly) {
            return pathOnly;
        }
        if (auto fresh = Refresh(); !fresh) {
            return fresh;
        }
        [[maybe_unused]] const bool loaded = LoadContent(GetForm(), out);
        ASSERT(loaded);
        return {};
    }

    EditorDocumentState UIFileDocument::GetInfo() const {
        return MakeUIFileDocument(GetFileSystem(), _path, HasUnsavedEdits());
    }

    std::expected<PropertyValue, ControlError> UIFileDocument::Get(const ContentAddress& address) {
        UIScreenContent content;
        if (auto loaded = Load(address, content); !loaded) {
            return std::unexpected(std::move(loaded.error()));
        }
        std::expected<PropertyValue, PropertyError> value = GetProperty(TypedRef::Of(content), address.path);
        if (!value) {
            return std::unexpected(MakePropertyControlError(value.error()));
        }
        return std::move(*value);
    }

    std::expected<void, ControlError> UIFileDocument::Set(const ContentAddress& address, const PropertyValue& value) {
        UIScreenContent content;
        if (auto loaded = Load(address, content); !loaded) {
            return loaded;
        }
        // The documents are the editor's, so a new name is content
        if (const auto written = SetClientProperty(TypedRef::Of(content), address.path, value, /*authoring=*/true); !written) {
            return std::unexpected(MakePropertyControlError(written.error()));
        }
        // Loaded once more: what is kept is what a load of it gives, so that a save finds the file to load as the document does
        UIScreenContent reloaded;
        if (!LoadContent(FormOf(content), reloaded)) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::out_of_range, Format("'{}': the screen does not load with this value", address.path)}));
        }
        Commit(FormOf(reloaded), Format("Set {}", address.path));
        return {};
    }

    std::expected<void, ControlError> UIFileDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        UIScreenContent content;
        if (auto loaded = Load(address, content); !loaded) {
            return loaded;
        }
        if (address.path.empty()) {
            WriteContent(content, writer);
            return {};
        }
        const std::expected<PropertyPath, PathError> path = ParsePropertyPath(address.path);
        if (!path) {
            return std::unexpected(MakePropertyControlError({path.error().code, path.error().message}));
        }
        const std::expected<PropertyValue, PropertyError> leaf = GetProperty(TypedRef::Of(content), *path);
        if (leaf) {
            WritePropertyValue(writer, *leaf);
            return {};
        }
        if (leaf.error().code != PropertyErrorCode::not_a_value) {
            return std::unexpected(MakePropertyControlError(leaf.error()));
        }
        String whole;
        JsonWriter wholeWriter(whole);
        WriteContent(content, wholeWriter);
        return WriteSnapshotPart(whole, *TypedRef::Of(content).type, *path, address.path, writer);
    }

}  // namespace BECore
