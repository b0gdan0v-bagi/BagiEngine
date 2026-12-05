#include "NodeOverridePatch.h"

#include <BECore/Scene/Overrides/NodeOverridePath.h>
#include <BECore/Scene/SceneNodeFiles.h>

namespace BECore {

    namespace {

        CORE_ENUM(NodePatchKind, uint8_t, Set, Add, Remove)

        /// A well formed patch element; its views are into the document of the element
        struct NodePatch {
            NodePatchKind kind = NodePatchKind::Set;
            pugi::xml_node element;
            StringView pathText;
            NodeOverridePath path;
            Optional<NodeOverrideSelector> anchor;  // of a patch-add
            StringView anchorText;
            bool anchorIsBefore = false;
        };

        Optional<NodePatchKind> KindOf(StringView name) {
            if (name == kPatchSetElementName) {
                return NodePatchKind::Set;
            }
            if (name == kPatchAddElementName) {
                return NodePatchKind::Add;
            }
            if (name == kPatchRemoveElementName) {
                return NodePatchKind::Remove;
            }
            return std::nullopt;
        }

        std::unexpected<String> Refuse(const NodePatch& patch, StringView reason) {
            return std::unexpected(Format("'{}' at '{}': {}", patch.element.name(), patch.pathText, reason));
        }

        std::expected<void, String> CheckSet(const NodePatch& patch) {
            bool sets = false;
            for (pugi::xml_attribute attr = patch.element.first_attribute(); attr; attr = attr.next_attribute()) {
                sets = sets || StringView{attr.name()} != kPatchPathAttribute;
            }
            for (pugi::xml_node child = patch.element.first_child(); child; child = child.next_sibling()) {
                if (IsNodePatchElement(child)) {
                    return Refuse(patch, Format("it holds the patch element '{}', which is no field", child.name()));
                }
                sets = sets || child.type() == pugi::node_element;
            }
            if (!sets) {
                return Refuse(patch, "it sets no field");
            }
            if (const StringView field = FindFieldInBothSpellings(patch.element, kPatchPathAttribute); !field.empty()) {
                return Refuse(patch, Format("field '{}' is written both as an attribute and as an element", field));
            }
            return {};
        }

        std::expected<void, String> CheckRemove(const NodePatch& patch) {
            for (pugi::xml_attribute attr = patch.element.first_attribute(); attr; attr = attr.next_attribute()) {
                if (StringView{attr.name()} != kPatchPathAttribute) {
                    return Refuse(patch, Format("unknown attribute '{}'", attr.name()));
                }
            }
            for (pugi::xml_node child = patch.element.first_child(); child; child = child.next_sibling()) {
                if (child.type() == pugi::node_element || child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
                    return Refuse(patch, "it has content");
                }
            }
            return {};
        }

        /// Checks a `patch-add` and fills the anchor of @p patch
        std::expected<void, String> ReadAdd(NodePatch& patch) {
            for (pugi::xml_attribute attr = patch.element.first_attribute(); attr; attr = attr.next_attribute()) {
                const StringView name = attr.name();
                if (name == kPatchPathAttribute) {
                    continue;
                }
                if (name != kPatchAfterAttribute && name != kPatchBeforeAttribute) {
                    return Refuse(patch, Format("unknown attribute '{}'", name));
                }
                if (patch.anchor) {
                    return Refuse(patch, Format("it has one of '{}' and '{}' at most", kPatchAfterAttribute, kPatchBeforeAttribute));
                }
                const auto anchor = ParseNodeOverrideSelector(attr.value());
                if (!anchor) {
                    return Refuse(patch, anchor.error());
                }
                patch.anchor = *anchor;
                patch.anchorText = attr.value();
                patch.anchorIsBefore = name == kPatchBeforeAttribute;
            }

            const Optional<NodeOverrideSelector>& key = patch.path.back().selector;
            if (!key) {
                return Refuse(patch, "the last step has no selector");
            }
            size_t items = 0;
            for (pugi::xml_node child = patch.element.first_child(); child; child = child.next_sibling()) {
                items += child.type() == pugi::node_element ? 1 : 0;
            }
            if (items != 1) {
                return Refuse(patch, "it holds exactly one element");
            }
            if (!FindSelectedElement(patch.element, *key)) {
                return Refuse(patch, Format("the '{}' of its element is not '{}'", key->attribute, key->value));
            }
            const auto isReference = [](pugi::xml_node node) { return StringView{node.name()} == kNodeElementName && !node.attribute(kNodeRefAttribute.data()).empty(); };
            if (patch.element.find_node(isReference)) {
                return Refuse(patch, "an added element holds no node reference");
            }
            return {};
        }

        std::expected<NodePatch, String> ReadPatch(pugi::xml_node element) {
            const Optional<NodePatchKind> kind = KindOf(element.name());
            if (!kind) {
                return std::unexpected(Format("unknown patch element '{}'", element.name()));
            }
            const pugi::xml_attribute pathAttribute = element.attribute(kPatchPathAttribute.data());
            if (!pathAttribute) {
                return std::unexpected(Format("'{}' has no '{}'", element.name(), kPatchPathAttribute));
            }

            NodePatch patch;
            patch.kind = *kind;
            patch.element = element;
            patch.pathText = pathAttribute.value();
            auto path = ParseNodeOverridePath(patch.pathText);
            if (!path) {
                return Refuse(patch, path.error());
            }
            patch.path = eastl::move(*path);

            std::expected<void, String> checked;
            switch (patch.kind) {
                case NodePatchKind::Set:
                    checked = CheckSet(patch);
                    break;
                case NodePatchKind::Add:
                    checked = ReadAdd(patch);
                    break;
                case NodePatchKind::Remove:
                    checked = CheckRemove(patch);
                    break;
            }
            if (!checked) {
                return std::unexpected(eastl::move(checked.error()));
            }
            return patch;
        }

