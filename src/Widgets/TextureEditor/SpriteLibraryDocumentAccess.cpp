#include "SpriteLibraryDocumentAccess.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/Widgets/ContentSnapshot.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>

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
