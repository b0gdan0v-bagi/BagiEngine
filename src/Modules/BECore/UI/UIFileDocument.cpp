#include "UIFileDocument.h"

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/UI/UIElementDefaults.h>
#include <BECore/UI/UIScreenContent.h>
#include <BECore/Widgets/ContentCheck.h>
#include <BECore/Widgets/ContentReferences.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/XmlListPatch.h>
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
        constexpr StringView kVariantsName = "variants";

        /// Remembers where in the document each error of a load is
        class PlacingDeserializer final : public XmlDeserializer {
        public:
            /// The offset of the element the error @p index is in, as pugixml counts it
            [[nodiscard]] ptrdiff_t GetErrorOffset(size_t index) const {
                return _errorOffsets[index];
            }

        protected:
            void AddError(StringView path, StringView message, int32_t line) override {
                const size_t before = GetErrors().size();
                XmlDeserializer::AddError(path, message, line);
                if (GetErrors().size() > before) {
                    _errorOffsets.push_back(GetCurrentNode().offset_debug());
                }
            }

        private:
            Vector<ptrdiff_t> _errorOffsets;  // one per recorded error
        };

        /// The line, from 1, of the byte @p offset; pugixml answers -1 for a node it has no offset of, which is told as the first line
        int32_t LineOfOffset(const XmlLineIndex& lines, ptrdiff_t offset) {
            return lines.LineAt(eastl::max(offset, ptrdiff_t{0}));
        }

        String DescribeScreenParseError(StringView text, const pugi::xml_parse_result& parsed) {
            return Format("it does not parse: line {}: {}", LineOfOffset(XmlLineIndex(text), parsed.offset), parsed.description());
        }

        /// ReadScreenText() of the parsed @p root of @p text
        Vector<String> ReadScreenRoot(pugi::xml_node root, StringView text, UIScreenContent& out) {
            PlacingDeserializer deserializer;
            if (deserializer.LoadFromXmlNode(XmlNode{root})) {
                out.Deserialize(deserializer);
            }
            Vector<String> errors;
            if (deserializer.GetErrors().empty()) {
                return errors;
            }
            const XmlLineIndex lines(text);
            for (size_t i = 0; i < deserializer.GetErrors().size(); ++i) {
                const DeserializeError& error = deserializer.GetErrors()[i];
                errors.push_back(Format("line {}: {} ({})", LineOfOffset(lines, deserializer.GetErrorOffset(i)), error.errorMessage, error.path));
            }
            return errors;
        }

        String FormOf(const UIScreenContent& content) {
            XmlSerializer serializer;
            content.Serialize(serializer);
            return XmlFieldDiff::CompactText(serializer.GetRootNode());
        }

        /// The elements of a form as the text two forms are compared by; the variants are left out, which no write reaches
        String ElementsOf(StringView form) {
            pugi::xml_document document;
            if (!document.load_buffer(form.data(), form.size(), pugi::parse_default, pugi::encoding_utf8)) {
                return {};
            }
            const pugi::xml_node elements = document.document_element().child(kElementsName);
            return elements ? XmlFieldDiff::CompactText(elements) : String();
        }

        /// Whether a load of @p written kept every element of it: one it drops (a second component of a class) would be reported as done and be none
        bool LoadKeepsElements(StringView written, StringView kept) {
            return ElementsOf(written) == ElementsOf(kept);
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

        /// The colour channels of a write, the members of a `Color`
        constexpr Array<StringView, 4> kChannelNames = {"r", "g", "b", "a"};

        /// How many theme tokens (`@name`) the form of a screen refers to, a text that holds the sign included
        size_t CountTokenSigns(StringView form) {
            return static_cast<size_t>(eastl::count(form.begin(), form.end(), '@'));
        }

        /**
         * Whether a write at @p text of the screen with the form @p held would turn a theme-token colour into a literal one. A path does not reach the token,
         * so a copy takes two values at the channel, of which one at least differs from what it holds, and is asked whether it lost a token
         */
        bool WouldDropThemeToken(StringView held, StringView text) {
            const std::expected<PropertyPath, PathError> path = ParsePropertyPath(text);
            if (!path || path->segments.empty() || path->segments.back().kind != PathSegmentKind::Field ||
                eastl::find(kChannelNames.begin(), kChannelNames.end(), StringView(path->segments.back().text)) == kChannelNames.end()) {
                return false;
            }
            UIScreenContent probe;
            if (!LoadContent(held, probe)) {
                return false;
            }
            for (const int64_t channel : {int64_t{0}, int64_t{1}}) {
                if (!SetProperty(TypedRef::Of(probe), *path, PropertyValue(std::in_place_type<int64_t>, channel))) {
                    return false;
                }
            }
            return CountTokenSigns(FormOf(probe)) < CountTokenSigns(held);
        }

        std::unexpected<ControlError> NotEditable(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, std::move(message)));
        }

        std::unexpected<ControlError> InvalidParams(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// The path of a write; the variants take none (nothing writes them)
        std::expected<PropertyPath, ControlError> ParseWritePath(StringView text) {
            std::expected<PropertyPath, PathError> path = ParsePropertyPath(text);
            if (!path) {
                return std::unexpected(MakePropertyControlError({path.error().code, path.error().message}));
            }
            if (!path->segments.empty() && path->segments.front().kind == PathSegmentKind::Field && StringView(path->segments.front().text) == kVariantsName) {
                return NotEditable("the variants of a screen take no write over the document methods: edit the file");
            }
            return std::move(*path);
        }

        /// Whether @p path ends at the `components` of an element
        bool EndsAtComponents(StringView path) {
            const std::expected<PropertyPath, PathError> parsed = ParsePropertyPath(path);
            return parsed && !parsed->segments.empty() && parsed->segments.back().kind == PathSegmentKind::Field && StringView(parsed->segments.back().text) == kComponentsName;
        }

        /// Whether a `components` array anywhere in @p value holds two entries of one class: the read of the content drops the second, so a put would answer done and keep one
        bool HoldsTwoOfAClass(JsonView value) {
            if (value.IsArray()) {
                for (const JsonView item : value.Items()) {
                    if (HoldsTwoOfAClass(item)) {
                        return true;
                    }
                }
                return false;
            }
            if (!value.IsObject()) {
                return false;
            }
            for (const JsonMember member : value.Members()) {
                if (member.key.TextEquals(kComponentsName) && member.value.IsArray()) {
                    Vector<String> classes;
                    for (const JsonView item : member.value.Items()) {
                        String type;
                        if (const Optional<JsonView> named = item.Find(kTypeName); named && named->ReadText(type)) {
                            if (eastl::find(classes.begin(), classes.end(), type) != classes.end()) {
                                return true;
                            }
                            classes.push_back(std::move(type));
                        }
                    }
                }
                if (HoldsTwoOfAClass(member.value)) {
                    return true;
                }
            }
            return false;
        }

        /// The elements of a factory list a form holds, as the nodes and as the texts two forms are compared by
        struct FormList {
            Vector<pugi::xml_node> nodes;
            Vector<String> texts;
            Vector<String> keys;  // what makes two elements the same one changed: the class and the name
        };

        FormList ReadFormList(pugi::xml_node wrapper, const char* elementName) {
            FormList list;
            for (pugi::xml_node child = wrapper.child(elementName); child; child = child.next_sibling(elementName)) {
                list.nodes.push_back(child);
                list.texts.push_back(XmlFieldDiff::CompactText(child));
                list.keys.push_back(Format("{}\n{}", child.attribute(kTypeName).value(), child.attribute("name").value()));
            }
            return list;
        }

        bool SameType(pugi::xml_node a, pugi::xml_node b) {
            return StringView(a.attribute(kTypeName).value()) == StringView(b.attribute(kTypeName).value());
        }

        void PatchElement(pugi::xml_node element, pugi::xml_node current, pugi::xml_node base);

        /// Leaves out of @p made, a new element of the file, what a factory-made object of its class holds
        void DropDefaults(pugi::xml_node made, bool component) {
            if (component) {
                DropDefaultComponentFields(made);
            } else {
                DropDefaultElementFields(made);
            }
        }

        /**
         * @brief Patches the list `<wrapper><element/>...</wrapper>` of @p owner, an element of the file, from the lists of the two forms
         *
         * An element of a form is the one of the file that loads, so the file's elements that do not (`enabled="false"`) are no part of the
         * list and stay where they are. @p byType: an element holds one component of each class (the first of the file that loads), so the
         * file's element of a form component is found by its `type`, not by its place.
         */
        void PatchFactoryList(pugi::xml_node owner, const char* wrapperName, const char* elementName, pugi::xml_node current, pugi::xml_node base, bool byType) {
            const FormList now = ReadFormList(current, elementName);
            const FormList was = ReadFormList(base, elementName);
            if (now.texts == was.texts) {
                return;
            }
            const pugi::xml_node holder = owner.child(wrapperName);
            Vector<pugi::xml_node> files;
            if (byType) {
                for (const pugi::xml_node& form : was.nodes) {
                    const StringView type = form.attribute(kTypeName).value();
                    files.push_back(holder.find_child([&](pugi::xml_node child) {
                        return StringView(child.name()) == elementName && StringView(child.attribute(kTypeName).value()) == type && XmlFieldDiff::LoadsAsListElement(child);
                    }));
                }
                // A form component the file does not have is not the file this form was read from: the check of the save finds that
                if (eastl::any_of(files.begin(), files.end(), [](pugi::xml_node file) { return !file; })) {
                    return;
                }
            } else {
                for (pugi::xml_node child = holder.child(elementName); child; child = child.next_sibling(elementName)) {
                    if (XmlFieldDiff::LoadsAsListElement(child)) {
                        files.push_back(child);
                    }
                }
            }
            PatchListRuns(
                {now.texts, was.texts, files, now.keys, was.keys}, holder, [&] { return owner.append_child(wrapperName); },
                [&](size_t wasIndex, size_t nowIndex) {
                    const pugi::xml_node file = files[wasIndex];
                    const pugi::xml_node after = now.nodes[nowIndex];
                    const pugi::xml_node before = was.nodes[wasIndex];
                    if (!SameType(after, before)) {
                        // What the new class leaves out would load as its own defaults, not as the old class's values: made anew
                        pugi::xml_node parent = file.parent();
                        DropDefaults(parent.insert_copy_before(after, file), byType);
                        parent.remove_child(file);
                    } else if (byType) {
                        XmlFieldDiff::PatchChangedFields(after, before, file);
                    } else {
                        PatchElement(file, after, before);
                    }
                },
                [&](pugi::xml_node piece, size_t nowIndex) { DropDefaults(piece.append_copy(now.nodes[nowIndex]), byType); });
        }

        /// Edits @p element, an element of the file, by what differs between its two forms
        void PatchElement(pugi::xml_node element, pugi::xml_node current, pugi::xml_node base) {
            // Its own fields: the two lists are patched below, because a list patched whole would drop what the file holds and does not load
            pugi::xml_document currentCopy;
            pugi::xml_document baseCopy;
            pugi::xml_node currentFields = currentCopy.append_copy(current);
            pugi::xml_node baseFields = baseCopy.append_copy(base);
            for (const char* list : {kChildrenName, kComponentsName}) {
                currentFields.remove_child(list);
                baseFields.remove_child(list);
            }
            XmlFieldDiff::PatchChangedFields(currentFields, baseFields, element);
            PatchFactoryList(element, kChildrenName, kElementName, current.child(kChildrenName), base.child(kChildrenName), /*byType=*/false);
            PatchFactoryList(element, kComponentsName, kComponentName, current.child(kComponentsName), base.child(kComponentsName), /*byType=*/true);
        }

    }  // namespace

    Vector<String> ReadScreenText(StringView text, UIScreenContent& out) {
        pugi::xml_document document;
        const pugi::xml_parse_result parsed = document.load_buffer(text.data(), text.size(), pugi::parse_default, pugi::encoding_utf8);
        if (!parsed) {
            return Vector<String>{DescribeScreenParseError(text, parsed)};
        }
        return ReadScreenRoot(document.document_element(), text, out);
    }

    void FindScreenFaults(StringView text, const ContentReferenceSources& references, ScreenFaultFn report) {
        UIScreenContent content;
        for (const String& error : ReadScreenText(text, content)) {
            report(ContentFindingKind::Read, {}, StringView(error));
        }
        FindBrokenReferences([&content](IPropertyVisitor& visitor) { content.AcceptPropertyVisitor(visitor); }, references,
                             [&report](StringView field, StringView message) { report(ContentFindingKind::Reference, field, message); });
    }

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
        return DescribeScreenParseError(text, parsed);
    }

    std::expected<String, String> UIFileDocument::LoadForm(pugi::xml_node root, StringView text) const {
        UIScreenContent content;
        // A part that did not load is not in the form, so no edit of the file could be checked against it
        if (const Vector<String> errors = ReadScreenRoot(root, text, content); !errors.empty()) {
            return std::unexpected(Format("it loads with an error: {}", errors.front()));
        }
        return FormOf(content);
    }

    void PatchScreenForms(pugi::xml_node root, StringView current, StringView base) {
        pugi::xml_document currentForm;
        pugi::xml_document baseForm;
        // Forms are what a serializer wrote, so they parse
        [[maybe_unused]] const pugi::xml_parse_result currentParsed = currentForm.load_buffer(current.data(), current.size(), pugi::parse_default, pugi::encoding_utf8);
        [[maybe_unused]] const pugi::xml_parse_result baseParsed = baseForm.load_buffer(base.data(), base.size(), pugi::parse_default, pugi::encoding_utf8);
        ASSERT(currentParsed && baseParsed);
        // The variants take no write, so the elements alone can differ
        PatchFactoryList(root, kElementsName, kElementName, currentForm.document_element().child(kElementsName), baseForm.document_element().child(kElementsName), /*byType=*/false);
    }

    void UIFileDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        PatchScreenForms(root, current, base);
    }

    Optional<String> UIFileDocument::RewriteRoot(pugi::xml_node /*root*/, StringView /*form*/) {
        // A whole write would drop the comments and every element that does not load
        return std::nullopt;
    }

    String UIFileDocument::TakeInChange(pugi::xml_node /*root*/, StringView /*current*/, StringView /*base*/, const String& loaded) {
        // No merge: the patch of a list is against the elements of the file the forms were read from, which the change may have moved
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
        if (WouldDropThemeToken(GetForm(), address.path)) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::read_only, Format("'{}': a theme token: edit the theme", address.path)}));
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

    std::expected<bool, ControlError> UIFileDocument::Put(const ContentAddress& address, JsonView value) {
        UIScreenContent content;
        if (auto loaded = Load(address, content); !loaded) {
            return std::unexpected(std::move(loaded.error()));
        }
        const std::expected<PropertyPath, ControlError> path = ParseWritePath(address.path);
        if (!path) {
            return std::unexpected(path.error());
        }
        const String held(GetForm());
        if (const Optional<PropertyValue> scalar = ScalarPropertyValue(value); scalar && GetProperty(TypedRef::Of(content), *path)) {
            if (auto written = Set(address, *scalar); !written) {
                return std::unexpected(std::move(written.error()));
            }
            return GetForm() != held;
        }
        // The whole content with the value spliced in, read into a new one: a refused read has changed nothing, and an element goes in whole
        String whole;
        JsonWriter wholeWriter(whole);
        WriteContent(content, wholeWriter);
        const std::expected<String, ControlError> spliced = ReplaceAtPath(whole, *path, value.Raw());
        if (!spliced) {
            return std::unexpected(spliced.error());
        }
        JsonTape wholeTape;
        if (wholeTape.Parse(*spliced) && HoldsTwoOfAClass(JsonView(wholeTape, 0))) {
            return InvalidParams(Format("'{}': an element holds one component of each class", address.path));
        }
        JsonDeserializer reader;
        SetUpClientReader(reader);
        UIScreenContent fresh;
        if (!reader.Load(StringView(*spliced))) {
            return InvalidParams(Format("'{}': the screen with this value does not parse", address.path));
        }
        fresh.Deserialize(reader);
        reader.FinishLoad();
        if (reader.HasErrors()) {
            return std::unexpected(UnreadValueError(address.path, reader));
        }
        // No write reaches the variants, and a form of them that a file reads back differently must not become a difference
        fresh.variants = content.variants;
        UIScreenContent reloaded;
        if (!LoadContent(FormOf(fresh), reloaded)) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::out_of_range, Format("'{}': the screen does not load with this value", address.path)}));
        }
        String form = FormOf(reloaded);
        if (!LoadKeepsElements(FormOf(fresh), form)) {
            return InvalidParams(Format("'{}': the screen does not keep this value as written (an element holds one component of each class)", address.path));
        }
        if (form == held) {
            return false;
        }
        Commit(std::move(form), Format("Put {}", address.path));
        return true;
    }

    std::expected<ListEditResult, ControlError> UIFileDocument::ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) {
        UIScreenContent content;
        if (auto loaded = Load(address, content); !loaded) {
            return std::unexpected(std::move(loaded.error()));
        }
        if (const auto path = ParseWritePath(address.path); !path) {
            return std::unexpected(path.error());
        }
        std::expected<ListEditResult, PropertyError> inserted;
        if (element) {
            const std::expected<String, ControlError> given = ElementOfType(*element, type);
            if (!given) {
                return std::unexpected(given.error());
            }
            // The read drops the second of two components of one class, so the insert would answer done and keep one: the check of `Put`
            JsonTape givenTape;
            if (givenTape.Parse(*given) && HoldsTwoOfAClass(JsonView(givenTape, 0))) {
                return InvalidParams(Format("'{}': an element holds one component of each class", address.path));
            }
            JsonDeserializer reader;
            SetUpClientReader(reader);
            if (!reader.Load(StringView(*given))) {
                return InvalidParams(Format("'{}': 'value' does not parse", address.path));
            }
            inserted = InsertLoadedListElement(TypedRef::Of(content), address.path, at, reader);
            reader.FinishLoad();
            // The refusal of the list comes first: a list that takes no data reads none of the keys. What the load reports refuses the edit too
            if (inserted && reader.HasErrors()) {
                return std::unexpected(UnreadValueError(address.path, reader));
            }
        } else {
            inserted = InsertListElement(TypedRef::Of(content), address.path, at, type);
        }
        if (!inserted) {
            return std::unexpected(MakePropertyControlError(inserted.error()));
        }
        if (auto kept = Keep(content, address.path, Format("Insert into {}", address.path), EndsAtComponents(address.path)); !kept) {
            return std::unexpected(std::move(kept.error()));
        }
        return *inserted;
    }

    std::expected<ListEditResult, ControlError> UIFileDocument::ListRemove(const ContentAddress& address, size_t at) {
        UIScreenContent content;
        if (auto loaded = Load(address, content); !loaded) {
            return std::unexpected(std::move(loaded.error()));
        }
        if (const auto path = ParseWritePath(address.path); !path) {
            return std::unexpected(path.error());
        }
        const std::expected<ListEditResult, PropertyError> removed = RemoveListElement(TypedRef::Of(content), address.path, at);
        if (!removed) {
            return std::unexpected(MakePropertyControlError(removed.error()));
        }
        if (auto kept = Keep(content, address.path, Format("Remove from {}", address.path), /*intoComponents=*/false); !kept) {
            return std::unexpected(std::move(kept.error()));
        }
        return *removed;
    }

    std::expected<void, ControlError> UIFileDocument::Keep(const UIScreenContent& content, StringView path, StringView label, bool intoComponents) {
        // Loaded once more, as Set does: what is kept is what a load of it gives
        const String written = FormOf(content);
        UIScreenContent reloaded;
        if (!LoadContent(written, reloaded)) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::out_of_range, Format("'{}': the screen does not load with this change", path)}));
        }
        String kept = FormOf(reloaded);
        if (!LoadKeepsElements(written, kept)) {
            if (intoComponents) {
                return std::unexpected(MakePropertyControlError({PropertyErrorCode::component_exists, Format("path '{}': the element holds a component of that class already", path)}));
            }
            return InvalidParams(Format("'{}': the screen does not keep this change as written (an element holds one component of each class)", path));
        }
        Commit(std::move(kept), label);
        return {};
    }

    std::expected<void, ControlError> UIFileDocument::Validate(const ContentCheckSources& sources, ContentFindings& findings) {
        const std::expected<String, ControlError> text = DryRunSave(findings);
        if (!text) {
            return std::unexpected(text.error());
        }
        FindScreenFaults(StringView(*text), sources.references, [&findings](ContentFindingKind kind, StringView field, StringView message) {
            ContentFinding finding;
            finding.field = String(field);
            finding.kind = kind;
            finding.message = String(message);
            findings.Add(eastl::move(finding));
        });
        findings.AddUnchecked("the layout of a screen is checked on the canvases that use it: validate a scene that holds one");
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
