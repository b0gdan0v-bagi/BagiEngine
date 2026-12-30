#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IComponent;

    /// The elements a put takes from one list of the element tree of a canvas, and those it makes in their place
    struct ElementListPut {
        String path;                        ///< the property path of the list below the component
        SmallVector<size_t, 4> removed;     ///< places in the list, the last one first
        size_t at = 0;                      ///< the place of the first new element once the others are out
        SmallVector<JsonView, 4> inserted;  ///< the entries of the new elements in their order, borrowed from the snapshot
    };

    /// What a put writes into one component that is in the scene
    struct ComponentPut {
        IComponent* component = nullptr;
        /// The side to write is `after`; the elements of a canvas are named as they are before the put
        ComponentEdit edit;
        /// Of a canvas, to apply after the edit. No list lies below another, so none moves what another one's path names
        Vector<ElementListPut> lists;
        /// The given entry as a load made it: what a field of the edit holds afterwards. A put that moves nodes initializes it, to check the references
        IntrusivePtr<IComponent> wanted;
    };

    /**
     * @brief Finds what the snapshot entry @p given changes of @p component, whose own entry is @p live, and appends it to @p puts; changes nothing
     *
     * Each entry is loaded into a new component of the class, the live one into the baseline: what the two save differently is what the client
     * changed, so a value the live component holds and a reader refuses stays unless the client wrote another one.
     *
     * @param path Names the entry in the snapshot, for the messages
     * @param names How the loads treat a PoolString the pool does not hold; under SkipUnknown the result only tells whether the put is refused
     */
    [[nodiscard]] std::expected<void, ControlError> PlanComponentPut(IComponent& component, JsonView live, JsonView given, StringView path, PoolNameMode names, Vector<ComponentPut>& puts);

}  // namespace BECore
