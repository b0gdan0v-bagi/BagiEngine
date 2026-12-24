#include "PropertyAccess.h"

#include <BECore/PoolString/PoolStringEntry.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Reflection/ReaderLimits.h>

namespace BECore {

    namespace {

        using namespace PropertyPathLimits;

        /// Fields open at once: the fields on the path, one per open scope, and one for the leaf
        constexpr size_t kMaxOpenFields = 2 * kMaxPathSegments;

        /// Digits of the largest index (`kMaxIndex`)
        constexpr size_t kMaxIndexDigits = 10;

        /// Names an enum refusal lists before it says how many more there are, so the answer of a long enum stays small
        constexpr size_t kMaxEnumNamesListed = 16;

        /// `Dark, Mid, Light`, or the first `kMaxEnumNamesListed` and `... N more`
        String ListEnumNames(const StringView* names, size_t count) {
            String list;
            const size_t shown = count < kMaxEnumNamesListed ? count : kMaxEnumNamesListed;
            for (size_t i = 0; i < shown; ++i) {
                if (i > 0) {
                    list += ", ";
                }
                list.append(names[i].data(), names[i].size());
            }
            if (shown < count) {
                list += Format(", ... {} more", count - shown);
            }
            return list;
        }

        bool ParseDigits(StringView digits, uint64_t& out) {
            if (digits.empty() || digits.size() > kMaxIndexDigits) {
                return false;
            }
            uint64_t value = 0;
            for (const char c : digits) {
                if (c < '0' || c > '9') {
                    return false;
                }
                value = value * 10 + static_cast<uint64_t>(c - '0');
            }
            out = value;
            return true;
        }

        /// The label of a sequence element is `[i]`; the label of the value of a map with integer keys is the decimal key
        bool IsIndexLabel(StringView label, uint32_t index, bool inElements) {
            uint64_t parsed = 0;
            if (label.size() >= 3 && label.front() == '[' && label.back() == ']') {
                return ParseDigits(label.substr(1, label.size() - 2), parsed) && parsed == index;
            }
            return inElements && ParseDigits(label, parsed) && parsed == index;
        }

        /// Whether @p label names @p segment in the open scope; @p inElements: the scope holds the entries of a sequence or a map
        bool LabelMatches(const PathSegment& segment, StringView label, bool inElements) {
            const StringView text(segment.text.data(), segment.text.size());
            switch (segment.kind) {
                case PathSegmentKind::Field:
                    return !inElements && label == text;
                case PathSegmentKind::Index:
                    return IsIndexLabel(label, segment.index, inElements);
                case PathSegmentKind::Key:
                    return inElements && label == text;
            }
            return false;
        }

        /// Places, and members of a found struct, a refusal names before it only counts the rest
        constexpr size_t kMaxPlacesListed = 3;
        constexpr size_t kMaxMembersListed = 8;

        /**
         * Says where a member lies that a path names some structs too high up. It follows the matched segments as PathVisitor does, then opens every struct below and no list, map or pointer
         * list, so that no other element is ever suggested; a matched scope that is one of those gets no suggestion at all. A `hidden` field is not visited. Reads only, interns nothing.
         */
        class MemberFinder final : public IPropertyVisitor {
        public:
            MemberFinder(const PropertyPath& path, size_t matched) : _path(path), _matched(matched), _wanted(path.segments[matched].text.data(), path.segments[matched].text.size()) {}

            /// What the refusal adds, empty when the name lies nowhere below
            String Run(TypedRef root) {
                root.type->acceptVisitor(root.object, *this);
                if (_count == 0) {
                    return {};
                }
                if (_count > kMaxPlacesListed) {
                    _places += Format(", ... {} more", _count - kMaxPlacesListed);
                }
                return Format("; {} at {}", _count == 1 ? "a member of that name is" : "members of that name are", _places);
            }

