#include "NodeFileEdits.h"

#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/Diff/ValueAccess.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/AssetInspector/NodeFileView.h>

namespace BECore {

    namespace {

        constexpr StringView kEnabledPath = "enabled";
        constexpr StringView kLayerPath = "layer";

        /// What a window cannot write: the places a patch can name but a leaf write cannot reach
        std::unexpected<String> RefusePlace(StringView type, StringView path, StringView why) {
            return std::unexpected(Format("'{}' of {}: {}, which a node file window does not edit", path, type, why));
        }

        /// The element that holds the value of a patch op text, or an empty node when it holds none (an `Optional` that is empty, a pointer that is null)
        pugi::xml_node FindValue(pugi::xml_document& document, StringView text) {
            if (!document.load_buffer(text.data(), text.size())) {
                return {};
            }
            const pugi::xml_node root = document.document_element();
            return root.attribute(kPatchValueKey.data()) ? root : root.child(kPatchValueKey.data());
        }

        /**
         * @brief Appends the leaves a whole replacement of the compound at @p path stands for: `rotation` of a `Quat` is `rotation.x`, `rotation.y`, ...
         *
         * A struct that writes itself as a few attributes (`Quat`, `Color`) is a leaf to the diff, but its members are leaves to the writes. A value that
         * is anything else, or whose members the document cannot name, is not appended and the answer is false.
         */
        bool AppendMembers(const IComponent& reference, const IComponent& edited, const ReflectedPatchOp& op, Vector<ContentWrite>& writes) {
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
                const std::expected<PropertyValue, PropertyError> value = GetProperty(TypedRef::Of(edited), member);
                if (!value || !GetProperty(TypedRef::Of(reference), member)) {
                    return false;
                }
                writes.push_back({member, *value});
            }
            size_t beforeMembers = 0;
            for (const pugi::xml_attribute ignored : before.attributes()) {
                static_cast<void>(ignored);
                ++beforeMembers;
            }
            return members == beforeMembers;
        }

        struct Target {
            ContentAddress address;
            Vector<ContentWrite> writes;
        };

    }  // namespace

    namespace NodeFileEdits {

        std::expected<Vector<ContentWrite>, String> CollectWrites(const IComponent& reference, const IComponent& edited) {
            Vector<ContentWrite> writes;
            const StringView type = edited.GetTypeMeta().typeName;
            const std::expected<ReflectedPatch, PatchError> patch = ReflectedDiff(TypedRef::Of(reference), TypedRef::Of(edited));
            if (!patch) {
                return std::unexpected(Format("{} cannot be compared: {}", type, patch.error().message));
            }
            for (const ReflectedPatchOp& op : patch->ops) {
                if (op.kind != PatchOpKind::Set) {
                    return RefusePlace(type, op.path, "an element of a list was added or removed");
                }
                pugi::xml_document beforeText;
                pugi::xml_document afterText;
                if (!FindValue(beforeText, op.before) || !FindValue(afterText, op.after)) {
                    return RefusePlace(type, op.path, "an optional was engaged or emptied or a pointer was set or cleared");
                }
                const std::expected<PropertyValue, PropertyError> before = GetProperty(TypedRef::Of(reference), op.path);
                const std::expected<PropertyValue, PropertyError> after = GetProperty(TypedRef::Of(edited), op.path);
                if (before && after) {
                    writes.push_back({op.path, *after});
                } else if (!AppendMembers(reference, edited, op, writes)) {
                    return RefusePlace(type, op.path, "a whole list, a pointer, a variant or a value without members was replaced");
                }
            }
            if (reference.IsEnabled() != edited.IsEnabled()) {
                writes.push_back({String(kEnabledPath), PropertyValue(std::in_place_type<bool>, edited.IsEnabled())});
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

        std::expected<void, String> Apply(NodeFileDocument& document, const NodeFileView& view) {
            const SceneNode* const edited = view.GetSelected();
            const SceneNode* const reference = view.GetSelectedReference();
            if (edited == nullptr || reference == nullptr) {
                return {};
            }
            const auto& editedComponents = edited->GetComponents();
            const auto& referenceComponents = reference->GetComponents();
            if (editedComponents.size() != referenceComponents.size()) {
                return std::unexpected(String("the components of the node were added or removed, which a node file window does not edit"));
            }
            Vector<Target> targets;
            if (Vector<ContentWrite> writes = CollectNodeWrites(*reference, *edited); !writes.empty()) {
                targets.push_back({NodeFileView::AddressOf(*edited), std::move(writes)});
            }
            for (size_t i = 0; i < editedComponents.size(); ++i) {
                auto writes = CollectWrites(*referenceComponents[i], *editedComponents[i]);
                if (!writes) {
                    return std::unexpected(std::move(writes.error()));
                }
                if (!writes->empty()) {
                    targets.push_back({NodeFileView::AddressOf(*edited, editedComponents[i].Get()), std::move(*writes)});
                }
            }
            for (const Target& target : targets) {
                if (const auto written = document.SetMany(target.address, Span<const ContentWrite>(target.writes.data(), target.writes.size())); !written) {
                    return std::unexpected(written.error().message);
                }
            }
            return {};
        }

    }  // namespace NodeFileEdits

}  // namespace BECore
