#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Utils/MoveOnlyFunction.h>

namespace BECore {

    class ComponentBaseline;
    struct ComponentTouches;
    class FieldTooltips;

    /**
     * @brief Inspector function type: renders ImGui widgets for a component
     *
     * Called with the raw IComponent pointer; returns true if any field changed.
     */
    using InspectorFunc = MoveOnlyFunction<bool(IComponent*)>;

    /**
     * @brief Register a custom inspector for a component type (by type hash)
     *
     * Overrides the default reflection-based fallback for the given type.
     */
    void RegisterComponentInspector(uint64_t typeHash, InspectorFunc func);

    /**
     * @brief Register a typed custom inspector for component type T
     *
     * Wraps the type-safe callback and registers it under T::GetStaticTypeMeta().typeHash. The wrapper holds a function that is
     * bigger than the default buffer, so it takes one allocation, once per registration at start-up.
     */
    template <typename T>
    void RegisterComponentInspector(MoveOnlyFunction<bool(T&)> func) {
        RegisterComponentInspector(T::GetStaticTypeMeta().typeHash, [f = std::move(func)](IComponent* comp) -> bool { return f(static_cast<T&>(*comp)); });
    }

    /**
     * @brief Render ImGui controls for editing a component's fields
     *
     * Dispatch order:
     *   1. Custom inspector registered via RegisterComponentInspector(), if any
     *   2. The numbers of InspectorNumbersOf() (a rect, a planar transform), drawn as the generic inspector draws the fields they stand for and written
     *      through the component's setters. A transform drawn field by field stays so until no item is held
     *   3. Generic ImGuiPropertyVisitor via component->AcceptPropertyVisitor()
     *
     * Changes are applied directly to the component (live editing).
     *
     * With @p touches the fields a client of the control API changed are marked, and an edit removes the mark: the generic inspector marks each field where
     * it stands, a custom one gets a line per mark at its top and an edit of anything removes them all. With no mark and no flash nothing differs.
     *
     * With @p baseline (the defaults of a ComponentDefaults, or the node file of an instance) the fields that differ from it are marked and have a reset
     * arrow (DrawDefaultMark): the generic inspector beside each field, a custom one in a line per field at its top. A click asks the baseline for the
     * reset once the inspector has run and removes the field's touch mark; the answer is true then. A field that does not differ draws nothing more.
     *
     * With @p tooltips a top-level field of the generic inspector shows its help tooltip in place of the attribute's one, and a custom inspector gets the same
     * tooltips through ShowFieldHelp.
     *
     * @param component The component to inspect and edit (must not be null)
     * @param touches What TouchHighlights knows of this component; null draws it unmarked
     * @param baseline What the component is compared with and reset by; null marks no difference
     * @param tooltips The help of the fields; null draws no more than the attributes say
     * @return True if any field was changed
     */
    bool RenderComponentInspector(IComponent* component, const ComponentTouches* touches = nullptr, ComponentBaseline* baseline = nullptr, FieldTooltips* tooltips = nullptr);

    /**
     * @brief For a custom inspector: shows the help of the field of this serialized name while the item drawn last is hovered
     *
     * The field is one of the component RenderComponentInspector is drawing. Does nothing outside that call and when it got no tooltips.
     */
    void ShowFieldHelp(StringView field);

}  // namespace BECore
