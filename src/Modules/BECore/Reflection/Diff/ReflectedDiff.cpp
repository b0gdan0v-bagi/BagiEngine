#include <BECore/Reflection/Diff/CanonicalBytesSerializer.h>
#include <BECore/Reflection/Diff/PatchPlaces.h>
#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        /// The XML writer of a patch value. Notes a text that XML cannot hold: the document would keep it only up to its first NUL byte
        class PatchValueWriter final : public XmlSerializer {
        public:
            using XmlSerializer::Write;
            using XmlSerializer::WriteAttribute;

            void Write(StringView name, StringView value) override {
                Note(value);
                XmlSerializer::Write(name, value);
            }
            void Write(StringView name, const PoolString& value) override {
                Note(value.ToStringView());
                XmlSerializer::Write(name, value);
            }
            void WriteAttribute(StringView name, StringView value) override {
                Note(value);
                XmlSerializer::WriteAttribute(name, value);
            }
            void WriteAttribute(StringView name, const PoolString& value) override {
                Note(value.ToStringView());
                XmlSerializer::WriteAttribute(name, value);
            }

            [[nodiscard]] bool HasCutText() const {
                return _cutText;
            }

        private:
            void Note(StringView text) {
                _cutText = _cutText || text.find('\0') != StringView::npos;
            }

            bool _cutText = false;
        };

        /**
         * Walks two objects of one type side by side, along the places whose saved bytes differ, and writes the ops.
         *
         * Every `Diff...` and `Walk` answers whether the difference of its place is said by what it added; false sends the place to be set whole,
         * and what it added by then is dropped.
         */
        class Differ {
        public:
            std::expected<ReflectedPatch, PatchError> Run(const TypedRef& from, const TypedRef& to) {
                _patch.type = String(from.type->Name());
                if (!DiffObject(from, to) && !_error.has_value() && !ReflectedEquals(from, to)) {
                    Fail(PatchErrorCode::NotSupported, "the objects differ where no path leads");
                }
                if (_error.has_value()) {
                    return std::unexpected(std::move(*_error));
                }
                return std::move(_patch);
            }

        private:
            /// The ops of the place the path names, whose two values save differently
            void DiffPlace(const ValueAccess& access, void* from, void* to) {
                const size_t mark = _patch.ops.size();
                const bool failedBefore = _error.has_value();
                if (!Walk(access, from, to)) {
                    _patch.ops.resize(mark);
                    // What could not be said inside may well be said by the whole value
                    if (!failedBefore) {
                        _error.reset();
                    }
                    EmitSet(access, from, to);
                }
            }

            bool Walk(const ValueAccess& access, void* from, void* to) {
                switch (access.shape) {
                    case ValueShape::Object: {
                        const TypedRef before = PatchPlaces::ObjectValue(access, from);
                        return before && DiffObject(before, PatchPlaces::ObjectValue(access, to));
                    }
                    case ValueShape::Pointer: {
                        const TypedRef before = PatchPlaces::Pointee(access, from);
                        const TypedRef after = PatchPlaces::Pointee(access, to);
                        return before && after && before.type == after.type && DiffObject(before, after);
                    }
                    case ValueShape::Optional: {
                        void* before = access.held(from);
                        void* after = access.held(to);
                        return before != nullptr && after != nullptr && Walk(*access.item, before, after);
                    }
                    case ValueShape::Pair:
                        return DiffPair(access, from, to);
                    case ValueShape::Variant:
                        return DiffVariant(access, from, to);
                    case ValueShape::Sequence:
                        return DiffSequence(access, from, to);
                    case ValueShape::Map:
                        return DiffMap(access, from, to);
                    case ValueShape::Leaf:
                        break;
                }
                return false;
            }

            bool DiffObject(const TypedRef& from, const TypedRef& to) {
                bool differs = false;
                for (const FieldRef& ref : TypeRegistry::GetInstance().AllFields(*from.type)) {
                    const FieldDesc& field = *ref.field;
                    if (field.save == nullptr) {
                        continue;
                    }
                    void* before = PatchPlaces::FieldValue(from, ref);
                    void* after = PatchPlaces::FieldValue(to, ref);
                    if (!Differs([&field](const void* value, ISerializer& serializer) { field.access->save(value, serializer, field.name); }, before, after)) {
                        continue;
                    }
                    differs = true;
                    // A field that is never read back is no part of a patch
                    if (field.load == nullptr) {
                        continue;
                    }
                    // A name that a nearer declaration hides leads a path elsewhere
                    if (PatchPlaces::FindField(*from.type, field.name).field != &field || !Push(PatchPlaces::NameSegment(field.name))) {
                        return false;
                    }
                    DiffPlace(*field.access, before, after);
                    Pop();
                }
                return differs;
            }

            bool DiffPair(const ValueAccess& access, void* from, void* to) {
                bool differs = false;
                for (size_t i = 0; i < access.parts.size(); ++i) {
                    const ValueAccess& member = *access.parts[i];
                    const StringView name = PatchPlaces::kPairKeys[i];
                    void* before = access.part(from, i);
                    void* after = access.part(to, i);
                    if (!Differs([&member, name](const void* value, ISerializer& serializer) { member.save(value, serializer, name); }, before, after)) {
                        continue;
                    }
                    if (!Push(PatchPlaces::NameSegment(name))) {
                        return false;
                    }
                    DiffPlace(member, before, after);
                    Pop();
                    differs = true;
                }
                return differs;
            }

            bool DiffVariant(const ValueAccess& access, void* from, void* to) {
                const size_t index = access.activePart(from);
                if (index != access.activePart(to)) {
                    return false;
                }
                const ValueAccess& alternative = *access.parts[index];
                void* before = access.held(from);
                void* after = access.held(to);
                const StringView name = Ser::Detail::kVariantValueKey;
                if (!Differs([&alternative, name](const void* value, ISerializer& serializer) { alternative.save(value, serializer, name); }, before, after) || !Push(PatchPlaces::NameSegment(name))) {
                    return false;
                }
                DiffPlace(alternative, before, after);
                Pop();
                return true;
            }

            /// The equal head and tail are left alone, the middle is paired by position, and what one side has more is removed or inserted
            bool DiffSequence(const ValueAccess& access, void* from, void* to) {
                const SequenceAccess& list = *access.sequence;
                const ValueAccess& item = *access.item;
                const size_t fromSize = list.size(from);
                const size_t toSize = list.size(to);
                const auto differAt = [&](size_t before, size_t after) { return Differs(list.saveElement, list.at(from, before), list.at(to, after)); };

                const size_t common = eastl::min(fromSize, toSize);
                size_t head = 0;
                while (head < common && !differAt(head, head)) {
                    ++head;
                }
                size_t tail = 0;
                while (tail < common - head && !differAt(fromSize - 1 - tail, toSize - 1 - tail)) {
                    ++tail;
                }
                const size_t fromEnd = fromSize - tail;
                const size_t toEnd = toSize - tail;
                const size_t pairedEnd = eastl::min(fromEnd, toEnd);
                const size_t touchedEnd = eastl::max(fromEnd, toEnd);

                const bool resized = fromSize != toSize;
                if (resized && (list.insert == nullptr || item.read == nullptr)) {
                    return false;
                }
                // The largest index has the longest path
                if (touchedEnd > head && !Fits(PatchPlaces::IndexSegment(touchedEnd - 1))) {
                    return false;
                }

                bool differs = resized;
                for (size_t i = head; i < pairedEnd; ++i) {
                    if (differAt(i, i) && Push(PatchPlaces::IndexSegment(i))) {
                        DiffPlace(item, list.at(from, i), list.at(to, i));
                        Pop();
                        differs = true;
                    }
                }
                // From the highest index down, so the positions of those still to be removed stay
                for (size_t i = fromEnd; i > pairedEnd; --i) {
                    if (Push(PatchPlaces::IndexSegment(i - 1))) {
                        Emit(PatchOpKind::Remove, item, list.at(from, i - 1), nullptr);
                        Pop();
                    }
                }
                for (size_t i = pairedEnd; i < toEnd; ++i) {
                    if (Push(PatchPlaces::IndexSegment(i))) {
                        Emit(PatchOpKind::Insert, item, nullptr, list.at(to, i));
                        Pop();
                    }
                }
                return differs;
            }

            /// The removals go first, so a full fixed map has room for what is inserted
            bool DiffMap(const ValueAccess& access, void* from, void* to) {
                struct Entry {
                    PathSegment key;
                    void* before = nullptr;
                    void* after = nullptr;
                };
                const MapAccess& map = *access.map;
                const ValueAccess& item = *access.item;
                Vector<Entry> removed;
                Vector<Entry> changed;
                Vector<Entry> inserted;
                for (PathSegment& key : map.keys(from)) {
                    void* before = map.find(from, key);
                    void* after = map.find(to, key);
                    if (before == nullptr) {
                        return false;
                    }
                    if (after == nullptr) {
                        removed.push_back(Entry{std::move(key), before, nullptr});
                    } else if (Differs(map.saveValue, before, after)) {
                        changed.push_back(Entry{std::move(key), before, after});
                    }
                }
                for (PathSegment& key : map.keys(to)) {
                    if (map.find(from, key) == nullptr) {
                        void* after = map.find(to, key);
                        if (after == nullptr) {
                            return false;
                        }
                        inserted.push_back(Entry{std::move(key), nullptr, after});
                    }
                }

                const bool resized = !removed.empty() || !inserted.empty();
                if (resized && (map.insert == nullptr || item.read == nullptr)) {
                    return false;
                }
                // One key that no path can spell sends the whole map to be set, before any op of it is made
                for (const Vector<Entry>* entries : {&removed, &changed, &inserted}) {
                    for (const Entry& entry : *entries) {
                        if (!map.isKey(entry.key) || !Fits(entry.key)) {
                            return false;
                        }
                    }
                }

                for (const Entry& entry : removed) {
                    if (Push(entry.key)) {
                        Emit(PatchOpKind::Remove, item, entry.before, nullptr);
                        Pop();
                    }
                }
                for (const Entry& entry : changed) {
                    if (Push(entry.key)) {
                        DiffPlace(item, entry.before, entry.after);
                        Pop();
                    }
                }
                for (const Entry& entry : inserted) {
                    if (Push(entry.key)) {
                        Emit(PatchOpKind::Insert, item, nullptr, entry.after);
                        Pop();
                    }
                }
                return resized || !changed.empty();
            }

            template <typename TSave>
            bool Differs(const TSave& save, const void* from, const void* to) {
                _fromBytes.Clear();
                _toBytes.Clear();
                save(from, _fromBytes);
                save(to, _toBytes);
                return !_fromBytes.SameBytes(_toBytes);
            }

            /// False, with the path as it was, when the path with @p segment is none that `ParsePropertyPath` takes
            bool Push(const PathSegment& segment) {
                _path.segments.push_back(segment);
                if (ParsePropertyPath(PatchPlaces::PathText(_path)).has_value()) {
                    return true;
                }
                _path.segments.pop_back();
                return false;
            }

            void Pop() {
                _path.segments.pop_back();
            }

            bool Fits(const PathSegment& segment) {
                if (!Push(segment)) {
                    return false;
                }
                Pop();
                return true;
            }

            void EmitSet(const ValueAccess& access, const void* from, const void* to) {
                if (access.read == nullptr) {
                    Fail(PatchErrorCode::NotSupported, "the value cannot be replaced");
                    return;
                }
                Emit(PatchOpKind::Set, access, from, to);
            }

            void Emit(PatchOpKind kind, const ValueAccess& access, const void* before, const void* after) {
                ReflectedPatchOp op;
                op.kind = kind;
                op.path = PatchPlaces::PathText(_path);
                if (before != nullptr) {
                    op.before = ValueText(access, before);
                }
                if (after != nullptr) {
                    op.after = ValueText(access, after);
                }
                _patch.ops.push_back(std::move(op));
            }

            String ValueText(const ValueAccess& access, const void* value) {
                PatchValueWriter writer;
                access.write(value, writer);
                String text = XmlFieldDiff::CompactText(writer.GetRootNode());
                if (writer.HasCutText()) {
                    Fail(PatchErrorCode::BadValue, "a text holds a NUL byte");
                } else if (text.size() > ReaderLimits::kMaxXmlDocumentBytes) {
                    Fail(PatchErrorCode::BadValue, "the value is longer than a reader takes");
                }
                return text;
            }

            /// The first failure is the one reported
            void Fail(PatchErrorCode code, StringView reason) {
                if (!_error.has_value()) {
                    _error = PatchError{code, _patch.ops.size(), Format("'{}': {}", PatchPlaces::PathText(_path), reason)};
                }
            }

            ReflectedPatch _patch;
            PropertyPath _path;
            Optional<PatchError> _error;
            CanonicalBytesSerializer _fromBytes;
            CanonicalBytesSerializer _toBytes;
        };

    }  // namespace

    std::expected<ReflectedPatch, PatchError> ReflectedDiff(const TypedRef& from, const TypedRef& to) {
        if (!from || !to) {
            return std::unexpected(PatchError{PatchErrorCode::NoObject, 0, "no object, or one of a type that is not registered"});
        }
        if (from.type->Hash() != to.type->Hash()) {
            return std::unexpected(PatchError{PatchErrorCode::TypeMismatch, 0, Format("a '{}' and a '{}' have no patch between them", from.type->Name(), to.type->Name())});
        }
        Differ differ;
        return differ.Run(from, to);
    }

}  // namespace BECore
