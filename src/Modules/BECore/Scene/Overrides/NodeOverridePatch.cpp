#include "NodeOverridePatch.h"

#include <BECore/Config/XmlDepth.h>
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

        /// Whether @p element is a node of the tree of the `<node>` @p root: @p root itself, or a `<node>` in the `<children>` of one
        bool IsNodeOfTree(pugi::xml_node element, pugi::xml_node root) {
            while (element && StringView{element.name()} == kNodeElementName) {
                if (element == root) {
                    return true;
                }
                const pugi::xml_node list = element.parent();
                if (StringView{list.name()} != kChildrenElementName) {
                    return false;
                }
                element = list.parent();
            }
            return false;
        }

        void ApplySet(pugi::xml_node root, pugi::xml_node found, const NodePatch& patch, Vector<String>& warnings, FunctionRef<void(pugi::xml_node)> placed) {
            const bool isNode = IsNodeOfTree(found, root);
            const bool writesRef = isNode && patch.element.attribute(kNodeRefAttribute.data());
            const pugi::xml_attribute held = found.attribute(kNodeRefAttribute.data());
            const bool hadRef = !held.empty();
            const String oldRef = writesRef ? String(held.value()) : String();
            MergeOverrideFields(found, patch.element, kPatchPathAttribute);
            if (writesRef) {
                if (hadRef) {
                    SetXmlAttribute(found, kNodeRefAttribute.data(), oldRef.c_str());
                } else {
                    found.remove_attribute(kNodeRefAttribute.data());
                }
                Warn(warnings, patch, Format("the '{}' of a node cannot be set; ignored", kNodeRefAttribute));
            }

            // Only what the patch wrote is told of: the list it wrote into a node, or the nodes it wrote into a list
            if (isNode && patch.element.child(kChildrenElementName.data())) {
                for (pugi::xml_node list = found.child(kChildrenElementName.data()); list; list = list.next_sibling(kChildrenElementName.data())) {
                    VisitListedNodes(list, placed);
                }
            } else if (patch.element.child(kNodeElementName.data()) && StringView{found.name()} == kChildrenElementName && IsNodeOfTree(found.parent(), root)) {
                VisitListedNodes(found, placed);
            }
        }

        /// False when the patch is skipped, which the last of @p warnings says
        bool ApplyAdd(pugi::xml_node target, const NodePatch& patch, Vector<String>& warnings, FunctionRef<void(pugi::xml_node)> placed) {
            const NodeOverrideStep& last = patch.path.back();
            pugi::xml_node parent = ResolveNodeOverridePath(target, Span<const NodeOverrideStep>{patch.path.data(), patch.path.size() - 1});
            if (!parent) {
                Warn(warnings, patch, "there is no element to add into; skipped");
                return false;
            }

            pugi::xml_node list = FindOnlyChildElement(parent, last.field);
            if (!list) {
                const String field{last.field};
                // Several elements of the name are no one list, and beside an attribute of the name an element is a second spelling
                if (parent.child(field.c_str()) || parent.attribute(field.c_str())) {
                    Warn(warnings, patch, Format("'{}' is no list there; skipped", last.field));
                    return false;
                }
                list = parent.append_child(field.c_str());
            } else if (FindSelectedElement(list, *last.selector)) {
                Warn(warnings, patch, Format("the list holds '{}' already; skipped", last.selector->value));
                return false;
            }

            const pugi::xml_node item = patch.element.find_child([](pugi::xml_node child) { return child.type() == pugi::node_element; });
            pugi::xml_node added;
            if (patch.anchor) {
                if (const pugi::xml_node anchor = FindSelectedElement(list, *patch.anchor)) {
                    added = patch.anchorIsBefore ? list.insert_copy_before(item, anchor) : list.insert_copy_after(item, anchor);
                } else {
                    Warn(warnings, patch, Format("there is no item '{}' to place it at; added at the end", patch.anchorText));
                }
            }
            if (!added) {
                added = list.append_copy(item);
            }
            if (IsNodeOfTree(added, target)) {
                placed(added);
            } else if (StringView{added.name()} == kChildrenElementName && IsNodeOfTree(added.parent(), target)) {
                VisitListedNodes(added, placed);
            }
            return true;
        }

        /// False when the patch is skipped, which the last of @p warnings says
        bool ApplyPatch(pugi::xml_node target, const NodePatch& patch, Vector<String>& warnings, FunctionRef<void(pugi::xml_node)> placed) {
            if (patch.kind == NodePatchKind::Add) {
                return ApplyAdd(target, patch, warnings, placed);
            }
            pugi::xml_node found = ResolveNodeOverridePath(target, patch.path);
            if (!found) {
                Warn(warnings, patch, "the target is not there; skipped");
                return false;
            }
            if (patch.kind == NodePatchKind::Set) {
                ApplySet(target, found, patch, warnings, placed);
            } else {
                RemoveSubtree(found);
            }
            return true;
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
            // RemoveSubtree and not remove_child: patches can compose a tree deeper than the files they are written in
            while (const pugi::xml_node old = target.child(attr.name())) {
                RemoveSubtree(old);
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
                RemoveSubtree(old);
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
        ApplyNodePatches(target, source, warnings, [](pugi::xml_node) {});
    }

    void ApplyNodePatches(pugi::xml_node target, pugi::xml_node source, Vector<String>& warnings, FunctionRef<void(pugi::xml_node)> placed, Vector<String>* skippedWrites) {
        for (pugi::xml_node child = source.first_child(); child; child = child.next_sibling()) {
            if (!IsNodePatchElement(child)) {
                continue;
            }
            if (const auto patch = ReadPatch(child)) {
                if (!ApplyPatch(target, *patch, warnings, placed) && patch->kind != NodePatchKind::Remove && skippedWrites != nullptr) {
                    skippedWrites->push_back(warnings.back());
                }
            } else {
                warnings.push_back(patch.error());
            }
        }
    }

}  // namespace BECore
