#pragma once

#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    class IComponent;
    class SceneNode;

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

    /// Inserts the element of @p live, which the form writes without its defaults, at @p at among the `<component>` elements; refused when one of its class is there
    [[nodiscard]] StructureEdit InsertComponent(pugi::xml_node node, const IComponent& live, size_t at);

    /// Removes the `<component>` of the class @p type; refused when there is none
    [[nodiscard]] StructureEdit RemoveComponent(pugi::xml_node node, StringView type);

    /// Replaces the `<component>` of the class of @p live by its element, in the same place; refused when there is none
    [[nodiscard]] StructureEdit ReplaceComponent(pugi::xml_node node, const IComponent& live);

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
     * that has one (by class, the n-th of a class with the n-th of the file), else 0
     *
     * Asked when the write is made, so that an item written before it counts. @p live is a component of @p liveNode.
     */
    [[nodiscard]] size_t PlaceAfterPartner(pugi::xml_node node, const SceneNode& liveNode, const IComponent& live);

    /// The same for a child @p live of @p liveParent among the `<children>` of @p node (by name, the n-th of a name with the n-th of the file); a generated child is no partner
    [[nodiscard]] size_t PlaceAfterPartner(pugi::xml_node node, const SceneNode& liveParent, const SceneNode& live);

}  // namespace BECore