            bool Visit(StringView name, bool& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, int8_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, uint8_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, int16_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, uint16_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, int32_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, uint32_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, int64_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, uint64_t& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, float& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, double& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, PoolString& /*value*/) override {
                return Value(name);
            }
            bool Visit(StringView name, String& /*value*/) override {
                return Value(name);
            }
            bool VisitEnum(StringView name, const StringView* /*enumNames*/, size_t /*enumCount*/, size_t& /*selectedIndex*/) override {
                return Value(name);
            }

            bool BeginCompound(StringView name) override {
                // A pointer list opens a compound of its elements right after it was offered as a list
                const bool list = std::exchange(_pointerList, false);
                if (_depth < _matched) {
                    return Follow(name, list, false);
                }
                if (list) {
                    return false;
                }
                const bool found = Member(name);
                if (_inList || _depth + 1 >= kMaxPathSegments) {
                    CloseFound(found);
                    return false;
                }
                _lengths[_depth] = _below.size();
                _below.append(name.data(), name.size());
                _below += '.';
                ++_depth;
                if (found) {
                    _foundDepth = _depth;
                }
                return true;
            }

            void EndCompound() override {
                if (_depth == _foundDepth) {
                    CloseFound(true);
                }
                --_depth;
                if (_depth >= _matched) {
                    _below.resize(_lengths[_depth]);
                }
            }

            bool BeginList(StringView name, const ListInfo& /*info*/) override {
                if (_depth < _matched) {
                    return Follow(name, true, true);
                }
                CloseFound(Member(name));
                return false;
            }

            bool VisitPointerList(StringView name, IPointerList& /*list*/) override {
                _pointerList = true;
                if (_depth >= _matched) {
                    CloseFound(Member(name));
                }
                return false;
            }

            void VisitSealedList(StringView name, const ListInfo& /*info*/, ListRequest& /*request*/) override {
                if (_depth >= _matched) {
                    CloseFound(Member(name));
                }
            }

        private:
            /// Opens the scope the next matched segment names
            bool Follow(StringView label, bool list, bool elements) {
                if (!LabelMatches(_path.segments[_depth], label, _elements[_depth])) {
                    return false;
                }
                ++_depth;
                _elements[_depth] = elements;
                if (_depth == _matched) {
                    _inList = list;
                }
                return true;
            }

            bool Value(StringView name) {
                if (_depth >= _matched) {
                    CloseFound(Member(name));
                }
                return false;
            }

            /// A member of the open scope, of any kind; true when it is one the path asked for, whose place is then open until CloseFound
            bool Member(StringView name) {
                if (_inList) {
                    return false;
                }
                if (_foundDepth != 0) {
                    if (_depth == _foundDepth && _count <= kMaxPlacesListed) {
                        if (_members < kMaxMembersListed) {
                            _places += _members == 0 ? " (members: " : ", ";
                            _places.append(name.data(), name.size());
                        }
                        ++_members;
                    }
                    return false;
                }
                if (name != _wanted) {
                    return false;
                }
                ++_count;
                if (_count <= kMaxPlacesListed) {
                    if (_count > 1) {
                        _places += ", ";
                    }
                    const String prefix = _matched == 0 ? String{} : FormatPropertyPath(_path.segments, _matched) + ".";
                    _places += Format("'{}{}{}'", prefix, _below, name);
                }
                return true;
            }

            /// Ends the list of members of a found struct; nothing for a find with no members to tell
            void CloseFound(bool found) {
                if (!found) {
                    return;
                }
                if (_members > kMaxMembersListed) {
                    _places += Format(", ... {} more", _members - kMaxMembersListed);
                }
                if (_members > 0) {
                    _places += ')';
                }
                _members = 0;
                _foundDepth = 0;
            }

            const PropertyPath& _path;
            size_t _matched;
            StringView _wanted;

            /// Scopes open below the root; `_elements[_depth]` says what LabelMatches needs of the innermost one, up to `_matched`
            size_t _depth = 0;
            Array<bool, kMaxPathSegments + 1> _elements{};
            /// The names of the structs open below the matched scope, each with its dot, and where each began
            String _below;
            Array<size_t, kMaxPathSegments> _lengths{};
            bool _pointerList = false;
            bool _inList = false;

