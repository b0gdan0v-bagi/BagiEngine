#include <BECore/Reflection/Diff/PatchPlaces.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/XmlDeserializer.h>

namespace BECore {

    namespace {

        /// A value a path led to
        struct Place {
            const ValueAccess* access = nullptr;
            void* value = nullptr;
        };

        struct Refusal {
            PatchErrorCode code = PatchErrorCode::BadPath;
            String reason;
        };

        std::unexpected<Refusal> Refuse(PatchErrorCode code, String reason) {
            return std::unexpected(Refusal{code, std::move(reason)});
        }

        std::expected<Place, Refusal> FieldPlace(const TypedRef& object, const PathSegment& segment) {
            if (segment.kind != PathSegmentKind::Field) {
                return Refuse(PatchErrorCode::BadPath, "an object has fields, no elements");
            }
            const FieldRef field = PatchPlaces::FindField(*object.type, segment.text);
            if (field.field == nullptr) {
                return Refuse(PatchErrorCode::NotFound, Format("'{}' has no field of that name", object.type->Name()));
            }
            if (field.field->load == nullptr) {
                return Refuse(PatchErrorCode::NotSupported, "the field is never read back");
            }
            return Place{field.field->access, PatchPlaces::FieldValue(object, field)};
        }

        /// Through the engaged Optionals at @p place
        std::expected<Place, Refusal> Engaged(Place place) {
            while (place.access->shape == ValueShape::Optional) {
                void* value = place.access->held(place.value);
                if (value == nullptr) {
                    return Refuse(PatchErrorCode::NotFound, "the Optional on the way is empty");
                }
                place = Place{place.access->item, value};
            }
            return place;
        }

        /// The place one segment inside @p outer
        std::expected<Place, Refusal> Step(const Place& outer, const PathSegment& segment) {
            const std::expected<Place, Refusal> engaged = Engaged(outer);
            if (!engaged) {
                return engaged;
            }
            const ValueAccess& access = *engaged->access;
            void* value = engaged->value;
            const bool named = segment.kind == PathSegmentKind::Field;
            switch (access.shape) {
                case ValueShape::Object: {
                    const TypedRef object = PatchPlaces::ObjectValue(access, value);
                    if (!object) {
                        return Refuse(PatchErrorCode::NotFound, "the object on the way is of a type that is not registered");
                    }
                    return FieldPlace(object, segment);
                }
                case ValueShape::Pointer: {
                    const TypedRef object = PatchPlaces::Pointee(access, value);
                    if (!object) {
                        return Refuse(PatchErrorCode::NotFound, "the pointer on the way is null, or its object is not reflected");
                    }
                    return FieldPlace(object, segment);
                }
                case ValueShape::Pair:
                    for (size_t i = 0; named && i < access.parts.size(); ++i) {
                        if (segment.text == PatchPlaces::kPairKeys[i]) {
                            return Place{access.parts[i], access.part(value, i)};
                        }
                    }
                    return Refuse(PatchErrorCode::BadPath, "a pair has 'first' and 'second'");
                case ValueShape::Variant:
                    if (!named || segment.text != Ser::Detail::kVariantValueKey) {
                        return Refuse(PatchErrorCode::BadPath, "a variant has 'value'");
                    }
                    return Place{access.parts[access.activePart(value)], access.held(value)};
                case ValueShape::Sequence:
                    if (segment.kind != PathSegmentKind::Index) {
                        return Refuse(PatchErrorCode::BadPath, "a list takes an index");
                    }
                    if (segment.index >= access.sequence->size(value)) {
                        return Refuse(PatchErrorCode::OutOfRange, Format("the list has {} elements", access.sequence->size(value)));
                    }
                    return Place{access.item, access.sequence->at(value, segment.index)};
                case ValueShape::Map: {
                    void* found = access.map->find(value, segment);
                    if (found == nullptr) {
                        return Refuse(PatchErrorCode::NotFound, "the map has no such key");
                    }
                    return Place{access.item, found};
                }
                case ValueShape::Optional:
                case ValueShape::Leaf:
                    break;
            }
            return Refuse(PatchErrorCode::BadPath, "there is nothing inside the value");
        }

