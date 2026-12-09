#include "NodeFileWrites.h"

#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/Diff/ValueAccess.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    namespace {

        constexpr StringView kEnabledPath = "enabled";
        constexpr StringView kLayerPath = "layer";

        /// What a leaf write cannot say: the places a patch can name but a leaf write cannot reach
        std::unexpected<String> RefusePlace(StringView type, StringView path, StringView why) {
            return std::unexpected(Format("'{}' of {}: {}, which a write into a node file cannot say", path, type, why));
        }

        /// The element that holds the value of a patch op text, or an empty node when it holds none (an `Optional` that is empty, a pointer that is null)
        pugi::xml_node FindValue(pugi::xml_document& document, StringView text) {
            if (!document.load_buffer(text.data(), text.size())) {
                return {};
            }
            const pugi::xml_node root = document.document_element();
            return root.attribute(kPatchValueKey.data()) ? root : root.child(kPatchValueKey.data());
        }

        /// @p path of an object that stands at @p prefix of a component
        String PlaceBelow(StringView prefix, StringView path) {
            return prefix.empty() ? String(path) : Format("{}.{}", prefix, path);
        }

        /**
         * @brief Appends the leaves a whole replacement of the compound at @p path stands for: `rotation` of a `Quat` is `rotation.x`, `rotation.y`, ...
         *
         * A struct that writes itself as a few attributes (`Quat`, `Color`) is a leaf to the diff, but its members are leaves to the writes. A value that
         * is anything else, or whose members the document cannot name, is not appended and the answer is false.
         */
        bool AppendMembers(const TypedRef& reference, const TypedRef& edited, StringView prefix, const ReflectedPatchOp& op, Vector<ContentWrite>& writes) {
            pugi::xml_document beforeText;
            pugi::xml_document afterText;
            const pugi::xml_node before = FindValue(beforeText, op.before);
            const pugi::xml_node after = FindValue(afterText, op.after);
            if (!before || !after || before.first_child() || after.first_child() || before.attribute(kPatchValueKey.data()) || after.attribute(kPatchValueKey.data())) {
                return false;
            }
            size_t members = 0;
            for (const pugi::xml_attribute now : after.attributes()) {
                const pugi::xml_attribute was = before.attribute(now.name());
                if (!was) {
                    return false;
                }
                ++members;
                if (StringView(was.value()) == StringView(now.value())) {
                    continue;
                }
                const String member = Format("{}.{}", op.path, now.name());
                const std::expected<PropertyValue, PropertyError> value = GetProperty(edited, member);
                if (!value || !GetProperty(reference, member)) {
                    return false;
                }
                writes.push_back({PlaceBelow(prefix, member), *value});
            }
            size_t beforeMembers = 0;
            for (const pugi::xml_attribute ignored : before.attributes()) {
                static_cast<void>(ignored);
                ++beforeMembers;
            }
            return members == beforeMembers;
        }

        /// The serialized name of the field a patch path starts at
        StringView HeadOf(StringView path) {
            const size_t end = path.find_first_of(".[");
            return end == StringView::npos ? path : path.substr(0, end);
        }

        bool IsWanted(Span<const StringView> onlyFields, StringView field) {
            if (onlyFields.empty()) {
                return true;
            }
            for (const StringView wanted : onlyFields) {
                if (wanted == field) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    namespace NodeFileWrites {

        std::expected<Vector<ContentWrite>, String> CollectObjectWrites(const TypedRef& reference, const TypedRef& edited, StringView prefix, Span<const StringView> onlyFields) {
            Vector<ContentWrite> writes;
            if (!reference || !edited) {
                return std::unexpected(String("an object that is not reflected cannot be compared"));
            }
            const StringView type = edited.type->Name();
            const std::expected<ReflectedPatch, PatchError> patch = ReflectedDiff(reference, edited);
            if (!patch) {
                return std::unexpected(Format("{} cannot be compared: {}", type, patch.error().message));
            }
            for (const ReflectedPatchOp& op : patch->ops) {
                if (!IsWanted(onlyFields, HeadOf(op.path))) {
                    continue;
                }
                if (op.kind != PatchOpKind::Set) {
                    return RefusePlace(type, op.path, "an element of a list was added or removed");
                }
                pugi::xml_document beforeText;
                pugi::xml_document afterText;
                if (!FindValue(beforeText, op.before) || !FindValue(afterText, op.after)) {
                    return RefusePlace(type, op.path, "an optional was engaged or emptied or a pointer was set or cleared");
                }
                const std::expected<PropertyValue, PropertyError> before = GetProperty(reference, op.path);
                const std::expected<PropertyValue, PropertyError> after = GetProperty(edited, op.path);
                if (before && after) {
                    writes.push_back({PlaceBelow(prefix, op.path), *after});
                } else if (!AppendMembers(reference, edited, prefix, op, writes)) {
                    return RefusePlace(type, op.path, "a whole list, a pointer, a variant or a value without members was replaced");
                }
            }
            return writes;
        }

        std::expected<Vector<ContentWrite>, String> CollectWrites(const IComponent& reference, const IComponent& edited, Span<const StringView> onlyFields) {
            auto writes = CollectObjectWrites(TypedRef::Of(reference), TypedRef::Of(edited), {}, onlyFields);
            if (writes && reference.IsEnabled() != edited.IsEnabled() && IsWanted(onlyFields, kEnabledPath)) {
                writes->push_back({String(kEnabledPath), PropertyValue(std::in_place_type<bool>, edited.IsEnabled())});
            }
            return writes;
        }

        Vector<ContentWrite> CollectNodeWrites(const SceneNode& reference, const SceneNode& edited) {
            Vector<ContentWrite> writes;
            if (reference.GetLayer() != edited.GetLayer()) {
                writes.push_back({String(kLayerPath), PropertyValue(std::in_place_type<int64_t>, edited.GetLayer())});
            }
            return writes;
        }

    }  // namespace NodeFileWrites

}  // namespace BECore
