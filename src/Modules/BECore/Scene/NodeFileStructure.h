#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    class IComponent;
    class SceneNode;
    class UIComponent;
    class UIElement;

    /// What a change of the form of a node file works with (NodeFileDocument::ChangeForm)
    struct NodeFormEdit {
        pugi::xml_node node;  ///< the inline `<node>` element of the form to change; it is no `<node ref>`
        NodeFileLoaderRef loader;
        NodeFileChain chain;
    };

    /// An edit of the shape of a node of a node file: what refused it, as a sentence
    using StructureEdit = std::expected<void, String>;

    // The splices into the normal form of a node of a node file that make its shape: its components and its children. Pure pugixml and reflection: they
    // know no document and no scene. A node element is as a save writes it (`<components>`, then `<children>`, each only when it has an entry), so a list
    // that loses its last entry goes and one that gets its first is made in its place. A place `at` is the number of entries of that list that stand
    // before the new one; past the end it is the end.

    /// Inserts the element of @p live, which the form writes without its defaults, at @p at among the `<component>` elements; refused when one of its class
    /// is there and the class does not allow several (IComponent::AllowsSeveral())
    [[nodiscard]] StructureEdit InsertComponent(pugi::xml_node node, const IComponent& live, size_t at);

    /// Removes the @p ordinal-th (from 0) `<component>` of the class @p type; refused when there are not that many
    [[nodiscard]] StructureEdit RemoveComponent(pugi::xml_node node, StringView type, size_t ordinal);

    /// Replaces the @p ordinal-th (from 0) `<component>` of the class of @p live by its element, in the same place; refused when there are not that many
    [[nodiscard]] StructureEdit ReplaceComponent(pugi::xml_node node, const IComponent& live, size_t ordinal);

    /**
     * @brief Inserts @p live at @p at among the `<node>` elements of `<children>`, as a file keeps a node below another: an instance of a node file stays
     * a `<node ref>` with its overrides (AppendChildNodeElement)
     *
     * Refused when the written text cannot keep the link of an instance at or below it: the data would stay, the link not.
     */
    [[nodiscard]] StructureEdit InsertChild(pugi::xml_node node, const SceneNode& live, size_t at, NodeFileLoaderRef loader, NodeFileChain chain);

    /// Removes the @p ordinal-th (from 0) child of the name @p name; refused when there are not that many
    [[nodiscard]] StructureEdit RemoveChild(pugi::xml_node node, StringView name, size_t ordinal);

    /**
     * @brief The place, in `<components>` of @p node as it stands now, right behind the element that pairs the nearest earlier component of @p liveNode
     * that has one (by class, the n-th of a class with the n-th of the file; of a class that either holds several of, by identity too), else 0
     *
     * Asked when the write is made, so that an item written before it counts. @p live is a component of @p liveNode.
     */
    [[nodiscard]] size_t PlaceAfterPartner(pugi::xml_node node, const SceneNode& liveNode, const IComponent& live);

    /// The same for a child @p live of @p liveParent among the `<children>` of @p node (by name, the n-th of a name with the n-th of the file); a generated child is no partner
    [[nodiscard]] size_t PlaceAfterPartner(pugi::xml_node node, const SceneNode& liveParent, const SceneNode& live);

    /// The `<component>` of the class @p type of @p node, the @p ordinal-th (from 0) of that class; null when there is none
    [[nodiscard]] pugi::xml_node FindComponentElement(pugi::xml_node node, StringView type, size_t ordinal);

    /// The ordinal FindComponentElement() takes for the @p nth (from 0) `<component>` of the class @p type that holds @p identity in kSeveralIdentityAttribute;
    /// none when there are not that many
    [[nodiscard]] Optional<size_t> FindIdentityOrdinal(pugi::xml_node node, StringView type, StringView identity, size_t nth);

    /// How many of those `<component>`s stand among the first @p place of all of them: the number among its namesakes of one that InsertComponent() puts at that place
    [[nodiscard]] size_t CountIdentityAhead(pugi::xml_node node, StringView type, StringView identity, size_t place);

    // The same for the lists of a canvas, on the `<component type="UICanvasComponent">` element @p canvas. The elements of the file are found by their names
    // down from `<elements>` (the first of a name at each step), not by the places of the live list, which may differ. @p ownerNames names the element
    // that holds the one meant, none: the canvas itself. What is written is what the canvas writes for an element of its list.

    /// The `<element>` that @p names leads to, with the first of a name taken at each step; null when there is none
    [[nodiscard]] pugi::xml_node FindCanvasElement(pugi::xml_node canvas, Span<const PoolString> names);

    /// Inserts the element @p live at @p at among the elements of the owner @p ownerNames names
    [[nodiscard]] StructureEdit InsertElement(pugi::xml_node canvas, Span<const PoolString> ownerNames, const IntrusivePtr<UIElement>& live, size_t at);

    /// Removes the element that @p names leads to, with its subtree; refused when there is none
    [[nodiscard]] StructureEdit RemoveElement(pugi::xml_node canvas, Span<const PoolString> names);

    /// Appends @p live to the components of the element that @p names leads to; refused when it holds one of its class (a UI component is one of each)
    [[nodiscard]] StructureEdit InsertPart(pugi::xml_node canvas, Span<const PoolString> names, const IntrusivePtr<UIComponent>& live);

    /// Removes the component of the class @p type of the element that @p names leads to; refused when there is none
    [[nodiscard]] StructureEdit RemovePart(pugi::xml_node canvas, Span<const PoolString> names, StringView type);

    /// The place of @p live, an element of @p liveSiblings, among the elements of the owner @p ownerNames names: behind the partner (by name, the n-th of a name with the n-th of the file) of the
    /// nearest earlier one that has one, else 0
    [[nodiscard]] size_t PlaceAfterPartner(pugi::xml_node canvas, Span<const PoolString> ownerNames, const Vector<IntrusivePtr<UIElement>>& liveSiblings, const UIElement& live);

}  // namespace BECore
