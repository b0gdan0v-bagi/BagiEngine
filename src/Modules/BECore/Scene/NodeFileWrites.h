#pragma once

#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IComponent;
    class SceneNode;

    /**
     * @brief Turns the difference of two components or nodes into the leaf writes a `NodeFileDocument` takes
     *
     * The document has leaf writes only, so a difference that is none (an element inserted into or removed from a list, an `Optional` engaged or emptied,
     * a list or a pointer replaced whole) is refused with the path, and then nothing is written.
     */
    namespace NodeFileWrites {

        /// The leaf writes that turn @p reference into @p edited, `enabled` included, or the text of the refusal; no write for two equal components. Runs a diff: call it when a draw said something
        /// changed. @p onlyFields are serialized field names (`enabled` too): only those are compared and written, and what differs elsewhere is no refusal; empty means every field
        [[nodiscard]] std::expected<Vector<ContentWrite>, String> CollectWrites(const IComponent& reference, const IComponent& edited, Span<const StringView> onlyFields = {});

        /// The same for two reflected objects of one type that are no component, such as a UI element or a UI component of one: @p prefix is the property path of the object below
        /// the component the writes are for (`elements[0].children[1]`), put before each path; empty for the component itself. A refusal names the type of the object
        [[nodiscard]] std::expected<Vector<ContentWrite>, String> CollectObjectWrites(const TypedRef& reference, const TypedRef& edited, StringView prefix, Span<const StringView> onlyFields = {});

        /// The writes of the node's own fields (`layer`)
        [[nodiscard]] Vector<ContentWrite> CollectNodeWrites(const SceneNode& reference, const SceneNode& edited);

    }  // namespace NodeFileWrites

}  // namespace BECore
