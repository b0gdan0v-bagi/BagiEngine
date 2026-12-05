#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The patch elements of a node reference: changes of single fields and list items inside the element they are given
     *
     * `<patch-set at-path="..">` writes its other attributes and its child elements onto the element at the path
     * (MergeOverrideFields); `<patch-remove at-path="..">` takes that element out and leaves its list; `<patch-add
     * at-path=".." after=".." | before="..">` puts its one child element into the list the last step names, which the
     * selector of that step must match; the list element is made when it is missing. `after` / `before` are selectors as
     * written between brackets; without one the item goes to the end. Paths: NodeOverridePath.h.
     *
     * A patch that is not well formed is an error of whoever wrote it. A target that is not there is not: the file the
     * patch was made against may have changed, so the patch is skipped with a warning.
     *
     * An added item or a written field may hold node references: the patches only place them (see ApplyNodePatches).
     *
     * Everything here works on pugixml elements and needs no engine service.
     */

    /// What the name of a patch element starts with; no field has such a name, since a C++ name holds no `-`
    inline constexpr StringView kPatchElementPrefix = "patch-";
    inline constexpr StringView kPatchSetElementName = "patch-set";
    inline constexpr StringView kPatchAddElementName = "patch-add";
    inline constexpr StringView kPatchRemoveElementName = "patch-remove";

    /// Attribute of a patch element that holds its path
    inline constexpr StringView kPatchPathAttribute = "at-path";

    /// Attributes of `patch-add` that place the new item next to another one of the list
    inline constexpr StringView kPatchAfterAttribute = "after";
    inline constexpr StringView kPatchBeforeAttribute = "before";

    /// True for an element with the prefix of the patch elements, known or not
    bool IsNodePatchElement(pugi::xml_node node);

    /// Sets the attribute @p name of @p node, adding it when the node has none
    void SetXmlAttribute(pugi::xml_node node, const char* name, const char* value);

    /// A field that @p source writes both as an attribute and as a child element; empty when none. @p keyAttribute is no field
    StringView FindFieldInBothSpellings(pugi::xml_node source, StringView keyAttribute);

    /**
     * @brief Writes the fields of @p source over @p target: every attribute but @p keyAttribute and every child element that
     * is no patch element
     *
     * A field is replaced whole in either spelling: the attribute of the target and all its child elements of that name go,
     * and what @p source has takes their place (elements where the first old one stood). No deep merge. An empty element
     * stands for a field back at its default: over one the target spells as an attribute it only takes the attribute away.
     */
    void MergeOverrideFields(pugi::xml_node target, pugi::xml_node source, StringView keyAttribute);

    /// Whether every patch element among the children of @p source is well formed; false with the reason of the first that is not
    bool CheckNodePatches(pugi::xml_node source, String& error);

    /**
     * @brief Applies the patch elements among the children of @p source, in document order, to @p target, where their paths start
     *
     * Never fails: a patch that cannot be applied (CheckNodePatches refuses it, its target or the parent of its new item is
     * not there, its list holds the key already) is skipped, and a `patch-add` whose anchor is missing adds at the end; each
     * is one message appended to @p warnings. A `patch-set` writes no `ref` onto a node, which would make a reference of one
     * that is expanded already; that attribute is ignored with a warning.
     */
    void ApplyNodePatches(pugi::xml_node target, pugi::xml_node source, Vector<String>& warnings);

    /**
     * @brief As above for a @p target that is a `<node>`, and tells of the nodes the patches put into its tree
     *
     * @p placed is called after the patch that put it, before the next one applies, with every `<node>` that came to stand where
     * a node does (in the `<children>` of @p target or of a node below it): the item of a `patch-add` into such a list, the
     * nodes a `patch-set` wrote into one and those of a `<children>` that either put into a node. It may replace the element or take it out.
     *
     * @param skippedWrites When not null, receives again the warning of every `patch-set` and `patch-add` that was skipped: what it writes is nowhere in @p target
     */
    void ApplyNodePatches(pugi::xml_node target, pugi::xml_node source, Vector<String>& warnings, FunctionRef<void(pugi::xml_node)> placed, Vector<String>* skippedWrites = nullptr);

}  // namespace BECore