            String _places;
            size_t _count = 0;
            size_t _foundDepth = 0;
            size_t _members = 0;
        };

        /// The edit of the list a path names, made in place of a read or a write of a leaf
        struct ListEdit {
            ListAction action = ListAction::None;  // Insert or Remove
            Optional<size_t> at;                   // empty: the end, for an insert
            StringView type;
            ISerializer* removed = nullptr;
            IDeserializer* saved = nullptr;
            IDeserializer* element = nullptr;  // an insert of the element this data holds
            ListEditResult result;
        };

        /// The access of the whole value a path names, made in place of a read or a write of a leaf (AccessValue)
        struct WholeValue {
            FieldTypeId type;
            bool write = false;
            FunctionRef<void(void*)> access;
            bool taken = false;
        };

        /**
         * Finds the one leaf the path names and reads or writes it, or the one list it names and edits it. It opens only the scopes that match the next segment (a scope it
         * does not open is skipped by the dispatch), so the work is the length of the path, not the size of the object.
         *
         * `_frames` has one entry per open scope and the root's: the segment the next label is compared with is the one at
         * `_frameCount - 1`, so nothing is counted twice when a scope closes.
         */
        class PathVisitor final : public IPropertyVisitor {
        public:
            PathVisitor(const PropertyPath& path, const PropertyValue* value, const SetOptions& options) : _path(path), _value(value), _options(options) {}
            PathVisitor(const PropertyPath& path, ListEdit& list) : _path(path), _value(nullptr), _list(&list) {}
            PathVisitor(const PropertyPath& path, WholeValue& whole) : _path(path), _value(nullptr), _whole(&whole) {}
            PathVisitor(const PropertyPath& path, Optional<PropertyReference>& reference) : _path(path), _value(nullptr), _reference(&reference) {}

            std::expected<void, PropertyError> Run(TypedRef root) {
                const size_t count = _path.segments.size();
                if (count == 0) {
                    return Refuse(PropertyErrorCode::invalid_path, "path is empty");
                }
                if (count > kMaxPathSegments) {
                    return Refuse(PropertyErrorCode::too_long, Format("path has more than {} segments", kMaxPathSegments));
                }
                if (!root) {
                    return Refuse(PropertyErrorCode::not_found, "there is no object");
                }
                if (root.type->acceptVisitor == nullptr) {
                    return Refuse(PropertyErrorCode::no_visitor, Format("type '{}' has no property visitor", root.type->Name()));
                }
                if ((Writing() || _list != nullptr || (_whole != nullptr && _whole->write) || _reference != nullptr) && root.isConst) {
                    return Refuse(PropertyErrorCode::read_only, "the object is const");
                }

                root.type->acceptVisitor(root.object, *this);

                if (_error.has_value()) {
                    return std::unexpected(std::move(*_error));
                }
                if (!_reached) {
                    return Refuse(PropertyErrorCode::not_found, NotFoundReason(root));
                }
                return {};
            }

            PropertyValue TakeResult() {
                return std::move(_result);
            }

            /// The text a write put into a text field, when it did
            [[nodiscard]] bool WroteText() const {
                return _textWritten;
            }

            String TakeOldText() {
                return std::move(_oldText);
            }

            bool Visit(StringView name, bool& value) override {
                if (!Leaf(name)) {
                    return false;
                }
                if (!Writing()) {
                    SetResult<bool>(value);
                    return false;
                }
                const auto given = ConvertLeaf<bool>(*_value);
                if (!given) {
                    return Fail(given.error());
                }
                value = *given;
                return true;
            }

            bool Visit(StringView name, int8_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, uint8_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, int16_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, uint16_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, int32_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, uint32_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, int64_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, uint64_t& value) override {
                return VisitInteger(name, value);
            }
            bool Visit(StringView name, float& value) override {
                return VisitFloating(name, value);
            }
            bool Visit(StringView name, double& value) override {
                return VisitFloating(name, value);
            }

