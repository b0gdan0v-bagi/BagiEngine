#include "NodeFileStructure.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        constexpr StringView kNameAttribute = "name";

        /// The list @p name of @p node; one that is missing is made where a save writes it: `<components>` ahead of `<children>`, which is last
        pugi::xml_node EnsureList(pugi::xml_node node, StringView name) {
            if (const pugi::xml_node list = node.child(name.data())) {
                return list;
            }
            if (name == kComponentsElementName) {
                if (const pugi::xml_node children = node.child(kChildrenElementName.data())) {
                    return node.insert_child_before(name.data(), children);
                }
            }
            return node.append_child(name.data());
        }

        /// A list that holds nothing is not written
        void DropIfEmpty(pugi::xml_node node, StringView name) {
            if (const pugi::xml_node list = node.child(name.data()); list && !list.first_child()) {
                node.remove_child(list);
            }
        }

        /// The element number @p index (from 0) named @p element of @p list; null when there are not that many
        pugi::xml_node NthElement(pugi::xml_node list, StringView element, size_t index) {
            for (pugi::xml_node child = list.child(element.data()); child; child = child.next_sibling(element.data())) {
                if (index-- == 0) {
                    return child;
                }
            }
            return {};
        }

        /// The @p ordinal-th element named @p element of @p list whose attribute @p attribute is @p value, with its place among the elements of that name
        struct Found {
            pugi::xml_node element;
            size_t place = 0;
        };

        Found FindByAttribute(pugi::xml_node list, StringView element, StringView attribute, StringView value, size_t ordinal) {
            size_t place = 0;
            for (pugi::xml_node child = list.child(element.data()); child; child = child.next_sibling(element.data()), ++place) {
                if (StringView{child.attribute(attribute.data()).value()} == value && ordinal-- == 0) {
                    return {child, place};
                }
            }
            return {};
        }

        void InsertAt(pugi::xml_node list, StringView element, size_t at, pugi::xml_node source) {
            if (const pugi::xml_node before = NthElement(list, element, at)) {
                list.insert_copy_before(source, before);
            } else {
                list.append_copy(source);
            }
        }

        StringView TypeNameOf(const IComponent& component) {
            return component.GetTypeMeta().typeName;
        }

        pugi::xml_document ElementOf(const IComponent& component) {
            pugi::xml_document holder;
            AppendComponentElement(holder, component, NodeWriteOptions{.skipDefaults = true});
            return holder;
        }

    }  // namespace

    StructureEdit InsertComponent(pugi::xml_node node, const IComponent& live, size_t at) {
        const StringView type = TypeNameOf(live);
        if (FindByAttribute(node.child(kComponentsElementName.data()), kComponentElementName, kComponentTypeAttribute, type, 0).element) {
            return std::unexpected(Format("a component of the class '{}' is there", type));
        }
        const pugi::xml_document written = ElementOf(live);
        InsertAt(EnsureList(node, kComponentsElementName), kComponentElementName, at, written.first_child());
        return {};
    }

    StructureEdit RemoveComponent(pugi::xml_node node, StringView type) {
        pugi::xml_node list = node.child(kComponentsElementName.data());
        const Found found = FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, 0);
        if (!found.element) {
            return std::unexpected(Format("there is no component of the class '{}'", type));
        }
        list.remove_child(found.element);
        DropIfEmpty(node, kComponentsElementName);
        return {};
    }

    StructureEdit ReplaceComponent(pugi::xml_node node, const IComponent& live) {
        const StringView type = TypeNameOf(live);
        pugi::xml_node list = node.child(kComponentsElementName.data());
        const Found found = FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, 0);
        if (!found.element) {
            return std::unexpected(Format("there is no component of the class '{}'", type));
        }
        const pugi::xml_document written = ElementOf(live);
        list.insert_copy_before(written.first_child(), found.element);
        list.remove_child(found.element);
        return {};
    }

    StructureEdit InsertChild(pugi::xml_node node, const SceneNode& live, size_t at, NodeFileLoaderRef loader, NodeFileChain chain) {
        pugi::xml_document written;
        Vector<LostNodeLink> lost;
        AppendChildNodeElement(written, live, loader, chain, lost);
        if (!written.first_child()) {
            return std::unexpected(Format("the node '{}' is made at run time: no file holds it", live.GetName().ToStringView()));
        }
        if (!lost.empty()) {
            return std::unexpected(Format("the instance '{}' cannot be kept as a reference of its node file: {}", lost.front().node->GetName().ToStringView(), lost.front().reason));
        }
        InsertAt(EnsureList(node, kChildrenElementName), kNodeElementName, at, written.first_child());
        return {};
    }

    StructureEdit RemoveChild(pugi::xml_node node, StringView name, size_t ordinal) {
        pugi::xml_node list = node.child(kChildrenElementName.data());
        const Found found = FindByAttribute(list, kNodeElementName, kNameAttribute, name, ordinal);
        if (!found.element) {
            return std::unexpected(Format("there is no child '{}' number {}", name, ordinal));
        }
        list.remove_child(found.element);
        DropIfEmpty(node, kChildrenElementName);
        return {};
    }

    size_t PlaceAfterPartner(pugi::xml_node node, const SceneNode& liveNode, const IComponent& live) {
        const auto& components = liveNode.GetComponents();
        const pugi::xml_node list = node.child(kComponentsElementName.data());
        size_t position = 0;
        while (position < components.size() && components[position].Get() != &live) {
            ++position;
        }
        for (size_t before = position; before-- > 0;) {
            const StringView type = TypeNameOf(*components[before]);
            size_t ordinal = 0;
            for (size_t earlier = 0; earlier < before; ++earlier) {
                ordinal += TypeNameOf(*components[earlier]) == type ? 1 : 0;
            }
            if (const Found found = FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, ordinal); found.element) {
                return found.place + 1;
            }
        }
        return 0;
    }

    size_t PlaceAfterPartner(pugi::xml_node node, const SceneNode& liveParent, const SceneNode& live) {
        const auto& children = liveParent.GetChildren();
        const pugi::xml_node list = node.child(kChildrenElementName.data());
        size_t position = 0;
        while (position < children.size() && children[position].Get() != &live) {
            ++position;
        }
        for (size_t before = position; before-- > 0;) {
            if (children[before]->IsGenerated()) {
                continue;
            }
            const StringView name = children[before]->GetName().ToStringView();
            size_t ordinal = 0;
            for (size_t earlier = 0; earlier < before; ++earlier) {
                ordinal += !children[earlier]->IsGenerated() && children[earlier]->GetName().ToStringView() == name ? 1 : 0;
            }
            if (const Found found = FindByAttribute(list, kNodeElementName, kNameAttribute, name, ordinal); found.element) {
                return found.place + 1;
            }
        }
        return 0;
    }

}  // namespace BECore
