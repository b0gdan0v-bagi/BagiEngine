#include "XmlShapeDocument.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    namespace {

        [[nodiscard]] ControlError Refuse(PropertyErrorCode code, String message) {
            return MakePropertyControlError(PropertyError{code, eastl::move(message)});
        }

        [[nodiscard]] String Join(StringView place, StringView name) {
            return place.empty() ? String(name) : Format("{}.{}", place, name);
        }

        /// The path of the element that holds the attribute @p path names: what is before its last name
        [[nodiscard]] StringView OwnerPlace(StringView path) {
            const size_t dot = path.rfind('.');
            return dot == StringView::npos ? StringView() : path.substr(0, dot);
        }

        /// The text of one element as the form writes it, which is what two elements are compared by
        [[nodiscard]] String TextOf(const XmlShapeElement& element, StringView name) {
            return WriteShapeForm(element, name);
        }

        /// The path of the first read only attribute that @p now holds otherwise than @p before; null stands for an element that is not there
        [[nodiscard]] Optional<String> FindReadOnlyChange(const XmlShape& shape, const XmlShapeElement* now, const XmlShapeElement* before, StringView place) {
            for (size_t i = 0; i < shape.attributes.size(); ++i) {
                if (!shape.attributes[i].readOnly) {
                    continue;
                }
                const Optional<String> nowValue = now != nullptr ? now->attributes[i] : Optional<String>{};
                const Optional<String> beforeValue = before != nullptr ? before->attributes[i] : Optional<String>{};
                if (nowValue != beforeValue) {
                    return Join(place, shape.attributes[i].name);
                }
            }
            for (size_t i = 0; i < shape.lists.size(); ++i) {
                const XmlShapeList& list = shape.lists[i];
                const size_t nowCount = now != nullptr ? now->lists[i].size() : 0;
                const size_t beforeCount = before != nullptr ? before->lists[i].size() : 0;
                for (size_t k = 0; k < eastl::max(nowCount, beforeCount); ++k) {
                    if (Optional<String> found = FindReadOnlyChange(*list.shape, k < nowCount ? &now->lists[i][k] : nullptr, k < beforeCount ? &before->lists[i][k] : nullptr,
                                                                    Format("{}[{}]", Join(place, list.name), k))) {
                        return found;
                    }
                }
            }
            return std::nullopt;
        }

        void PatchElement(pugi::xml_node node, const XmlShapeElement& current, const XmlShapeElement& base);

        /// The pairs (position in @p now, position in @p was) of a longest run of elements of equal text, in order; none when the table would be too large
        Vector<Pair<size_t, size_t>> AlignEqual(const Vector<String>& now, size_t nowFrom, size_t nowTo, const Vector<String>& was, size_t wasFrom, size_t wasTo) {
            constexpr size_t kMaxTableCells = 1u << 20;
            const size_t rows = nowTo - nowFrom;
            const size_t columns = wasTo - wasFrom;
            Vector<Pair<size_t, size_t>> pairs;
            if ((rows + 1) * (columns + 1) > kMaxTableCells) {
                return pairs;
            }
            // longest[i][j]: the length of the longest run of the tails that start at i and j
            Vector<uint32_t> longest((rows + 1) * (columns + 1), 0);
            const auto cell = [&](size_t i, size_t j) -> uint32_t& { return longest[i * (columns + 1) + j]; };
            for (size_t i = rows; i-- > 0;) {
                for (size_t j = columns; j-- > 0;) {
                    cell(i, j) = now[nowFrom + i] == was[wasFrom + j] ? cell(i + 1, j + 1) + 1 : eastl::max(cell(i + 1, j), cell(i, j + 1));
                }
            }
            for (size_t i = 0, j = 0; i < rows && j < columns;) {
                if (now[nowFrom + i] == was[wasFrom + j]) {
                    pairs.push_back({nowFrom + i, wasFrom + j});
                    ++i;
                    ++j;
                } else if (cell(i + 1, j) >= cell(i, j + 1)) {
                    ++i;
                } else {
                    ++j;
                }
            }
            return pairs;
        }

        /// Patches the elements of one list below @p owner: the file's elements are those @p base was read from, in its order
        void PatchList(pugi::xml_node owner, const XmlShapeList& list, const Vector<XmlShapeElement>& current, const Vector<XmlShapeElement>& base) {
            Vector<String> now;
            Vector<String> was;
            for (const XmlShapeElement& element : current) {
                now.push_back(TextOf(element, list.element));
            }
            for (const XmlShapeElement& element : base) {
                was.push_back(TextOf(element, list.element));
            }
            // What the two lists share at the head and at the tail is left as the file spells it
            const size_t common = eastl::min(now.size(), was.size());
            size_t head = 0;
            while (head < common && now[head] == was[head]) {
                ++head;
            }
            size_t tail = 0;
            while (tail < common - head && now[now.size() - 1 - tail] == was[was.size() - 1 - tail]) {
                ++tail;
            }
            const size_t nowEnd = now.size() - tail;
            const size_t wasEnd = was.size() - tail;
            if (head == nowEnd && head == wasEnd) {
                return;
            }

            pugi::xml_node holder = list.wrapper.empty() ? owner : owner.child(list.wrapper.data());
            Vector<pugi::xml_node> files;
            for (pugi::xml_node child = holder.child(list.element.data()); child; child = child.next_sibling(list.element.data())) {
                files.push_back(child);
            }
            if (files.size() != was.size()) {
                // Not the file the base was read from; the check of the save finds that the file does not load as the document
                return;
            }

            // The middle is cut at the elements both forms hold; between two cuts, runs of one length are patched in place, the others taken out and
            // made again where they were
            Vector<Pair<size_t, size_t>> cuts = AlignEqual(now, head, nowEnd, was, head, wasEnd);
            cuts.push_back({nowEnd, wasEnd});
            size_t nowFrom = head;
            size_t wasFrom = head;
            for (const Pair<size_t, size_t>& cut : cuts) {
                const size_t nowCount = cut.first - nowFrom;
                const size_t wasCount = cut.second - wasFrom;
                if (nowCount == wasCount) {
                    for (size_t k = 0; k < nowCount; ++k) {
                        PatchElement(files[wasFrom + k], current[nowFrom + k], base[wasFrom + k]);
                    }
                } else {
                    // The element before the run is one that stays (the head, or a cut); the one after it too (a cut, or the tail)
                    pugi::xml_node after;
                    pugi::xml_node before;
                    bool atStart = false;
                    if (wasFrom > 0) {
                        after = files[wasFrom - 1];
                    } else if (cut.second < files.size()) {
                        before = files[cut.second];
                    } else if (wasCount > 0) {
                        after = files[0].previous_sibling();
                        atStart = !after;
                    }
                    for (size_t k = 0; k < wasCount; ++k) {
                        holder.remove_child(files[wasFrom + k]);
                    }
                    if (!holder) {
                        holder = owner.append_child(list.wrapper.data());
                    }
                    for (size_t k = 0; k < nowCount; ++k) {
                        pugi::xml_document piece;
                        AppendShapeElement(piece, list.element, current[nowFrom + k]);
                        pugi::xml_node made;
                        if (after) {
                            made = holder.insert_copy_after(piece.first_child(), after);
                        } else if (before) {
                            made = holder.insert_copy_before(piece.first_child(), before);
                        } else if (atStart) {
                            made = holder.prepend_copy(piece.first_child());
                        } else {
                            made = holder.append_copy(piece.first_child());
                        }
                        after = made;
                    }
                }
                nowFrom = cut.first + 1;
                wasFrom = cut.second + 1;
            }
        }

        /// Edits @p node, an element of the file, by what differs between its two forms: attributes by presence and value, then each list
        void PatchElement(pugi::xml_node node, const XmlShapeElement& current, const XmlShapeElement& base) {
            const XmlShape& shape = *current.shape;
            for (size_t i = 0; i < shape.attributes.size(); ++i) {
                if (current.attributes[i] == base.attributes[i]) {
                    continue;
                }
                const char* name = shape.attributes[i].name.data();
                if (!current.attributes[i]) {
                    node.remove_attribute(name);
                    continue;
                }
                pugi::xml_attribute attribute = node.attribute(name);
                if (!attribute) {
                    attribute = node.append_attribute(name);
                }
                attribute.set_value(current.attributes[i]->c_str(), current.attributes[i]->size());
            }
            for (size_t i = 0; i < shape.lists.size(); ++i) {
                PatchList(node, shape.lists[i], current.lists[i], base.lists[i]);
            }
        }

    }  // namespace

    XmlShapeDocument::XmlShapeDocument(const FileSystem& fileSystem, const XmlShapedConfigEntry& entry, String name, String path, FindFileFn findFile)
        : XmlFileDocument(fileSystem), _entry(entry), _name(eastl::move(name)), _path(eastl::move(path)), _findFile(eastl::move(findFile)) {}

    String XmlShapeDocument::LogName() const {
        return Format("Shaped file '{}'", _path);
    }

    String XmlShapeDocument::ClientName() const {
        return Format("the file '{}'", _path);
    }

    std::expected<Path, String> XmlShapeDocument::FindFile() const {
        return _findFile();
    }

    std::expected<String, String> XmlShapeDocument::LoadForm(pugi::xml_node root, StringView /*text*/) const {
        if (StringView(root.name()) != _entry.rootElement) {
            return std::unexpected(Format("its root element is '{}', not '{}'", root.name(), _entry.rootElement));
        }
        std::expected<XmlShapeTree, String> tree = ReadShapeTree(root, *_entry.shape);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        return WriteShapeForm(*tree, _entry.rootElement);
    }

    void XmlShapeDocument::PatchRoot(pugi::xml_node root, StringView current, StringView base) {
        std::expected<XmlShapeTree, String> now = ParseShapeForm(current, *_entry.shape);
        std::expected<XmlShapeTree, String> was = ParseShapeForm(base, *_entry.shape);
        ASSERT(now && was, "the forms of a document are ones it wrote");
        if (now && was) {
            PatchElement(root, *now, *was);
        }
    }

    Optional<String> XmlShapeDocument::RewriteRoot(pugi::xml_node /*root*/, StringView /*form*/) {
        // A whole write would drop the comments and every element and attribute the shape does not name
        return std::nullopt;
    }

    String XmlShapeDocument::TakeInChange(pugi::xml_node /*root*/, StringView /*current*/, StringView /*base*/, const String& loaded) {
        // No merge: the forms pair the elements of a list by their place, which the change may have moved
        constexpr StringView kDroppedNote = "the file changed on disk while the document had unsaved edits: they were dropped";
        LOG_WARNING("{}: {}", LogName(), kDroppedNote);
        NoteForNextSave(kDroppedNote);
        return loaded;
    }

    Vector<String> XmlShapeDocument::FindSaveProblems() const {
        if (!_entry.check) {
            return {};
        }
        return _entry.check(CurrentTree());
    }

    void XmlShapeDocument::AppendSaveNotes(Vector<String>& notes) {
        if (!_entry.saveNote.empty()) {
            notes.push_back(String(_entry.saveNote));
        }
    }

    XmlShapeTree XmlShapeDocument::CurrentTree() const {
        std::expected<XmlShapeTree, String> tree = ParseShapeForm(GetForm(), *_entry.shape);
        ASSERT(tree.has_value(), "the current form is one this document wrote");
        return tree ? eastl::move(*tree) : MakeShapeElement(*_entry.shape);
    }

    std::expected<XmlShapeTree, ControlError> XmlShapeDocument::Load(const ContentAddress& address) {
        if (auto pathOnly = RequirePathAddress(address); !pathOnly) {
            return std::unexpected(eastl::move(pathOnly.error()));
        }
        if (auto fresh = Refresh(); !fresh) {
            return std::unexpected(eastl::move(fresh.error()));
        }
        return CurrentTree();
    }

    std::expected<void, ControlError> XmlShapeDocument::CommitTree(const XmlShapeTree& before, const XmlShapeTree& tree, StringView label) {
        // A read only value is one a save stamps: a client's tree that holds another is refused, not saved over it
        if (const Optional<String> changed = FindReadOnlyChange(*_entry.shape, &tree, &before, {})) {
            return std::unexpected(Refuse(PropertyErrorCode::read_only, Format("{}: the attribute is read only", *changed)));
        }
        Commit(WriteShapeForm(tree, _entry.rootElement), label);
        return {};
    }

    EditorDocumentState MakeXmlShapeRow(const FileSystem& fileSystem, StringView name, StringView path, bool dirty, const Path& file) {
        EditorDocumentState state = MakeDocumentRow(EditorDocumentKind::Config, name, dirty);
        state.path = String(path);
        if (!file.Empty()) {
            state.file = String(fileSystem.WriteTarget(file).View());
        }
        return state;
    }

    EditorDocumentState XmlShapeDocument::GetInfo() const {
        const std::expected<Path, String> file = _findFile();
        return MakeXmlShapeRow(GetFileSystem(), _name, _path, HasUnsavedEdits(), file ? *file : Path());
    }

    std::expected<PropertyValue, ControlError> XmlShapeDocument::Get(const ContentAddress& address) {
        std::expected<XmlShapeTree, ControlError> tree = Load(address);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        const auto target = ResolveShapePath(std::as_const(*tree), address.path);
        if (!target) {
            return std::unexpected(MakePropertyControlError(target.error()));
        }
        if (target->kind != XmlShapeTargetKind::Attribute) {
            return std::unexpected(
                Refuse(PropertyErrorCode::not_a_value, Format("'{}' is {}, not a value: read it with doc_snapshot", address.path, target->kind == XmlShapeTargetKind::List ? "a list" : "an element")));
        }
        Optional<PropertyValue> value = GetShapeAttribute(*target->element, target->member);
        if (!value) {
            return std::unexpected(Refuse(PropertyErrorCode::not_found, Format("'{}' is not set in the file", address.path)));
        }
        return eastl::move(*value);
    }

    std::expected<void, ControlError> XmlShapeDocument::Set(const ContentAddress& address, const PropertyValue& value) {
        std::expected<XmlShapeTree, ControlError> tree = Load(address);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        const auto target = ResolveShapePath(*tree, address.path);
        if (!target) {
            return std::unexpected(MakePropertyControlError(target.error()));
        }
        if (target->kind != XmlShapeTargetKind::Attribute) {
            return std::unexpected(
                Refuse(PropertyErrorCode::not_a_value, Format("'{}' is {}, not a value: write it with doc_put", address.path, target->kind == XmlShapeTargetKind::List ? "a list" : "an element")));
        }
        if (const auto written = SetShapeAttribute(*target->element, target->member, value, OwnerPlace(address.path)); !written) {
            return std::unexpected(MakePropertyControlError(written.error()));
        }
        Commit(WriteShapeForm(*tree, _entry.rootElement), Format("Set {}", address.path));
        return {};
    }

    std::expected<bool, ControlError> XmlShapeDocument::Put(const ContentAddress& address, JsonView value) {
        std::expected<XmlShapeTree, ControlError> tree = Load(address);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        const XmlShapeTree before = *tree;
        const auto target = ResolveShapePath(*tree, address.path);
        if (!target) {
            return std::unexpected(MakePropertyControlError(target.error()));
        }
        switch (target->kind) {
            case XmlShapeTargetKind::Attribute: {
                const XmlShapeAttribute& attribute = target->element->shape->attributes[target->member];
                const auto read = ReadShapeAttributeJson(attribute, value, OwnerPlace(address.path));
                if (!read) {
                    return std::unexpected(MakePropertyControlError(read.error()));
                }
                if (const auto written = SetShapeAttribute(*target->element, target->member, *read, OwnerPlace(address.path)); !written) {
                    return std::unexpected(MakePropertyControlError(written.error()));
                }
                break;
            }
            case XmlShapeTargetKind::List: {
                auto elements = ReadShapeListJson(value, *target->element->shape->lists[target->member].shape, address.path);
                if (!elements) {
                    return std::unexpected(MakePropertyControlError(elements.error()));
                }
                target->element->lists[target->member] = eastl::move(*elements);
                break;
            }
            case XmlShapeTargetKind::Element: {
                auto element = ReadShapeJson(value, *target->element->shape, address.path);
                if (!element) {
                    return std::unexpected(MakePropertyControlError(element.error()));
                }
                *target->element = eastl::move(*element);
                break;
            }
        }
        const String held(GetForm());
        if (const auto committed = CommitTree(before, *tree, Format("Put {}", address.path)); !committed) {
            return std::unexpected(committed.error());
        }
        return GetForm() != held;
    }

    std::expected<ListEditResult, ControlError> XmlShapeDocument::ListInsert(const ContentAddress& address, Optional<size_t> at, StringView type, Optional<JsonView> element) {
        std::expected<XmlShapeTree, ControlError> tree = Load(address);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        if (!type.empty()) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("the list '{}' has no factory: it takes no 'type'", address.path)));
        }
        const XmlShapeTree before = *tree;
        const auto target = ResolveShapePath(*tree, address.path);
        if (!target) {
            return std::unexpected(MakePropertyControlError(target.error()));
        }
        if (target->kind != XmlShapeTargetKind::List) {
            return std::unexpected(Refuse(PropertyErrorCode::not_a_list, Format("'{}' is not a list", address.path)));
        }
        const XmlShape& itemShape = *target->element->shape->lists[target->member].shape;
        Vector<XmlShapeElement>& items = target->element->lists[target->member];
        const size_t position = at.value_or(items.size());
        if (position > items.size()) {
            return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("'{}': position {} is past the end of the list, which holds {}", address.path, position, items.size())));
        }
        XmlShapeElement made = MakeShapeElement(itemShape);
        if (element) {
            auto read = ReadShapeJson(*element, itemShape, Format("{}[{}]", address.path, position));
            if (!read) {
                return std::unexpected(MakePropertyControlError(read.error()));
            }
            made = eastl::move(*read);
        } else {
            for (const XmlShapeAttribute& attribute : itemShape.attributes) {
                if (attribute.required) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}': a new element needs 'value' with the required '{}'", address.path, attribute.name)));
                }
            }
        }
        items.insert(items.begin() + position, eastl::move(made));
        const ListEditResult result{position, items.size()};
        if (const auto committed = CommitTree(before, *tree, Format("Insert into {}", address.path)); !committed) {
            return std::unexpected(committed.error());
        }
        return result;
    }

    std::expected<ListEditResult, ControlError> XmlShapeDocument::ListRemove(const ContentAddress& address, size_t at) {
        std::expected<XmlShapeTree, ControlError> tree = Load(address);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        const XmlShapeTree before = *tree;
        const auto target = ResolveShapePath(*tree, address.path);
        if (!target) {
            return std::unexpected(MakePropertyControlError(target.error()));
        }
        if (target->kind != XmlShapeTargetKind::List) {
            return std::unexpected(Refuse(PropertyErrorCode::not_a_list, Format("'{}' is not a list", address.path)));
        }
        Vector<XmlShapeElement>& items = target->element->lists[target->member];
        if (at >= items.size()) {
            return std::unexpected(Refuse(PropertyErrorCode::out_of_range, Format("'{}': position {} is outside the list, which holds {}", address.path, at, items.size())));
        }
        items.erase(items.begin() + at);
        const ListEditResult result{at, items.size()};
        if (const auto committed = CommitTree(before, *tree, Format("Remove from {}", address.path)); !committed) {
            return std::unexpected(committed.error());
        }
        return result;
    }

    std::expected<void, ControlError> XmlShapeDocument::WriteSnapshot(const ContentAddress& address, JsonWriter& writer) {
        std::expected<XmlShapeTree, ControlError> tree = Load(address);
        if (!tree) {
            return std::unexpected(eastl::move(tree.error()));
        }
        const auto target = ResolveShapePath(std::as_const(*tree), address.path);
        if (!target) {
            return std::unexpected(MakePropertyControlError(target.error()));
        }
        switch (target->kind) {
            case XmlShapeTargetKind::Attribute: {
                const Optional<PropertyValue> value = GetShapeAttribute(*target->element, target->member);
                if (!value) {
                    return std::unexpected(Refuse(PropertyErrorCode::not_found, Format("'{}' is not set in the file", address.path)));
                }
                WritePropertyValue(writer, *value);
                break;
            }
            case XmlShapeTargetKind::List:
                WriteShapeListJson(target->element->lists[target->member], writer);
                break;
            case XmlShapeTargetKind::Element:
                WriteShapeJson(*target->element, writer);
                break;
        }
        return {};
    }

    std::expected<void, ControlError> XmlShapeDocument::Validate(const ContentCheckSources& /*sources*/, ContentFindings& findings) {
        if (auto fresh = Refresh(); !fresh) {
            return fresh;
        }
        for (String& problem : FindSaveProblems()) {
            ContentFinding finding;
            finding.kind = ContentFindingKind::SaveNote;
            finding.message = eastl::move(problem);
            findings.Add(eastl::move(finding));
        }
        const std::expected<String, ControlError> text = DryRunSave(findings);
        if (!text) {
            return std::unexpected(text.error());
        }
        return {};
    }

}  // namespace BECore
