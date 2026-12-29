#pragma once

#include <BECore/Edit/ComponentEdit.h>
#include <BECore/Edit/EditJournal.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class InstanceOverride;
    class Scene;
    class UICanvasComponent;
    class UIElement;

    // What the files of this folder share and nothing outside it uses

    /// The saved name of a node and of a canvas element
    inline constexpr StringView kNameField = "name";

    /// Why a change of node files is refused outside the edited state
    inline constexpr const char* kNotWhilePlaying = "the app runs: a node file is changed while the scenes are edited";

    /// The loaded scene whose root node has the runtime id @p root; null when there is none
    [[nodiscard]] Scene* FindLoadedScene(uint64_t root);

    /// The element at @p indices below `elements` of @p canvas; null for the canvas itself and where there is none
    [[nodiscard]] UIElement* FindAuthoredElement(const UICanvasComponent& canvas, const UIElementPath& indices);

    /**
     * @brief The keys of the edit journal that leave it with @p item, applied or reverted: its own, less each that an item of @p list which stays holds too
     * (a component moved is a removal and an addition of one key, the elements of a canvas share one)
     *
     * @param isGone Whether an item of @p list leaves as well; true for @p item itself
     */
    [[nodiscard]] Vector<EditKey> KeysLeavingWith(const InstanceOverride& item, Span<const InstanceOverride> list, FunctionRef<bool(const InstanceOverride&)> isGone);

}  // namespace BECore
