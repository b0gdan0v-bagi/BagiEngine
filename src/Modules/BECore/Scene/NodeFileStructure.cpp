#include "NodeFileStructure.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>

namespace BECore {

    namespace {

        constexpr StringView kNameAttribute = "name";
        constexpr StringView kElementsList = "elements";
        constexpr StringView kVariantsList = "variants";
        constexpr StringView kElementName = "element";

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

        /// The `<element>` that @p names leads to from `<elements>` of @p canvas, the first of its name at each step
        pugi::xml_node ElementByNames(pugi::xml_node canvas, Span<const PoolString> names) {
            pugi::xml_node element;
            pugi::xml_node list = canvas.child(kElementsList.data());
            for (const PoolString name : names) {
                element = FindByAttribute(list, kElementName, kNameAttribute, name.ToStringView(), 0).element;
                if (!element) {
                    return {};
                }
                list = element.child(kChildrenElementName.data());
            }
            return element;
        }

        /// The `<component type="UICanvasComponent">` that a canvas holding @p element writes: the form of the element in a file is the canvas's own, never
        /// made here (the serializer of a list is picked by the traits that the compiling file sees)
        pugi::xml_document WrittenByCanvas(const IntrusivePtr<UIElement>& element) {
            const IntrusivePtr<UICanvasComponent> canvas = New<UICanvasComponent>();
            canvas->_elements.push_back(element);
            pugi::xml_document written;
            AppendComponentElement(written, *canvas, NodeWriteOptions{.skipDefaults = true});
            return written;
        }

        /// The list the owner @p ownerNames names holds its elements in: `<elements>` of @p canvas or `<children>` of an element; null when there is no owner
        pugi::xml_node ElementListOf(pugi::xml_node canvas, Span<const PoolString> ownerNames, bool make) {
            if (ownerNames.empty()) {
                const pugi::xml_node list = canvas.child(kElementsList.data());
                if (list || !make) {
                    return list;
                }
                // Where a save of the canvas writes them
                const pugi::xml_node variants = canvas.child(kVariantsList.data());
                return variants ? canvas.insert_child_before(kElementsList.data(), variants) : canvas.append_child(kElementsList.data());
            }
            pugi::xml_node owner = ElementByNames(canvas, ownerNames);
            if (!owner) {
                return {};
            }
            const pugi::xml_node list = owner.child(kChildrenElementName.data());
            if (list || !make) {
                return list;
            }
            // A save writes the children of an element ahead of its components, the other way round than of a node
            const pugi::xml_node components = owner.child(kComponentsElementName.data());
            return components ? owner.insert_child_before(kChildrenElementName.data(), components) : owner.append_child(kChildrenElementName.data());
        }

        String PathText(Span<const PoolString> names) {
            String path;
            for (const PoolString name : names) {
                path += path.empty() ? "" : "/";
                path.append(name.ToStringView().data(), name.ToStringView().size());
            }
            return path;
        }

    }  // namespace

    StructureEdit InsertComponent(pugi::xml_node node, const IComponent& live, size_t at) {
        const StringView type = TypeNameOf(live);
        if (!live.AllowsSeveral() && FindComponentElement(node, type, 0)) {
            return std::unexpected(Format("a component of the class '{}' is there", type));
        }
        const pugi::xml_document written = ElementOf(live);
        InsertAt(EnsureList(node, kComponentsElementName), kComponentElementName, at, written.first_child());
        return {};
    }

