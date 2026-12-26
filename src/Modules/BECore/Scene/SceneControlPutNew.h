#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    // What a put makes anew from its entry. Nothing of it was loaded before, so every finding of the reader refuses it, every value that differs from a
    // new object of the class is a write under the rules of `scene_set`, and the whole of it has to come back from the XML the edit history keeps.

    /**
     * @brief The refusal of what a load of the element entries @p entries of a canvas would drop or make up without a word, at any depth:
     * `component_exists` for a second UI component of one class on an element, `bad_snapshot` for an entry that is no object, that is disabled and for
     * a UI component with no `type`
     */
    [[nodiscard]] std::expected<void, ControlError> CheckElementEntries(JsonView entries, StringView path);

    /// CheckElementEntries() of one entry that stands in no list: an element, or with @p isPart a UI component of one
    [[nodiscard]] std::expected<void, ControlError> CheckSingleElementEntry(JsonView entry, bool isPart, StringView path);

    /**
     * @brief The refusal of the entry @p entry of an element that a canvas that is in the scene is to get (a UI component of one with @p isPart), under
     * the rules of LoadNewComponent()
     *
     * CheckElementEntries() has passed the list it stands in, or CheckSingleElementEntry() the entry.
     */
    [[nodiscard]] std::expected<void, ControlError> CheckNewElement(JsonView entry, bool isPart, StringView path, PoolNameMode names);

    /**
     * @brief A component of the class @p meta made of the entry @p given, as a load makes one but not initialized; nothing attaches it
     *
     * @param path Names the entry in the snapshot, for the messages
     * @param names How the load treats a PoolString the pool does not hold; under SkipUnknown the result only tells whether the entry is refused
     */
    [[nodiscard]] std::expected<IntrusivePtr<IComponent>, ControlError> LoadNewComponent(const ClassMeta& meta, JsonView given, StringView path, PoolNameMode names);

    /**
     * @brief A node of the class @p meta with the own fields of a subclass as the entry @p given holds them, as LoadNewComponent() makes a component
     *
     * The members every node entry may have (`name`, `layer`, `type`, `sourceRef`, `components`, `children`) are the caller's.
     */
    [[nodiscard]] std::expected<IntrusivePtr<SceneNode>, ControlError> LoadNewNode(const ClassMeta& meta, JsonView given, StringView path, PoolNameMode names);

}  // namespace BECore
