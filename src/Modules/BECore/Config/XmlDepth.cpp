#include "XmlDepth.h"

namespace BECore {

    pugi::xml_node FindTooDeepElement(pugi::xml_node root, size_t maxDepth) {
        pugi::xml_node node = root;
        size_t depth = root.type() == pugi::node_element ? 1 : 0;
        while (node) {
            if (depth > maxDepth && node.type() == pugi::node_element) {
                return node;
            }
            if (const pugi::xml_node child = node.first_child()) {
                node = child;
                ++depth;
                continue;
            }
            while (node != root && !node.next_sibling()) {
                node = node.parent();
                --depth;
            }
            if (node == root) {
                break;
            }
            node = node.next_sibling();
        }
        return {};
    }

    pugi::xml_node RemoveTooDeepElements(pugi::xml_node root, size_t maxDepth) {
        pugi::xml_node first;
        pugi::xml_node node = root;
        size_t depth = root.type() == pugi::node_element ? 1 : 0;
        while (node) {
            if (depth >= maxDepth) {
                for (pugi::xml_node child = node.first_child(); child;) {
                    const pugi::xml_node next = child.next_sibling();
                    if (child.type() == pugi::node_element) {
                        RemoveSubtree(child);
                        first = first ? first : node;
                    }
                    child = next;
                }
            } else if (const pugi::xml_node child = node.first_child()) {
                node = child;
                ++depth;
                continue;
            }
            while (node != root && !node.next_sibling()) {
                node = node.parent();
                --depth;
            }
            if (node == root) {
                break;
            }
            node = node.next_sibling();
        }
        return first;
    }

    void RemoveSubtree(pugi::xml_node node) {
        pugi::xml_node current = node;
        while (current) {
            while (const pugi::xml_node child = current.first_child()) {
                current = child;
            }
            pugi::xml_node parent = current.parent();
            const bool isLast = current == node;
            parent.remove_child(current);
            current = isLast ? pugi::xml_node() : parent;
        }
    }

}  // namespace BECore