            bool Visit(StringView name, PoolString& value) override {
                if (!Leaf(name)) {
                    return false;
                }
                if (!Writing()) {
                    SetResult<String>(String(value.ToStringView().data(), value.ToStringView().size()));
                    return false;
                }
                const String* text = std::get_if<String>(_value);
                if (text == nullptr) {
                    return Mismatch("a string");
                }
                if (!_options.allowInterning) {
                    return Fail(PropertyErrorCode::interning, "writing a PoolString interns the text and the pool never frees, so it is not allowed here");
                }
                const StringView given(text->data(), text->size());
                if (_options.internBudget != nullptr && !_options.internBudget->Take(given)) {
                    return Fail(PropertyErrorCode::interning, "the new texts this writer may add to the PoolString pool, which never frees, are spent");
                }
                value = PoolString::Intern(given);
                return true;
            }

            bool Visit(StringView name, String& value) override {
                if (!Leaf(name)) {
                    return false;
                }
                if (!Writing()) {
                    SetResult<String>(value);
                    return false;
                }
                const String* text = std::get_if<String>(_value);
                if (text == nullptr) {
                    return Mismatch("a string");
                }
                _oldText = value;
                value = *text;
                _textWritten = true;
                return true;
            }

            bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override {
                const bool wasReached = _reached;
                const bool changed = Visit(name, text);
                const bool namesNode = info.target == ReferenceTarget::Node || info.target == ReferenceTarget::Component;
                if (_reference != nullptr && !wasReached && _reached && namesNode) {
                    *_reference = PropertyReference{info.target, info.typeName};
                }
                return changed;
            }

            bool VisitEnum(StringView name, const StringView* enumNames, size_t enumCount, size_t& selectedIndex) override {
                if (!Leaf(name)) {
                    return false;
                }
                if (!Writing()) {
                    SetResult<String>(String(enumNames[selectedIndex].data(), enumNames[selectedIndex].size()));
                    return false;
                }
                size_t chosen = enumCount;
                if (const String* text = std::get_if<String>(_value)) {
                    for (size_t i = 0; i < enumCount; ++i) {
                        if (enumNames[i] == StringView(text->data(), text->size())) {
                            chosen = i;
                            break;
                        }
                    }
                    if (chosen == enumCount) {
                        return Fail(PropertyErrorCode::out_of_range, Format("the text is not one of the {} names of the enum: {}", enumCount, ListEnumNames(enumNames, enumCount)));
                    }
                } else if (const int64_t* signedIndex = std::get_if<int64_t>(_value)) {
                    if (*signedIndex < 0 || static_cast<uint64_t>(*signedIndex) >= enumCount) {
                        return Fail(PropertyErrorCode::out_of_range, Format("index {} is not below the {} values of the enum: {}", *signedIndex, enumCount, ListEnumNames(enumNames, enumCount)));
                    }
                    chosen = static_cast<size_t>(*signedIndex);
                } else if (const uint64_t* unsignedIndex = std::get_if<uint64_t>(_value)) {
                    if (*unsignedIndex >= enumCount) {
                        return Fail(PropertyErrorCode::out_of_range, Format("index {} is not below the {} values of the enum: {}", *unsignedIndex, enumCount, ListEnumNames(enumNames, enumCount)));
                    }
                    chosen = static_cast<size_t>(*unsignedIndex);
                } else {
                    return Mismatch("an enum name or an index");
                }
                selectedIndex = chosen;
                return true;
            }

            bool VisitCustom(StringView name, FieldTypeId type, void* value, bool& changed) override {
                if (_whole == nullptr || type != _whole->type || !IsTarget(name)) {
                    return false;
                }
                NoteMatched();
                _finished = true;
                _reached = true;
                if (!_whole->write || CheckWritable()) {
                    _whole->access(value);
                    _whole->taken = true;
                    changed = _whole->write;
                }
                return true;
            }

            bool BeginCompound(StringView name) override {
                return Open(name, false);
            }

            void EndCompound() override {
                Close();
            }

            bool BeginList(StringView name, const ListInfo& info) override {
                if (_list != nullptr && !info.keyed && IsTarget(name)) {
                    return TakeValueList(info);
                }
                return Open(name, true);
            }