    StructureEdit RemoveComponent(pugi::xml_node node, StringView type, size_t ordinal) {
        pugi::xml_node list = node.child(kComponentsElementName.data());
        const Found found = FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, ordinal);
        if (!found.element) {
            return std::unexpected(Format("there is no component of the class '{}'", type));
        }
        list.remove_child(found.element);
        DropIfEmpty(node, kComponentsElementName);
        return {};
    }

    StructureEdit ReplaceComponent(pugi::xml_node node, const IComponent& live, size_t ordinal) {
        const StringView type = TypeNameOf(live);
        pugi::xml_node list = node.child(kComponentsElementName.data());
        const Found found = FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, ordinal);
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
            const IComponent& partner = *components[before];
            const StringView type = TypeNameOf(partner);
            const auto isOfType = [type](const IntrusivePtr<IComponent>& other) { return TypeNameOf(*other) == type; };
            size_t ordinal = static_cast<size_t>(eastl::count_if(components.begin(), components.begin() + static_cast<ptrdiff_t>(before), isOfType));
            // The n-th of an identity: InstanceOverrides may pair another twin of it, which here only moves the place of the insert among them
            if (partner.AllowsSeveral() && (eastl::count_if(components.begin(), components.end(), isOfType) > 1 || FindComponentElement(node, type, 1))) {
                const PoolString identity = SeveralIdentityOf(partner);
                const size_t nth = static_cast<size_t>(eastl::count_if(components.begin(), components.begin() + static_cast<ptrdiff_t>(before),
                                                                       [&](const IntrusivePtr<IComponent>& other) { return isOfType(other) && SeveralIdentityOf(*other) == identity; }));
                const Optional<size_t> held = FindIdentityOrdinal(node, type, identity.ToStringView(), nth);
                if (!held) {
                    continue;
                }
                ordinal = *held;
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

    pugi::xml_node FindComponentElement(pugi::xml_node node, StringView type, size_t ordinal) {
        return FindByAttribute(node.child(kComponentsElementName.data()), kComponentElementName, kComponentTypeAttribute, type, ordinal).element;
    }

    Optional<size_t> FindIdentityOrdinal(pugi::xml_node node, StringView type, StringView identity, size_t nth) {
        for (size_t ordinal = 0;; ++ordinal) {
            const pugi::xml_node component = FindComponentElement(node, type, ordinal);
            if (!component) {
                return {};
            }
            if (StringView(component.attribute(kSeveralIdentityAttribute.data()).value()) == identity && nth-- == 0) {
                return ordinal;
            }
        }
    }

    size_t CountIdentityAhead(pugi::xml_node node, StringView type, StringView identity, size_t place) {
        size_t count = 0;
        pugi::xml_node component = node.child(kComponentsElementName.data()).child(kComponentElementName.data());
        for (; component && place > 0; component = component.next_sibling(kComponentElementName.data()), --place) {
            if (StringView(component.attribute(kComponentTypeAttribute.data()).value()) == type && StringView(component.attribute(kSeveralIdentityAttribute.data()).value()) == identity) {
                ++count;
            }
        }
        return count;
    }

    pugi::xml_node FindCanvasElement(pugi::xml_node canvas, Span<const PoolString> names) {
        return ElementByNames(canvas, names);
    }

    StructureEdit InsertElement(pugi::xml_node canvas, Span<const PoolString> ownerNames, const IntrusivePtr<UIElement>& live, size_t at) {
        const pugi::xml_node list = ElementListOf(canvas, ownerNames, true);
        if (!list) {
            return std::unexpected(Format("there is no element '{}' in the canvas", PathText(ownerNames)));
        }
        const pugi::xml_document written = WrittenByCanvas(live);
        InsertAt(list, kElementName, at, written.first_child().child(kElementsList.data()).first_child());
        return {};
    }

    StructureEdit RemoveElement(pugi::xml_node canvas, Span<const PoolString> names) {
        const pugi::xml_node element = ElementByNames(canvas, names);
        if (!element) {
            return std::unexpected(Format("there is no element '{}' in the canvas", PathText(names)));
        }
        pugi::xml_node list = element.parent();
        list.remove_child(element);
        DropIfEmpty(list.parent(), list.name());
        return {};
    }

    StructureEdit InsertPart(pugi::xml_node canvas, Span<const PoolString> names, const IntrusivePtr<UIComponent>& live) {
        pugi::xml_node element = ElementByNames(canvas, names);
        if (!element) {
            return std::unexpected(Format("there is no element '{}' in the canvas", PathText(names)));
        }
        const StringView type = live->GetTypeMeta().typeName;
        pugi::xml_node list = element.child(kComponentsElementName.data());
        if (FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, 0).element) {
            return std::unexpected(Format("the element '{}' holds a component of the class '{}' already", PathText(names), type));
        }
        if (!list) {
            list = element.append_child(kComponentsElementName.data());
        }
        const IntrusivePtr<UIElement> holder = New<UIElement>();
        holder->components.push_back(live);
        const pugi::xml_document written = WrittenByCanvas(holder);
        list.append_copy(written.first_child().child(kElementsList.data()).first_child().child(kComponentsElementName.data()).first_child());
        return {};
    }

    StructureEdit RemovePart(pugi::xml_node canvas, Span<const PoolString> names, StringView type) {
        const pugi::xml_node element = ElementByNames(canvas, names);
        if (!element) {
            return std::unexpected(Format("there is no element '{}' in the canvas", PathText(names)));
        }
        pugi::xml_node list = element.child(kComponentsElementName.data());
        const Found found = FindByAttribute(list, kComponentElementName, kComponentTypeAttribute, type, 0);
        if (!found.element) {
            return std::unexpected(Format("the element '{}' holds no component of the class '{}'", PathText(names), type));
        }
        list.remove_child(found.element);
        DropIfEmpty(element, kComponentsElementName);
        return {};
    }

    size_t PlaceAfterPartner(pugi::xml_node canvas, Span<const PoolString> ownerNames, const Vector<IntrusivePtr<UIElement>>& liveSiblings, const UIElement& live) {
        const pugi::xml_node list = ElementListOf(canvas, ownerNames, false);
        size_t position = 0;
        while (position < liveSiblings.size() && liveSiblings[position].Get() != &live) {
            ++position;
        }
        for (size_t before = position; before-- > 0;) {
            const StringView name = liveSiblings[before]->name.ToStringView();
            size_t ordinal = 0;
            for (size_t earlier = 0; earlier < before; ++earlier) {
                ordinal += liveSiblings[earlier]->name.ToStringView() == name ? 1 : 0;
            }
            if (const Found found = FindByAttribute(list, kElementName, kNameAttribute, name, ordinal); found.element) {
                return found.place + 1;
            }
        }
        return 0;
    }

}  // namespace BECore
