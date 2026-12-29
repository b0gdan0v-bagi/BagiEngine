#pragma once

#include <BECore/Reflection/ReaderLimits.h>
#include <cstddef>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The first element, in document order, that stands deeper than @p maxDepth, or an empty node
     *
     * Elements are counted from @p root: an element is depth 1 itself, of a document its document element is. The walk is
     * iterative, so any depth a text can have is safe to ask about.
     */
    [[nodiscard]] pugi::xml_node FindTooDeepElement(pugi::xml_node root, size_t maxDepth = ReaderLimits::kMaxXmlNesting);

    /**
     * @brief Takes out of @p root every element that stands deeper than @p maxDepth, counted as FindTooDeepElement() counts
     *
     * @return An element that stays and lost one below it, the first such; empty when nothing went
     */
    pugi::xml_node RemoveTooDeepElements(pugi::xml_node root, size_t maxDepth = ReaderLimits::kMaxXmlNesting);

    /**
     * @brief Takes @p node, which has a parent, and everything below it out of its document
     *
     * For a subtree that may be deep: pugixml destroys what it removes recursively, so remove_child() of such a node
     * overflows the stack.
     */
    void RemoveSubtree(pugi::xml_node node);

}  // namespace BECore