            void EndList(ListRequest& request) override {
                // The list being edited opened no frame: its elements are only passed over
                if (_pending.has_value()) {
                    request = *_pending;
                    _pending.reset();
                    return;
                }
                Close();
            }

            bool VisitPointerList(StringView name, IPointerList& list) override {
                return _list != nullptr && IsTarget(name) && EditPointerList(list);
            }

            void VisitSealedList(StringView name, const ListInfo& info, ListRequest& request) override {
                if (_list != nullptr && IsTarget(name) && TakeValueList(info)) {
                    request = *_pending;
                    _pending.reset();
                }
            }

            void BeginField(const FieldAttributes& attributes) override {
                if (_openFields < _fields.size()) {
                    _fields[_openFields] = attributes;
                }
                ++_openFields;
            }

            void EndField() override {
                --_openFields;
            }

            bool VisitPresence(StringView name, bool& present) override {
                if (Matches(name) && !present) {
                    NoteMatched();
                    Fail(PropertyErrorCode::not_found, "optional is empty");
                }
                return false;
            }

            bool ShowsHidden() const override {
                return true;
            }

        private:
            struct Frame {
                bool elements = false;
            };

            [[nodiscard]] bool Writing() const {
                return _value != nullptr;
            }

            [[nodiscard]] size_t Position() const {
                return _frameCount - 1;
            }

            std::unexpected<PropertyError> Refuse(PropertyErrorCode code, String reason) const {
                return std::unexpected(PropertyError{code, Format("path '{}': {}", FormatPropertyPath(_path.segments, _path.segments.size()), reason)});
            }

            bool Fail(PropertyErrorCode code, String reason) {
                if (!_error.has_value()) {
                    _error = Refuse(code, std::move(reason)).error();
                }
                _finished = true;
                return false;
            }

            bool Fail(const LeafRefusal& refusal) {
                return Fail(refusal.code, refusal.reason);
            }

            bool Mismatch(StringView expected) {
                return Fail(LeafMismatch("field", expected, *_value));
            }

            template <typename T>
            void SetResult(T value) {
                _result.template emplace<T>(std::move(value));
            }

            [[nodiscard]] String NotFoundReason(TypedRef root) const {
                const size_t unmatched = _deepest < _path.segments.size() ? _deepest : _path.segments.size() - 1;
                const String segment = FormatPropertyPath(Span<const PathSegment>(_path.segments.data() + unmatched, 1), 1);
                const String elsewhere = _path.segments[unmatched].kind == PathSegmentKind::Field ? MemberFinder(_path, unmatched).Run(root) : String{};
                if (unmatched == 0) {
                    return Format("the object has no member '{}'{}", segment, elsewhere);
                }
                return Format("'{}' has no member '{}'{}", FormatPropertyPath(_path.segments, unmatched), segment, elsewhere);
            }

            /// Whether @p label is the next segment, in the scope that is open
            [[nodiscard]] bool Matches(StringView label) const {
                if (_finished) {
                    return false;
                }
                return LabelMatches(_path.segments[Position()], label, _frames[Position()].elements);
            }

            void NoteMatched() {
                if (Position() + 1 > _deepest) {
                    _deepest = Position() + 1;
                }
            }

            /// Whether @p label is the last segment of the path
            [[nodiscard]] bool IsTarget(StringView label) const {
                return Matches(label) && Position() + 1 == _path.segments.size();
            }

            /// The path ends at the list: it takes no other visit, and the edit is refused as a write of it would be. @p size elements are in it
            bool TakeList(size_t size) {
                NoteMatched();
                _finished = true;
                _reached = true;
                if (!CheckWritable()) {
                    return false;
                }
                const size_t at = _list->at.value_or(size);
                if (_list->action == ListAction::Insert ? at > size : at >= size) {
                    return Fail(PropertyErrorCode::out_of_range, Format("position {} is outside a list of {} elements", at, size));
                }
                if (_list->action == ListAction::Insert && size >= ReaderLimits::kMaxArrayElements) {
                    return Fail(PropertyErrorCode::out_of_range, Format("a list holds at most {} elements: a longer one would not load back", ReaderLimits::kMaxArrayElements));
                }
                _list->result = {at, _list->action == ListAction::Insert ? size + 1 : size - 1};
                return true;
            }