        /// The place the first @p count segments of @p path, one at least, lead to from @p root
        std::expected<Place, Refusal> Walk(const TypedRef& root, const PropertyPath& path, size_t count) {
            std::expected<Place, Refusal> place = FieldPlace(root, path.segments[0]);
            for (size_t i = 1; place && i < count; ++i) {
                place = Step(*place, path.segments[i]);
            }
            return place;
        }

        /// The list or the map that holds what the last segment of @p path names
        std::expected<Place, Refusal> Container(const TypedRef& root, const PropertyPath& path) {
            if (path.segments.size() < 2) {
                return Refuse(PatchErrorCode::BadPath, "only a list or a map gains and loses entries");
            }
            std::expected<Place, Refusal> place = Walk(root, path, path.segments.size() - 1);
            if (place) {
                place = Engaged(*place);
            }
            if (place && place->access->shape != ValueShape::Sequence && place->access->shape != ValueShape::Map) {
                return Refuse(PatchErrorCode::BadPath, "only a list or a map gains and loses entries");
            }
            return place;
        }

        /// The value of @p text, which `ValueAccess::write` wrote or somebody claims it did
        std::expected<OwnedValue, Refusal> ReadValue(const ValueAccess& access, const String& text) {
            if (access.read == nullptr) {
                return Refuse(PatchErrorCode::NotSupported, "the value cannot be replaced");
            }
            XmlDeserializer reader;
            OwnedValue value;
            if (reader.LoadFromString(text)) {
                value = access.read(reader);
            }
            if (reader.HasErrors()) {
                const DeserializeError& first = reader.GetErrors().front();
                return Refuse(PatchErrorCode::BadValue, Format("the value text does not load: {}: {}", first.path, first.errorMessage));
            }
            return value;
        }

        /// One op that was done, with what takes it back: the value that was replaced or removed
        struct Done {
            PatchOpKind kind = PatchOpKind::Set;
            PropertyPath path;
            OwnedValue held;
        };

        std::expected<OwnedValue, Refusal> SetValue(const TypedRef& root, const PropertyPath& path, const String& text) {
            const std::expected<Place, Refusal> place = Walk(root, path, path.segments.size());
            if (!place) {
                return std::unexpected(place.error());
            }
            std::expected<OwnedValue, Refusal> value = ReadValue(*place->access, text);
            if (value) {
                // The holder keeps the replaced value itself, so taking the op back loses nothing a load would
                place->access->exchange(place->value, value->Get());
            }
            return value;
        }

        std::expected<OwnedValue, Refusal> InsertEntry(const TypedRef& root, const PropertyPath& path, const String& text) {
            const std::expected<Place, Refusal> place = Container(root, path);
            if (!place) {
                return std::unexpected(place.error());
            }
            const ValueAccess& access = *place->access;
            const PathSegment& last = path.segments.back();
            const bool isList = access.shape == ValueShape::Sequence;
            if (isList) {
                if (last.kind != PathSegmentKind::Index) {
                    return Refuse(PatchErrorCode::BadPath, "a list takes an index");
                }
                if (access.sequence->insert == nullptr) {
                    return Refuse(PatchErrorCode::NotSupported, "the number of elements of the list is fixed");
                }
                if (last.index > access.sequence->size(place->value)) {
                    return Refuse(PatchErrorCode::OutOfRange, Format("the list has {} elements", access.sequence->size(place->value)));
                }
            } else {
                if (!access.map->isKey(last)) {
                    return Refuse(PatchErrorCode::BadPath, "that is no key of the map");
                }
                if (access.map->insert == nullptr) {
                    return Refuse(PatchErrorCode::NotSupported, "the map takes no new entry");
                }
                if (access.map->find(place->value, last) != nullptr) {
                    return Refuse(PatchErrorCode::KeyExists, "the map has the key already");
                }
            }
            if (!(isList ? access.sequence->hasRoom(place->value) : access.map->hasRoom(place->value))) {
                return Refuse(PatchErrorCode::Full, "the container is full");
            }
            std::expected<OwnedValue, Refusal> value = ReadValue(*access.item, text);
            if (!value) {
                return value;
            }
            if (isList) {
                access.sequence->insert(place->value, last.index, value->Get());
            } else {
                access.map->insert(place->value, last, value->Get());
            }
            return OwnedValue{};
        }