        void Warn(Vector<String>& warnings, const NodePatch& patch, StringView what) {
            warnings.push_back(Format("'{}' at '{}': {}", patch.element.name(), patch.pathText, what));
        }

        void ApplyAdd(pugi::xml_node target, const NodePatch& patch, Vector<String>& warnings) {
            const NodeOverrideStep& last = patch.path.back();
            pugi::xml_node parent = ResolveNodeOverridePath(target, Span<const NodeOverrideStep>{patch.path.data(), patch.path.size() - 1});
            if (!parent) {
                Warn(warnings, patch, "there is no element to add into; skipped");
                return;
            }

            pugi::xml_node list = FindOnlyChildElement(parent, last.field);
            if (!list) {
                const String field{last.field};
                // Several elements of the name are no one list, and beside an attribute of the name an element is a second spelling
                if (parent.child(field.c_str()) || parent.attribute(field.c_str())) {
                    Warn(warnings, patch, Format("'{}' is no list there; skipped", last.field));
                    return;
                }
                list = parent.append_child(field.c_str());
            } else if (FindSelectedElement(list, *last.selector)) {
                Warn(warnings, patch, Format("the list holds '{}' already; skipped", last.selector->value));
                return;
            }

            const pugi::xml_node item = patch.element.find_child([](pugi::xml_node child) { return child.type() == pugi::node_element; });
            if (patch.anchor) {
                if (const pugi::xml_node anchor = FindSelectedElement(list, *patch.anchor)) {
                    if (patch.anchorIsBefore) {
                        list.insert_copy_before(item, anchor);
                    } else {
                        list.insert_copy_after(item, anchor);
                    }
                    return;
                }
                Warn(warnings, patch, Format("there is no item '{}' to place it at; added at the end", patch.anchorText));
            }
            list.append_copy(item);
        }

        void ApplyPatch(pugi::xml_node target, const NodePatch& patch, Vector<String>& warnings) {
            if (patch.kind == NodePatchKind::Add) {
                ApplyAdd(target, patch, warnings);
                return;
            }
            pugi::xml_node found = ResolveNodeOverridePath(target, patch.path);
            if (!found) {
                Warn(warnings, patch, "the target is not there; skipped");
                return;
            }
            if (patch.kind == NodePatchKind::Set) {
                MergeOverrideFields(found, patch.element, kPatchPathAttribute);
            } else {
                found.parent().remove_child(found);
            }
        }

    }  // namespace

    bool IsNodePatchElement(pugi::xml_node node) {
        return node.type() == pugi::node_element && StringView{node.name()}.starts_with(kPatchElementPrefix);
    }

    void SetXmlAttribute(pugi::xml_node node, const char* name, const char* value) {
        pugi::xml_attribute attr = node.attribute(name);
        if (!attr) {
            attr = node.append_attribute(name);
        }
        attr.set_value(value);
    }

    StringView FindFieldInBothSpellings(pugi::xml_node source, StringView keyAttribute) {
        for (pugi::xml_attribute attr = source.first_attribute(); attr; attr = attr.next_attribute()) {
            if (StringView{attr.name()} != keyAttribute && source.child(attr.name())) {
                return attr.name();
            }
        }
        return {};
    }

    void MergeOverrideFields(pugi::xml_node target, pugi::xml_node source, StringView keyAttribute) {
        for (pugi::xml_attribute attr = source.first_attribute(); attr; attr = attr.next_attribute()) {
            if (StringView{attr.name()} == keyAttribute) {
                continue;
            }
            while (target.remove_child(attr.name())) {
            }
            SetXmlAttribute(target, attr.name(), attr.value());
        }

        for (pugi::xml_node field = source.first_child(); field; field = field.next_sibling()) {
            // One pass per distinct name: a repeated element is copied together with its first one
            if (field.type() != pugi::node_element || IsNodePatchElement(field) || field.previous_sibling(field.name())) {
                continue;
            }
            const pugi::xml_node first = target.child(field.name());
            const bool empty = !field.first_attribute() && !field.first_child() && !field.next_sibling(field.name());
            // Back at its default: over a field spelled as an attribute that is the attribute gone, as an element no reader asks for would be reported unknown
            if (target.remove_attribute(field.name()) && empty && !first) {
                continue;
            }
            for (pugi::xml_node copy = field; copy; copy = copy.next_sibling(field.name())) {
                if (first) {
                    target.insert_copy_before(copy, first);
                } else {
                    target.append_copy(copy);
                }
            }
            for (pugi::xml_node old = first; old;) {
                const pugi::xml_node next = old.next_sibling(field.name());
                target.remove_child(old);
                old = next;
            }
        }
    }

    bool CheckNodePatches(pugi::xml_node source, String& error) {
        for (pugi::xml_node child = source.first_child(); child; child = child.next_sibling()) {
            if (!IsNodePatchElement(child)) {
                continue;
            }
            if (auto patch = ReadPatch(child); !patch) {
                error = eastl::move(patch.error());
                return false;
            }
        }
        return true;
    }

    void ApplyNodePatches(pugi::xml_node target, pugi::xml_node source, Vector<String>& warnings) {
        for (pugi::xml_node child = source.first_child(); child; child = child.next_sibling()) {
            if (!IsNodePatchElement(child)) {
                continue;
            }
            if (const auto patch = ReadPatch(child)) {
                ApplyPatch(target, *patch, warnings);
            } else {
                warnings.push_back(patch.error());
            }
        }
    }

}  // namespace BECore