            bool TakeValueList(const ListInfo& info) {
                if (!TakeList(info.size)) {
                    return false;
                }
                if (_list->removed != nullptr || _list->saved != nullptr || _list->element != nullptr) {
                    return Fail(PropertyErrorCode::type_mismatch, "only an element of a list of objects can be saved and made of data");
                }
                if (!_list->type.empty()) {
                    return Fail(PropertyErrorCode::type_mismatch, "the list holds values, it takes no type");
                }
                if (_list->action == ListAction::Insert ? !info.canAdd : !info.canRemove) {
                    return Fail(PropertyErrorCode::out_of_range, "the number of elements of this list cannot change that way");
                }
                // The dispatch applies it after the visit of the elements
                _pending = ListRequest{_list->action, _list->result.at};
                return true;
            }

            bool EditPointerList(IPointerList& list) {
                if (!TakeList(list.Size())) {
                    return false;
                }
                const size_t at = _list->result.at;
                if (_list->action == ListAction::Remove) {
                    if (_list->removed != nullptr) {
                        list.Save(at, *_list->removed);
                    }
                    list.Erase(at);
                    return true;
                }
                if (_list->saved != nullptr) {
                    return list.InsertSaved(at, *_list->saved) || Fail(PropertyErrorCode::type_mismatch, "no element can be made of the saved data");
                }
                if (_list->element != nullptr) {
                    return list.InsertLoaded(at, *_list->element) || Fail(PropertyErrorCode::type_mismatch, "no element can be made of the data");
                }
                switch (list.Insert(at, _list->type)) {
                    case PointerInsertResult::Inserted:
                        return true;
                    case PointerInsertResult::Full:
                        return Fail(PropertyErrorCode::out_of_range, "the list is full");
                    case PointerInsertResult::TypeRequired:
                        return Fail(PropertyErrorCode::type_mismatch, "the list takes a new object by the name of its class, and none is given");
                    case PointerInsertResult::TypeNotTaken:
                        return Fail(PropertyErrorCode::type_mismatch, "the list holds objects of one class, it takes no type");
                    case PointerInsertResult::UnknownType:
                        return Fail(PropertyErrorCode::unknown_type, "the list takes no class of that name");
                    case PointerInsertResult::NotMakeable:
                        return Fail(PropertyErrorCode::read_only, "only a load can make an element of this list");
                }
                return false;
            }

            /// A scope (a struct, a pair, a pointee, a variant, a list or a map) the next segment names
            bool Open(StringView label, bool elements) {
                if (!Matches(label)) {
                    return false;
                }
                NoteMatched();
                if (Position() + 1 >= _path.segments.size()) {
                    if (_list != nullptr) {
                        return Fail(PropertyErrorCode::not_a_list, Format("'{}' is a struct or a map, not a list", label));
                    }
                    return Fail(PropertyErrorCode::not_a_value, Format("'{}' is a struct, a list or a map, not a value: name one of its members", label));
                }
                if (_frameCount >= _frames.size()) {
                    return Fail(PropertyErrorCode::too_long, "the path is deeper than a visit can follow");
                }
                _frames[_frameCount].elements = elements;
                ++_frameCount;
                return true;
            }

            void Close() {
                if (_frameCount > 1) {
                    --_frameCount;
                }
            }

            /// The last segment names @p label: the value is to be read or written
            bool Leaf(StringView label) {
                if (!Matches(label)) {
                    return false;
                }
                NoteMatched();
                if (Position() + 1 < _path.segments.size()) {
                    return Fail(PropertyErrorCode::not_found, Format("'{}' is a value and has no members", label));
                }
                if (_list != nullptr) {
                    return Fail(PropertyErrorCode::not_a_list, Format("'{}' is a value, not a list", label));
                }
                _finished = true;
                _reached = true;
                return (!Writing() && _reference == nullptr) || CheckWritable();
            }

