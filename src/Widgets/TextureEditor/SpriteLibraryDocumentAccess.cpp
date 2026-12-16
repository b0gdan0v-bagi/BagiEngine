#include "SpriteLibraryDocumentAccess.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kSpritesKey = "sprites";
        constexpr StringView kNameKey = "name";
        constexpr StringView kTextureKey = "texturePath";
        constexpr StringView kRectKey = "srcRect";
        constexpr StringView kAtlasKey = "atlas";
        constexpr StringView kSourceKey = "source";
        constexpr StringView kPackKey = "pack";

        /// What a path names in a library
        struct SpriteTarget {
            /// The position of the entry; empty when the path names the list as a whole
            Optional<size_t> entry;
            /// What the path says inside the entry; empty for the entry itself
            PropertyPath inner;

            /// Whether the segment @p at of the path inside the entry is the field @p name
            [[nodiscard]] bool IsField(size_t at, StringView name) const {
                return at < inner.segments.size() && inner.segments[at].kind == PathSegmentKind::Field && StringView(inner.segments[at].text) == name;
            }

            [[nodiscard]] bool IsAtlasName() const {
                return inner.segments.size() == 2 && IsField(0, kAtlasKey) && IsField(1, kNameKey);
            }
        };

        std::unexpected<ControlError> Refuse(PropertyErrorCode code, String message) {
            return std::unexpected(MakePropertyControlError({code, std::move(message)}));
        }

        /// The error of an access inside the entry of @p target, which names only the path inside it
        std::unexpected<ControlError> RefuseInner(const SpriteTarget& target, const PropertyError& error) {
            return Refuse(error.code, Format("{}[{}]: {}", kSpritesKey, *target.entry, error.message));
        }

        std::unexpected<ControlError> RefuseNoValue() {
            return Refuse(PropertyErrorCode::not_a_value, "the path names the list or an entry, not a value");
        }

        std::expected<SpriteTarget, ControlError> Resolve(const TextureLibrary& library, StringView path) {
            std::expected<PropertyPath, PathError> parsed = ParsePropertyPath(path);
            if (!parsed) {
                return Refuse(parsed.error().code, parsed.error().message);
            }
            const Vector<PathSegment>& segments = parsed->segments;
            if (StringView(segments.front().text) != kSpritesKey) {
                return Refuse(PropertyErrorCode::not_found, Format("the library holds '{}' alone", kSpritesKey));
            }
            SpriteTarget target;
            if (segments.size() == 1) {
                return target;
            }
            const PathSegment& index = segments[1];
            if (index.kind != PathSegmentKind::Index || index.index >= library.GetAll().size()) {
                return Refuse(PropertyErrorCode::not_found, Format("the list '{}' takes an index below {}", kSpritesKey, library.GetAll().size()));
            }
            target.entry = index.index;
            target.inner.segments.assign(segments.begin() + 2, segments.end());
            return target;
        }

        std::expected<PropertyValue, ControlError> ReadTarget(const TextureLibrary& library, const SpriteTarget& target) {
            if (!target.entry || target.inner.segments.empty()) {
                return RefuseNoValue();
            }
            const SpriteEntry& entry = library.GetAll()[*target.entry];
            if (!entry.atlas && target.IsAtlasName()) {
                return PropertyValue(std::in_place_type<String>);
            }
            std::expected<PropertyValue, PropertyError> value = GetProperty(TypedRef::Of(entry), target.inner);
            if (!value) {
                return RefuseInner(target, value.error());
            }
            return std::move(*value);
        }

        void WriteEntry(const SpriteEntry& entry, JsonWriter& writer) {
            JsonStreamSerializer serializer(writer);
            entry.Serialize(serializer);
            serializer.Finish();
        }

        String TextOf(const SpriteEntry& entry) {
            String text;
            JsonWriter writer(text);
            WriteEntry(entry, writer);
            return text;
        }

        /// Whether the file would hold the same for both
        bool SameSprite(const SpriteEntry& a, const SpriteEntry& b) {
            return TextOf(a) == TextOf(b);
        }

        /// The rules that refuse a write whatever its value
        std::expected<void, ControlError> RequireWritable(const SpriteEntry& entry, const SpriteTarget& target) {
            if (IsPackedSprite(entry) && (target.IsField(0, kTextureKey) || target.IsField(0, kRectKey) || target.IsField(0, kAtlasKey))) {
                return Refuse(PropertyErrorCode::read_only, Format("'{}' is packed on '{}': unpack first", entry.name.ToStringView(), entry.atlas->name.ToStringView()));
            }
            if (target.IsField(0, kAtlasKey) && (target.IsField(1, kSourceKey) || target.IsField(1, kPackKey))) {
                return Refuse(PropertyErrorCode::read_only, Format("'{}.{}' and '{}.{}' are written by Pack", kAtlasKey, kSourceKey, kAtlasKey, kPackKey));
            }
            return {};
        }

        std::unexpected<ControlError> RefuseParams(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// A JSON scalar as the value of a leaf, as `doc_set` reads its `value`
        Optional<PropertyValue> ScalarValue(JsonView value) {
            switch (value.Kind()) {
                case JsonKind::Bool:
                    return PropertyValue(std::in_place_type<bool>, *value.AsBool());
                case JsonKind::Integer:
                    if (const Optional<int64_t> number = value.AsInt64()) {
                        return PropertyValue(std::in_place_type<int64_t>, *number);
                    }
                    if (const Optional<uint64_t> number = value.AsUint64()) {
                        return PropertyValue(std::in_place_type<uint64_t>, *number);
                    }
                    [[fallthrough]];
                case JsonKind::Number: {
                    const Optional<double> number = value.AsDouble();
                    if (!number || !std::isfinite(*number)) {
                        return std::nullopt;
                    }
                    return PropertyValue(std::in_place_type<double>, *number);
                }
                case JsonKind::String: {
                    String text;
                    value.ReadText(text);
                    return PropertyValue(std::in_place_type<String>, std::move(text));
                }
                default:
                    return std::nullopt;
            }
        }

        /// The reader of a put: strict, so an unknown key or a wrong type is an error and nothing is half read
        std::expected<void, ControlError> ReadStrictly(JsonView value, FunctionRef<void(IDeserializer&)> read, StringView what) {
            if (!value.IsObject()) {
                return RefuseParams(Format("{} is an object, as doc_get shows it", what));
            }
            JsonDeserializer reader;
            reader.SetDiagnostics(DiagnosticsMode::Error);
            reader.Load(value);
            read(reader);
            reader.FinishLoad();
            if (reader.HasErrors()) {
                const DeserializeError& first = reader.GetErrors().front();
                return RefuseParams(Format("the value does not read as {}: {}: {}", what, first.path, first.errorMessage));
            }
            return {};
        }

        /// The entry a file would hold for @p value; what it leaves out is the default
        std::expected<SpriteEntry, ControlError> ReadEntry(JsonView value) {
            SpriteEntry entry;
            if (auto read = ReadStrictly(value, [&entry](IDeserializer& reader) { entry.Deserialize(reader); }, "a sprite"); !read) {
                return std::unexpected(read.error());
            }
            return entry;
        }

        /// Replaces the field @p name of @p entry by @p value, read strictly: the field's own reader, so a refused value keeps the old one and a key left out is the default
        std::expected<void, ControlError> ReadField(SpriteEntry& entry, StringView name, JsonView value) {
            for (const FieldDesc& field : TypedRef::Of(entry).type->fields) {
                if (field.name != name || field.load == nullptr) {
                    continue;
                }
                const String wrapped = Format(R"({{"{}":{}}})", name, value.Raw());
                JsonDeserializer reader;
                reader.SetDiagnostics(DiagnosticsMode::Error);
                reader.Load(StringView(wrapped));
                field.load(&entry, reader);
                reader.FinishLoad();
                if (reader.HasErrors()) {
                    const DeserializeError& first = reader.GetErrors().front();
                    return RefuseParams(Format("the value does not read as '{}': {}: {}", name, first.path, first.errorMessage));
                }
                return {};
            }
            return Refuse(PropertyErrorCode::not_found, Format("a sprite has no readable field '{}'", name));
        }

        PoolString GroupOf(const SpriteEntry& entry) {
            return entry.atlas ? entry.atlas->name : PoolString();
        }

        bool HasPackedParts(const SpriteEntry& entry) {
            return entry.atlas && (entry.atlas->source || entry.atlas->pack);
        }

        /// What of the link only Pack writes, as text to compare: the source of a packed sprite and the settings of the group
        String PackedPartsOf(const SpriteEntry& entry) {
            SpriteEntry probe;
            if (entry.atlas) {
                probe.atlas = entry.atlas;
                probe.atlas->name = PoolString();
            }
            return TextOf(probe);
        }

        /// The link of a sprite put into group @p group: a bare one, as `SetSpriteAtlas` makes it; an empty name is no link
        std::expected<Optional<SpriteAtlasLink>, ControlError> LinkTo(PoolString group) {
            if (group.Empty()) {
                return Optional<SpriteAtlasLink>();
            }
            if (!IsValidSpriteName(group.ToStringView())) {
                return Refuse(PropertyErrorCode::out_of_range, Format("'{}' is not an atlas name: use 1 to {} letters, digits, _ or -", group.ToStringView(), kMaxSpriteNameLength));
            }
            SpriteAtlasLink link;
            link.name = group;
            return Optional<SpriteAtlasLink>(std::move(link));
        }

        /**
         * The rules of a leaf write for an entry that was replaced whole or in a part: what `RequireWritable` refuses by path is read off the result. A group that
         * changed is `SetSpriteAtlas`'s: a bare link, the settings of the old group dropped
         */
        std::expected<void, ControlError> CheckResult(const SpriteEntry& before, SpriteEntry& after) {
            if (IsPackedSprite(before)) {
                SpriteEntry probe = after;
                probe.name = before.name;
                probe.mipmaps = before.mipmaps;
                probe.compress = before.compress;
                if (!SameSprite(probe, before)) {
                    return Refuse(PropertyErrorCode::read_only,
                                  Format("'{}' is packed on '{}': unpack first; only its name, mipmaps and compress take a write", before.name.ToStringView(), before.atlas->name.ToStringView()));
                }
                return {};
            }
            // A link with no name and nothing of Pack's is no link
            if (after.atlas && after.atlas->name.Empty() && !HasPackedParts(after)) {
                after.atlas.reset();
            }
            const bool regrouped = GroupOf(after) != GroupOf(before);
            if (PackedPartsOf(after) != PackedPartsOf(before) && !(regrouped && !HasPackedParts(after))) {
                return Refuse(PropertyErrorCode::read_only, Format("'{}.{}' and '{}.{}' are written by Pack", kAtlasKey, kSourceKey, kAtlasKey, kPackKey));
            }
            if (regrouped) {
                auto link = LinkTo(GroupOf(after));
                if (!link) {
                    return std::unexpected(link.error());
                }
                after.atlas = std::move(*link);
            }
            return {};
        }

        std::expected<void, ControlError> CheckNewName(const TextureLibrary& library, const SpriteEntry& entry) {
            if (entry.name.Empty()) {
                return Refuse(PropertyErrorCode::out_of_range, "a sprite needs a name");
            }
            if (library.GetSprite(entry.name) != nullptr) {
                return Refuse(PropertyErrorCode::out_of_range, Format("a sprite named '{}' already exists", entry.name.ToStringView()));
            }
            return {};
        }

        /// The path of a list edit: it ends at the list
        std::expected<void, ControlError> RequireListPath(StringView path) {
            std::expected<PropertyPath, PathError> parsed = ParsePropertyPath(path);
            if (!parsed) {
                return Refuse(parsed.error().code, parsed.error().message);
            }
            const Vector<PathSegment>& segments = parsed->segments;
            if (StringView(segments.front().text) != kSpritesKey) {
                return Refuse(PropertyErrorCode::not_found, Format("the library holds '{}' alone", kSpritesKey));
            }
            if (segments.size() != 1) {
                return Refuse(PropertyErrorCode::not_a_list, Format("the path has to end at the list '{}'", kSpritesKey));
            }
            return {};
        }

    }  // namespace

    std::expected<PropertyValue, ControlError> ReadSpriteValue(const TextureLibrary& library, StringView path) {
        const auto target = Resolve(library, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        return ReadTarget(library, *target);
    }

    std::expected<Optional<SpriteChange>, ControlError> WriteSpriteValue(TextureLibrary& library, StringView path, const PropertyValue& value) {
        const auto target = Resolve(library, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (!target->entry || target->inner.segments.empty()) {
            return RefuseNoValue();
        }
        // Copies: the library moves under a reference to its entry
        SpriteChange change;
        change.before = library.GetAll()[*target->entry];
        change.after = change.before;
        if (const auto writable = RequireWritable(change.before, *target); !writable) {
            return std::unexpected(writable.error());
        }

        if (target->IsAtlasName()) {
            const String* const group = std::get_if<String>(&value);
            if (group == nullptr) {
                return Refuse(PropertyErrorCode::type_mismatch, Format("'{}.{}' takes a text", kAtlasKey, kNameKey));
            }
            const std::expected<bool, String> set = SetSpriteAtlas(library, change.before.name, *group);
            if (!set) {
                return Refuse(PropertyErrorCode::out_of_range, set.error());
            }
            if (!*set) {
                return std::nullopt;
            }
            change.after = *library.GetSprite(change.before.name);
            return Optional<SpriteChange>(std::move(change));
        }

        // On the copy, so that a refused write changes nothing
        if (const auto written = SetClientProperty(TypedRef::Of(change.after), target->inner, value, /*authoring=*/true); !written) {
            return RefuseInner(*target, written.error());
        }
        if (SameSprite(change.before, change.after)) {
            return std::nullopt;
        }
        // Rename keeps the entry's place, which adding the new name would not
        if (change.after.name != change.before.name) {
            if (!library.Rename(change.before.name, change.after.name)) {
                return Refuse(PropertyErrorCode::out_of_range,
                              change.after.name.Empty() ? String("a sprite needs a name") : Format("a sprite named '{}' already exists", change.after.name.ToStringView()));
            }
        }
        library.AddOrUpdate(change.after);
        return Optional<SpriteChange>(std::move(change));
    }

    bool ReplaceSprite(TextureLibrary& library, const SpriteEntry& from, const SpriteEntry& to) {
        const SpriteEntry* const held = library.GetSprite(from.name);
        if (held == nullptr || !SameSprite(*held, from) || !library.Rename(from.name, to.name)) {
            return false;
        }
        library.AddOrUpdate(to);
        return true;
    }

    std::expected<Optional<SpriteChange>, ControlError> PutSprite(TextureLibrary& library, StringView path, JsonView value) {
        const auto target = Resolve(library, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (!target->entry) {
            return std::unexpected(
                MakeControlError(ControlErrors::kNotEditable, Format("the list '{}' is changed by doc_list_insert and doc_list_remove: put a sprite or a part of one", kSpritesKey)));
        }
        SpriteChange change;
        change.before = library.GetAll()[*target->entry];
        change.after = change.before;

        if (target->inner.segments.empty()) {
            std::expected<SpriteEntry, ControlError> read = ReadEntry(value);
            if (!read) {
                return std::unexpected(read.error());
            }
            change.after = std::move(*read);
        } else if (const Optional<PropertyValue> leaf = ScalarValue(value)) {
            return WriteSpriteValue(library, path, *leaf);
        } else {
            if (const auto writable = RequireWritable(change.before, *target); !writable) {
                return std::unexpected(writable.error());
            }
            const bool isRect = target->inner.segments.size() == 1 && target->IsField(0, kRectKey);
            if (!isRect) {
                return RefuseInner(*target, {PropertyErrorCode::type_mismatch, Format("'{}' takes no object or list: put the sprite or its '{}', or write a leaf", path, kRectKey)});
            }
            if (auto read = ReadField(change.after, kRectKey, value); !read) {
                return std::unexpected(read.error());
            }
        }

        if (const auto allowed = CheckResult(change.before, change.after); !allowed) {
            return std::unexpected(allowed.error());
        }
        if (SameSprite(change.before, change.after)) {
            return std::nullopt;
        }
        if (change.after.name != change.before.name) {
            if (const auto free = CheckNewName(library, change.after); !free) {
                return std::unexpected(free.error());
            }
            // Rename keeps the entry's place, which adding the new name would not
            if (!library.Rename(change.before.name, change.after.name)) {
                return Refuse(PropertyErrorCode::out_of_range, "the sprite cannot be renamed");
            }
        }
        library.AddOrUpdate(change.after);
        return Optional<SpriteChange>(std::move(change));
    }

    std::expected<SpriteListEdit, ControlError> InsertSprite(TextureLibrary& library, StringView path, Optional<size_t> at, Optional<JsonView> value) {
        if (const auto listed = RequireListPath(path); !listed) {
            return std::unexpected(listed.error());
        }
        const size_t size = library.GetAll().size();
        if (at && *at > size) {
            return Refuse(PropertyErrorCode::out_of_range, Format("the list '{}' takes a position up to {}", kSpritesKey, size));
        }
        SpriteEntry entry;
        if (value) {
            std::expected<SpriteEntry, ControlError> read = ReadEntry(*value);
            if (!read) {
                return std::unexpected(read.error());
            }
            entry = std::move(*read);
        }
        // Nothing of the library is before it: a new sprite owns no part of a pack
        SpriteEntry nothing;
        if (const auto allowed = CheckResult(nothing, entry); !allowed) {
            return std::unexpected(allowed.error());
        }
        if (const auto free = CheckNewName(library, entry); !free) {
            return std::unexpected(free.error());
        }
        const size_t position = at.value_or(size);
        if (!library.Insert(entry, position)) {
            return Refuse(PropertyErrorCode::out_of_range, "the sprite cannot be inserted");
        }
        return SpriteListEdit{std::move(entry), position, library.GetAll().size()};
    }

    std::expected<SpriteListEdit, ControlError> RemoveSprite(TextureLibrary& library, StringView path, size_t at) {
        if (const auto listed = RequireListPath(path); !listed) {
            return std::unexpected(listed.error());
        }
        if (at >= library.GetAll().size()) {
            return Refuse(PropertyErrorCode::out_of_range, Format("the list '{}' takes an index below {}", kSpritesKey, library.GetAll().size()));
        }
        SpriteEntry entry = library.GetAll()[at];
        library.Remove(entry.name);
        return SpriteListEdit{std::move(entry), at, library.GetAll().size()};
    }

    Optional<size_t> PlaceSprite(TextureLibrary& library, const SpriteEntry& entry, size_t at) {
        const size_t position = std::min(at, library.GetAll().size());
        if (!library.Insert(entry, position)) {
            return std::nullopt;
        }
        return position;
    }

    Optional<size_t> TakeSpriteOut(TextureLibrary& library, const SpriteEntry& entry) {
        const SpriteEntry* const held = library.GetSprite(entry.name);
        if (held == nullptr || !SameSprite(*held, entry)) {
            return std::nullopt;
        }
        const size_t position = static_cast<size_t>(held - library.GetAll().data());
        library.Remove(entry.name);
        return position;
    }

    std::expected<void, ControlError> WriteSpriteSnapshot(const TextureLibrary& library, StringView path, JsonWriter& writer) {
        if (path.empty()) {
            JsonStreamSerializer serializer(writer);
            library.Write(serializer);
            serializer.Finish();
            return {};
        }
        const auto target = Resolve(library, path);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (!target->entry) {
            writer.BeginArray();
            for (const SpriteEntry& entry : library.GetAll()) {
                WriteEntry(entry, writer);
            }
            writer.EndArray();
            return {};
        }
        const SpriteEntry& entry = library.GetAll()[*target->entry];
        if (target->inner.segments.empty()) {
            WriteEntry(entry, writer);
            return {};
        }
        const std::expected<PropertyValue, ControlError> leaf = ReadTarget(library, *target);
        if (leaf) {
            WritePropertyValue(writer, *leaf);
            return {};
        }
        if (leaf.error().code != EnumUtils<PropertyErrorCode>::ToString(PropertyErrorCode::not_a_value)) {
            return std::unexpected(leaf.error());
        }
        return WriteSnapshotPart(TextOf(entry), *TypedRef::Of(entry).type, target->inner, path, writer);
    }

}  // namespace BECore
