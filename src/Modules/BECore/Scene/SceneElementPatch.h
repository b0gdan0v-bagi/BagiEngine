#pragma once

#include <BECore/Utils/FunctionRef.h>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief Appends to @p out the `<node>` that @p fileNode, a `<node>` element of a scene file, loads as, in the normal form a save writes
     *
     * Asked for the elements of `<nodes>` and of every `<children>` that the patch has to look into; a `<node ref>` among them is a reference.
     *
     * @return false when the element loads as nothing
     */
    using NodeNormalFormRef = FunctionRef<bool(pugi::xml_node fileNode, pugi::xml_node out)>;

    /**
     * @brief Edits @p target, the `<scene>` element of a file, so that it loads as the scene of @p current, keeping the rest of it as written
     *
     * The **normal form** of a scene is what a save writes for it from nothing: the fields that differ from the defaults, in reflection order. Two normal
     * forms are compared, that of what the file loads as and that of the current scene, and only what differs between them is touched: the attributes,
     * their order and spelling, the explicit defaults and the comments of the rest stay.
     *
     * - **Scene:** the attributes and the child elements but `<nodes>` are patched by XmlFieldDiff::PatchChangedFields.
     * - **Pairing:** the nodes of one list are paired with those of the file: first those of equal normal form, then those of the same `ref`, `type` and `name`
     *   in order, then the rest in order when `ref`, `type` and, for an inline node, the types of the components agree. An inline node never pairs with a
     *   reference. The list takes the current order: a paired element is moved, an unpaired current node is inserted as its normal form, an unpaired element
     *   of the file (one that loads as nothing among them) is removed. The comments directly above a node element go where it goes and are removed with it.
     *   An element that loads as nothing and is to stay is not in @p target during the patch (SceneUnloadedReferences.h).
     * - **Inline node:** its own fields are patched; its components are paired by type (several of one by identity) and patched the same way, in the current order (the comments
     *   directly above one go with it, also when it is removed); a component of the file that does not load stays; `<children>` is a node list. A list element that loses its last child is
     *   removed, a new `<components>` stands before `<children>`.
     * - **Reference:** the attributes of `kNodeOverrideAttributes` and the overrides are patched. The override of a type is edited where it is, never written twice; one that is left
     *   with its `type` alone goes, and so does an emptied `<components>`. An override that equals the node file and did not change stays.
     * - **Several of a type** (scripts, told apart by kSeveralIdentityAttribute): in an inline node each keeps its element by it. A reference says a
     *   change by a `<component>` override while one is held and by patches that name it while several are; the spelling of the file stays for a
     *   change that stays the same, and gives way to the other one for a change the forms spell so.
     * - **Patch elements** (Overrides/NodeOverridePatch.h), of a `<component>` and of the reference, are told apart by their name and path. One that
     *   is the same in both normal forms is not touched, nor is one of the file that neither has (a stale one). The others are edited where they
     *   stand (a `patch-set` field by field; the item of a `patch-add` field by field too, one that is a node of the tree as the node of a list, a
     *   reference as a reference; an item of another class or node file takes the place of the old one), added at the end, or removed with the
     *   comments directly above; a `patch-set` left with nothing to set goes. A `patch-add` moves only where the order the current form applies in
     *   needs it, and a `patch-remove` stands before the `patch-add` of its path.
     * - **What the file spells another way** is replaced by the patches of the current form: in a `<component>`, everything of a field that
     *   changes and is both patched and written whole (by the file or a normal form); in a `<component>` all patches into a field, and on a
     *   reference all patches under one first step (`children[Name]`), when the file holds no patch for one that changed.
     *
     * Pure pugixml, but that the component factory says which types allow several: no scene, no file. The result is not checked here: the caller that must
     * not lose data compares its normal form with @p current.
     *
     * @param target The `<scene>` element of the file
     * @param current The normal form of the current scene
     * @param base The normal form of what @p target loads as; its `<nodes>` is not read, @p normalFormOf gives the nodes one by one
     * @param normalFormOf The normal form of a node element of @p target
     */
    void PatchSceneElement(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf);

    /**
     * @brief Edits @p target, a `<node>` element of a file, so that it loads as @p current, to any depth
     *
     * Two variants, by what @p target loads as (its normal form from @p normalFormOf):
     * - **As @p base** (a save): the patch of PatchSceneElement for a node, which removes, moves and inserts what the shapes differ in, comments directly
     *   above an element going with it. A node of the file that loads as nothing stays here, unlike a scene's.
     * - **Otherwise** (another writer changed the file since @p base was read): the three-way patch. What another writer changed in @p target stays
     *   unless @p current changes the same field, and no node or component of @p target is removed or moved. The children and components of @p current
     *   are paired with those of @p base and through them with those of @p target, equal normal forms first. **Where the pairs of a group** (namesakes,
     *   components of one type, nodes of one shape) **cannot be told apart, nobody's data is written over by a guess at the place:** the element of
     *   the file stays and the changed node or component of @p current is added at the end. So a removal or a move is not moved over, and after an add,
     *   a removal or a move among siblings an edit of one of them may stand beside the old one. Only a group that reads as edited in place (as many
     *   unpaired on both sides, at the same places in the group, and none of them put on another shape (class, node file, component types) while
     *   the shape it has is free in the group) is paired by place, also when in truth one was replaced by another there, which the texts cannot
     *   say. A component or child node of @p current that @p target lacks is added at the end. It does not lack one when an element of it that
     *   stands for nothing in @p base has the same normal form (both writers added it), which answers for one addition; a component of a type
     *   a node holds once goes into the element of that type, field by field. Children match as in PatchSceneElement, but a node written under
     *   another `ref` or `type` than it had in @p base is told by its `name`. A component of a type that @p base and @p target hold once each
     *   is matched with that of @p target by the type alone.
     *
     * Fields, references and their overrides are patched as PatchSceneElement patches them; a child that @p current writes as a node of another class or
     * node file than @p base takes the place of the element it pairs with.
     *
     * @param target The `<node>` element of the file
     * @param normalFormOf The normal form of a node element of @p target
     */
    void PatchNodeElement(pugi::xml_node target, pugi::xml_node current, pugi::xml_node base, NodeNormalFormRef normalFormOf);

}  // namespace BECore