            bool CheckWritable() {
                const size_t open = _openFields < _fields.size() ? _openFields : _fields.size();
                for (size_t i = 0; i < open; ++i) {
                    if (_fields[i].hidden) {
                        return Fail(PropertyErrorCode::hidden, "a hidden field cannot be written");
                    }
                }
                for (size_t i = 0; i < open; ++i) {
                    if (_fields[i].readOnly) {
                        return Fail(PropertyErrorCode::read_only, "the field is read-only");
                    }
                }
                return true;
            }

            /// The `range` of the innermost open field, which is the leaf's own or its container's
            bool InRange(double value) {
                if (_openFields == 0) {
                    return true;
                }
                const FieldAttributes& innermost = _fields[(_openFields < _fields.size() ? _openFields : _fields.size()) - 1];
                const auto inside = CheckLeafRange(innermost, value);
                return inside.has_value() || Fail(inside.error());
            }

            template <typename T>
            bool VisitInteger(StringView name, T& field) {
                if (!Leaf(name)) {
                    return false;
                }
                if (!Writing()) {
                    if constexpr (std::is_signed_v<T>) {
                        SetResult<int64_t>(static_cast<int64_t>(field));
                    } else {
                        SetResult<uint64_t>(static_cast<uint64_t>(field));
                    }
                    return false;
                }
                return AssignNumber(field);
            }

            template <typename T>
            bool VisitFloating(StringView name, T& field) {
                if (!Leaf(name)) {
                    return false;
                }
                if (!Writing()) {
                    SetResult<double>(static_cast<double>(field));
                    return false;
                }
                return AssignNumber(field);
            }

            /// The write of a number: the conversion, then the `range`
            template <typename T>
            bool AssignNumber(T& field) {
                const auto candidate = ConvertLeaf<T>(*_value);
                if (!candidate) {
                    return Fail(candidate.error());
                }
                if (!InRange(static_cast<double>(*candidate))) {
                    return false;
                }
                field = *candidate;
                return true;
            }

            const PropertyPath& _path;
            const PropertyValue* _value;
            SetOptions _options;
            ListEdit* _list = nullptr;
            WholeValue* _whole = nullptr;
            /// Where a probe for a reference leaves what it found
            Optional<PropertyReference>* _reference = nullptr;
            /// What the list whose elements are being visited is asked for at its end
            Optional<ListRequest> _pending;

            Array<Frame, kMaxPathSegments + 1> _frames{};
            size_t _frameCount = 1;
            Array<FieldAttributes, kMaxOpenFields> _fields{};
            size_t _openFields = 0;
            size_t _deepest = 0;

            bool _finished = false;
            bool _reached = false;
            bool _textWritten = false;
            String _oldText;
            PropertyValue _result;
            Optional<PropertyError> _error;
        };

        std::unexpected<PropertyError> FromPathError(StringView text, const PathError& error) {
            return std::unexpected(PropertyError{error.code, Format("path '{}': {}", text, error.message)});
        }

        std::expected<ListEditResult, PropertyError> EditList(TypedRef root, StringView path, ListEdit edit) {
            const auto parsed = ParsePropertyPath(path);
            if (!parsed) {
                return FromPathError(path, parsed.error());
            }
            PathVisitor visitor(*parsed, edit);
            if (auto result = visitor.Run(root); !result) {
                return std::unexpected(std::move(result.error()));
            }
            return edit.result;
        }

    }  // namespace

    bool InternBudget::Take(StringView text) {
        if (PoolString::Find(text)) {
            return true;
        }
        const size_t taken = Details::PoolEntryBytes(text.size());
        if (taken > bytes) {
            refused = true;
            return false;
        }
        bytes -= taken;
        return true;
    }

    std::expected<PropertyValue, PropertyError> GetProperty(TypedRef root, const PropertyPath& path) {
        PathVisitor visitor(path, nullptr, SetOptions{});
        if (auto result = visitor.Run(root); !result) {
            return std::unexpected(std::move(result.error()));
        }
        return visitor.TakeResult();
    }

