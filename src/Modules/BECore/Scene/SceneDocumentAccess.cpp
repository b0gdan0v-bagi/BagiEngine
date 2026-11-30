#include "SceneDocumentAccess.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Widgets/ContentSnapshot.h>

namespace BECore {

    namespace {

        constexpr StringView kLayerPath = "layer";
        constexpr StringView kNamePath = "name";

        std::unexpected<ControlError> Refuse(PropertyErrorCode code, String message) {
            return std::unexpected(MakePropertyControlError({code, std::move(message)}));
        }

        /// Success for a path a node answers itself, else why it is none
        std::expected<void, ControlError> RequireNodePath(StringView path) {
            if (path == kLayerPath || path == kNamePath) {
                return {};
            }
            if (const auto parsed = ParsePropertyPath(path); !parsed) {
                return Refuse(parsed.error().code, parsed.error().message);
            }
            return Refuse(PropertyErrorCode::not_found, Format("without 'component' an address reaches '{}' and '{}' of a node", kLayerPath, kNamePath));
        }

        std::expected<int32_t, ControlError> ReadLayer(const PropertyValue& value) {
            if (const int64_t* const number = std::get_if<int64_t>(&value)) {
                if (!std::in_range<int32_t>(*number)) {
                    return Refuse(PropertyErrorCode::out_of_range, Format("{} does not fit the field", *number));
                }
                return static_cast<int32_t>(*number);
            }
            // Above the range of int64_t, which ReadPropertyValue() gives as unsigned
            if (const uint64_t* const number = std::get_if<uint64_t>(&value)) {
                if (!std::in_range<int32_t>(*number)) {
                    return Refuse(PropertyErrorCode::out_of_range, Format("{} does not fit the field", *number));
                }
                return static_cast<int32_t>(*number);
            }
            return Refuse(PropertyErrorCode::type_mismatch, Format("'{}' takes an integer", kLayerPath));
        }

    }  // namespace

    std::expected<SceneDocumentTarget, ControlError> RequireDocumentTarget(SceneNode& root, const ContentAddress& address, StringView treeKind, StringView treeName) {
        SceneDocumentTarget target{{&root, root.GetRuntimeId(), {}}, nullptr};
        if (address.node) {
            auto node = RequireNodeBelow(root, *address.node, treeKind, treeName);
            if (!node) {
                return std::unexpected(std::move(node.error()));
            }
            target.node = std::move(*node);
        }
        if (address.component) {
            const auto component = RequireNodeComponent(target.node, *address.component, address.index);
            if (!component) {
                return std::unexpected(component.error());
            }
            target.component = *component;
        }
        return target;
    }

    std::expected<PropertyValue, ControlError> ReadDocumentValue(const SceneDocumentTarget& target, StringView path) {
        if (target.component != nullptr) {
            std::expected<PropertyValue, PropertyError> value = GetProperty(TypedRef::Of(*target.component), path);
            if (!value) {
                return std::unexpected(MakePropertyControlError(value.error()));
            }
            return std::move(*value);
        }
        if (const auto known = RequireNodePath(path); !known) {
            return std::unexpected(known.error());
        }
        if (path == kLayerPath) {
            return PropertyValue(std::in_place_type<int64_t>, target.node.node->GetLayer());
        }
        return PropertyValue(std::in_place_type<String>, String(target.node.node->GetName().ToStringView()));
    }

    std::expected<void, ControlError> WriteDocumentValue(const SceneDocumentTarget& target, StringView path, const PropertyValue& value, bool authoring,
                                                         FunctionRef<void(SceneNode&, int32_t)> setLayer) {
        if (target.component != nullptr) {
            if (const auto written = WriteComponentField(*target.component, path, value, authoring); !written) {
                return std::unexpected(MakePropertyControlError(written.error()));
            }
            return {};
        }
        if (auto known = RequireNodePath(path); !known) {
            return known;
        }
        if (path == kNamePath) {
            return Refuse(PropertyErrorCode::read_only, "the name of a node is not written by a document: scene_rename_node renames a node of the scene");
        }
        const std::expected<int32_t, ControlError> layer = ReadLayer(value);
        if (!layer) {
            return std::unexpected(layer.error());
        }
        setLayer(*target.node.node, *layer);
        return {};
    }

    std::expected<void, ControlError> WriteDocumentSnapshot(const SceneDocumentTarget& target, StringView path, JsonWriter& writer) {
        if (path.empty()) {
            if (target.component != nullptr) {
                target.component->WriteJson(writer);
            } else {
                target.node.node->WriteJson(writer);
            }
            return {};
        }
        const std::expected<PropertyValue, ControlError> leaf = ReadDocumentValue(target, path);
        if (leaf) {
            WritePropertyValue(writer, *leaf);
            return {};
        }
        if (target.component == nullptr || leaf.error().code != EnumUtils<PropertyErrorCode>::ToString(PropertyErrorCode::not_a_value)) {
            return std::unexpected(leaf.error());
        }
        const auto parsed = ParsePropertyPath(path);
        if (!parsed) {
            return Refuse(parsed.error().code, parsed.error().message);
        }
        String text;
        JsonWriter whole(text);
        target.component->WriteJson(whole);
        return WriteSnapshotPart(text, *TypedRef::Of(*target.component).type, *parsed, path, writer);
    }

}  // namespace BECore