        std::expected<OwnedValue, Refusal> RemoveEntry(const TypedRef& root, const PropertyPath& path) {
            const std::expected<Place, Refusal> place = Container(root, path);
            if (!place) {
                return std::unexpected(place.error());
            }
            const ValueAccess& access = *place->access;
            const PathSegment& last = path.segments.back();
            if (access.shape == ValueShape::Sequence) {
                if (last.kind != PathSegmentKind::Index) {
                    return Refuse(PatchErrorCode::BadPath, "a list takes an index");
                }
                if (access.sequence->take == nullptr) {
                    return Refuse(PatchErrorCode::NotSupported, "the number of elements of the list is fixed");
                }
                if (last.index >= access.sequence->size(place->value)) {
                    return Refuse(PatchErrorCode::OutOfRange, Format("the list has {} elements", access.sequence->size(place->value)));
                }
                return access.sequence->take(place->value, last.index);
            }
            if (access.map->take == nullptr) {
                return Refuse(PatchErrorCode::NotSupported, "the map gives up no entry");
            }
            if (access.map->find(place->value, last) == nullptr) {
                return Refuse(PatchErrorCode::NotFound, "the map has no such key");
            }
            return access.map->take(place->value, last);
        }

        /// Takes @p done back from the object, which is as that op left it
        void Undo(const TypedRef& root, Done& done) {
            const bool isSet = done.kind == PatchOpKind::Set;
            const std::expected<Place, Refusal> place = isSet ? Walk(root, done.path, done.path.segments.size()) : Container(root, done.path);
            if (!place) {
                ASSERT(false, "ApplyPatch: the path of a done op leads nowhere");
                return;
            }
            const ValueAccess& access = *place->access;
            const PathSegment& last = done.path.segments.back();
            if (isSet) {
                access.exchange(place->value, done.held.Get());
            } else if (access.shape == ValueShape::Sequence) {
                if (done.kind == PatchOpKind::Insert) {
                    static_cast<void>(access.sequence->take(place->value, last.index));
                } else {
                    access.sequence->insert(place->value, last.index, done.held.Get());
                }
            } else if (done.kind == PatchOpKind::Insert) {
                static_cast<void>(access.map->take(place->value, last));
            } else {
                access.map->insert(place->value, last, done.held.Get());
            }
        }

    }  // namespace

    std::expected<void, PatchError> ApplyPatch(const TypedRef& object, const ReflectedPatch& patch) {
        if (!object) {
            return std::unexpected(PatchError{PatchErrorCode::NoObject, 0, "no object, or one of a type that is not registered"});
        }
        if (object.isConst) {
            return std::unexpected(PatchError{PatchErrorCode::ConstObject, 0, "the object is const"});
        }
        if (StringView(patch.type) != object.type->Name()) {
            return std::unexpected(PatchError{PatchErrorCode::TypeMismatch, 0, Format("the patch is for another type than '{}'", object.type->Name())});
        }

        Vector<Done> done;
        done.reserve(patch.ops.size());
        for (size_t i = 0; i < patch.ops.size(); ++i) {
            const ReflectedPatchOp& op = patch.ops[i];
            std::expected<PropertyPath, PathError> path = ParsePropertyPath(op.path);
            std::expected<OwnedValue, Refusal> held = OwnedValue{};
            if (!path) {
                held = Refuse(PatchErrorCode::BadPath, path.error().message);
            } else {
                switch (op.kind) {
                    case PatchOpKind::Set:
                        held = SetValue(object, *path, op.after);
                        break;
                    case PatchOpKind::Insert:
                        held = InsertEntry(object, *path, op.after);
                        break;
                    case PatchOpKind::Remove:
                        held = RemoveEntry(object, *path);
                        break;
                    default:
                        held = Refuse(PatchErrorCode::NotSupported, "unknown kind of op");
                        break;
                }
            }
            if (!held) {
                for (size_t k = done.size(); k > 0; --k) {
                    Undo(object, done[k - 1]);
                }
                // The text of a path that does not parse may be of any length, and the parser's message says where it fails
                const String where = path ? PatchPlaces::PathText(*path) : String();
                return std::unexpected(PatchError{held.error().code, i, Format("op {} '{}': {}", i, where, held.error().reason)});
            }
            done.push_back(Done{op.kind, std::move(*path), std::move(*held)});
        }
        return {};
    }

}  // namespace BECore