    std::expected<PropertyValue, PropertyError> GetProperty(TypedRef root, StringView path) {
        const auto parsed = ParsePropertyPath(path);
        if (!parsed) {
            return FromPathError(path, parsed.error());
        }
        return GetProperty(root, *parsed);
    }

    std::expected<void, PropertyError> SetProperty(TypedRef root, const PropertyPath& path, const PropertyValue& value, const SetOptions& options) {
        PathVisitor visitor(path, &value, options);
        auto result = visitor.Run(root);
        if (!result || !visitor.WroteText()) {
            return result;
        }

        // A FixedString keeps what fits and the dispatch assigns it without a word: read it back, and put the old text back when it was cut
        const String& written = std::get<String>(value);
        const auto readBack = GetProperty(root, path);
        if (readBack.has_value()) {
            if (const String* stored = std::get_if<String>(&*readBack); stored != nullptr && *stored != written) {
                const size_t kept = stored->size();
                const PropertyValue previous(std::in_place_type<String>, visitor.TakeOldText());
                PathVisitor restore(path, &previous, options);
                // The old text fitted the field a moment ago and the path was just written, so the same checks pass again; nothing to report if they did not
                static_cast<void>(restore.Run(root));
                return std::unexpected(PropertyError{PropertyErrorCode::out_of_range, Format("path '{}': the text of {} bytes does not fit the field, which holds {} bytes at most",
                                                                                             FormatPropertyPath(path.segments, path.segments.size()), written.size(), kept)});
            }
        }
        return {};
    }

    std::expected<void, PropertyError> SetProperty(TypedRef root, StringView path, const PropertyValue& value, const SetOptions& options) {
        const auto parsed = ParsePropertyPath(path);
        if (!parsed) {
            return FromPathError(path, parsed.error());
        }
        return SetProperty(root, *parsed, value, options);
    }

    std::expected<void, PropertyError> AccessValue(TypedRef root, StringView path, FieldTypeId type, bool write, FunctionRef<void(void*)> access) {
        const auto parsed = ParsePropertyPath(path);
        if (!parsed) {
            return FromPathError(path, parsed.error());
        }
        WholeValue whole{type, write, access};
        PathVisitor visitor(*parsed, whole);
        if (auto result = visitor.Run(root); !result) {
            return result;
        }
        if (!whole.taken) {
            return std::unexpected(PropertyError{PropertyErrorCode::type_mismatch, Format("path '{}': the value there is of another kind", path)});
        }
        return {};
    }

    std::expected<Optional<PropertyReference>, PropertyError> FindWritableReference(TypedRef root, StringView path) {
        const auto parsed = ParsePropertyPath(path);
        if (!parsed) {
            return FromPathError(path, parsed.error());
        }
        Optional<PropertyReference> reference;
        PathVisitor visitor(*parsed, reference);
        if (auto result = visitor.Run(root); !result) {
            return std::unexpected(std::move(result.error()));
        }
        return reference;
    }

    std::expected<ListEditResult, PropertyError> InsertListElement(TypedRef root, StringView path, Optional<size_t> at, StringView type) {
        return EditList(root, path, ListEdit{ListAction::Insert, at, type, nullptr, nullptr, nullptr, {}});
    }

    std::expected<ListEditResult, PropertyError> InsertLoadedListElement(TypedRef root, StringView path, Optional<size_t> at, IDeserializer& element) {
        return EditList(root, path, ListEdit{ListAction::Insert, at, {}, nullptr, nullptr, &element, {}});
    }

    std::expected<ListEditResult, PropertyError> RemoveListElement(TypedRef root, StringView path, size_t at, ISerializer* removed) {
        return EditList(root, path, ListEdit{ListAction::Remove, at, {}, removed, nullptr, nullptr, {}});
    }

    std::expected<ListEditResult, PropertyError> RestoreListElement(TypedRef root, StringView path, size_t at, IDeserializer& saved) {
        return EditList(root, path, ListEdit{ListAction::Insert, at, {}, nullptr, &saved, nullptr, {}});
    }

}  // namespace BECore
