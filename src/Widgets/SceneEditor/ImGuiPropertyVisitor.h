#pragma once

#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/SceneEditor/NumberField.h>

namespace BECore {

    struct ComponentFieldDifference;
    struct ComponentFieldHelp;
    struct ComponentTouches;
    class SceneNode;

    /// What the visitor needs to show a node or component reference as more than its text, and to make one
    struct ReferenceHost {
        const SceneNode& owner;  ///< the node of the component whose fields are visited
        /// The text by which a reference of `owner` names @p target, empty when the pick is refused (SceneEditHistory::MakeReference)
        FunctionRef<Optional<PoolString>(SceneNode& target)> makeText;
    };

    /**
     * @brief IPropertyVisitor implementation that renders ImGui editing widgets
     *
     * Every Visit returns true when the user changed the value; a compound is a tree node. Every widget gets its ImGui id
     * from a counter, so fields of the same name do not clash. A `PoolString` field changes its value only when its text is committed
     * (`InputCommittedText`), or by a pick or a drop; a `String` field at every key.
     *
     * The attributes of `BE_FIELD_ATTRS(...)` arrive through BeginField / EndField (the decisions are in
     * `FieldPresentation`, which needs no ImGui):
     * - `range(min, max)`: a number is a slider; an edit is clamped to the range
     * - `step(s)`: an edit is snapped to multiples of `s` (from `min` with a range); a drag with no range moves by `s` per pixel
     * - `tooltip("...")`: the text shown while the field is hovered, also a disabled one. With a ComponentFieldHelp a top-level field shows the help's
     *   tooltip instead, which holds that text when the help table has none
     * - `readonly`: the field is drawn disabled (`ImGui::BeginDisabled`); a read-only compound can be opened, its children are disabled
     * - `hidden`: the field is not drawn (the dispatch skips it: `ShowsHidden()` is false)
     * - `required`: not used here
     * - `asset(<Kind>)`: the text field takes a content file of that kind dragged onto it (`Widgets/AssetBrowser/AssetDrag.h`) and holds its
     *   virtual path; not while it is disabled. A button before it picks the file from a list (`Widgets/FieldDrawers/AssetPicker.h`); a
     *   `readonly` field has none
     * - `drawer(<name>)`: the field is drawn by the field drawer registered under that name and the value's type
     * Inside a ScopedNamesOnLeft (`Widgets/FieldDrawers/FieldDrawers.h`) a value's name stands in a column on its left, and the value fills the rest of
     * the line; a tree node keeps its name on itself.
     *
     * A drawer (`Widgets/FieldDrawers/FieldDrawers.h`), the field's named one or one of the value's type, draws a value in place of everything here. The
     * visitor does around it what it does around a widget of its own: the id, the field's name for the marks and the help, the disabled scope of
     * `readonly`, the tooltip and the note of an edit.
     * A value is constrained when the user edits it, not when it is shown: a value loaded outside the range stays as it is until touched.
     *
     * A reference (`Reflection/ObjectRef.h`) to an asset is a text field with the picker and the drop target of its kind. One to a node or a component is,
     * with a ReferenceHost, a picker of the nodes, the raw text and a line that says which node it names, or that it names none, with a button that
     * clears it; without a host it is the text alone.
     *
     * With a ComponentTouches, a top-level field that a client of the control API changed is marked once it is drawn: its flash over it and the line
     * "changed: <client>" under it (a change inside a compound or a list marks the top-level field). An edit of the field removes the mark.
     *
     * A top-level field named by one of the differences from a baseline gets DrawDefaultMark beside it once it is drawn; a click of its arrow changes
     * nothing during the walk and is answered by `ResetRequest()`. A field that draws nothing has no mark.
     *
     * Containers (the hooks of `IPropertyVisitor`; the dispatch applies what they ask, after the list, never here):
     * - a sequence or a map is a tree node `name (size)`, an `x` button after each element and a `+` after the last; a
     *   button the `ListInfo` does not allow is drawn disabled. A map with text keys has a key field before its `+`, which
     *   is disabled while the field is empty; an integer key needs no field (the dispatch takes the first unused one)
     * - an `Optional` has a checkbox in front of its value (its name alone while it holds none)
     * - a `Variant` has a combo of its alternatives by index, then the active one under `value`
     * - a `Value<T>` field says what it is in a dim line (`Slot: caster.attack`); when `ValueContextRegistry` has the provider `inspector`
     *   it also has a node `Explain` with the value now and the trace of how it came to be. The explanation is made only while that node is open
     * The elements are visited inside the container field's `BeginField`, so `range` and `step` reach its numeric elements
     * through `CurrentField`, and `readonly` disables the elements, the buttons, the checkbox and the combo (the node can
     * still be opened).
     */
    class ImGuiPropertyVisitor : public IPropertyVisitor {
    public:
        ImGuiPropertyVisitor() = default;
        /// Marks the fields of the component @p touches names (null: none) and the fields @p differences names, gives the top-level fields the
        /// tooltips of @p help (null: their attribute's) and the node references what @p references holds (null: their text); all must outlive the visit
        explicit ImGuiPropertyVisitor(const ComponentTouches* touches, Span<const ComponentFieldDifference> differences = {}, const ComponentFieldHelp* help = nullptr,
                                      const ReferenceHost* references = nullptr)
            : _touches(touches), _help(help), _references(references), _differences(differences) {}
        ~ImGuiPropertyVisitor() override = default;

        /// The serialized name of the field whose reset arrow was clicked in this walk, in static storage; empty when none was
        [[nodiscard]] StringView ResetRequest() const {
            return _resetRequest;
        }

        /// Right after BeginField of a top-level field: its serialized name, in static storage, for widgets labelled otherwise (several numbers of one field)
        void NameField(StringView field) {
            _fieldName = field;
        }

        bool Visit(StringView name, bool& value) override;
        bool Visit(StringView name, int8_t& value) override;
        bool Visit(StringView name, uint8_t& value) override;
        bool Visit(StringView name, int16_t& value) override;
        bool Visit(StringView name, uint16_t& value) override;
        bool Visit(StringView name, int32_t& value) override;
        bool Visit(StringView name, uint32_t& value) override;
        bool Visit(StringView name, int64_t& value) override;
        bool Visit(StringView name, uint64_t& value) override;
        bool Visit(StringView name, float& value) override;
        bool Visit(StringView name, double& value) override;
        bool Visit(StringView name, PoolString& value) override;
        bool Visit(StringView name, String& value) override;
        bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override;

        bool VisitEnum(StringView name, const StringView* enumNames, size_t enumCount, size_t& selectedIndex) override;
        bool VisitCustom(StringView name, FieldTypeId type, void* value, bool& changed) override;

        bool BeginCompound(StringView name) override;
        void EndCompound() override;

        void BeginField(const FieldAttributes& attributes) override;
        void EndField() override;

        bool BeginList(StringView name, const ListInfo& info) override;
        void EndListElement(size_t index, ListRequest& request) override;
        void EndList(ListRequest& request) override;
        void VisitNewKey(String& key) override;
        bool VisitPresence(StringView name, bool& present) override;
        bool VisitAlternative(StringView name, size_t count, size_t& index) override;
        void VisitValueField(StringView name, const ValueFieldInfo& info) override;

    private:
        /// What an open list allows and what its key field asked, between BeginList and EndList
        struct OpenList {
            bool canAdd = false;
            bool canRemove = false;
            /// VisitNewKey drew the `+` beside the key field, so EndList draws none
            bool addDrawn = false;
            bool addClicked = false;
        };

        /// Lists and compounds nest this deep with no allocation (the visitor is made again every frame)
        static constexpr size_t kInlineListDepth = 8;

        /// The attributes of the field being visited: those of the innermost open BeginField, `FieldAttributes{}` outside one
        const FieldAttributes& CurrentField() const;

        /// The id of the next widget, one of the field or element @p name; a top-level field takes its name from the first of these
        int NextId(StringView name);
        /// With names on the left: the name of the value drawn next, in its column, unless the field's presence check box stands after it already.
        /// @p tooltip is that of BeginNamedValue
        void NameValue(StringView name, const char* tooltip);
        /// What the `x` of a list element takes right of its value
        [[nodiscard]] float TrailingRoom() const;
        /// @p changed, remembered for the field that is open
        bool Edited(bool changed);
        /// The help's tooltip of the open top-level field; null with no help, inside a nested field and before a widget named the field
        [[nodiscard]] const char* HelpText() const;
        /// The tooltip of the open field: the help's, else its attribute's; null: none
        [[nodiscard]] const char* TooltipText(const FieldAttributes& attributes) const;
        /// The tooltip of the open field for the last item
        void FieldTooltip(const FieldAttributes& attributes) const;
        /// VisitCustom for a value the dispatch does not offer by type (a number, a bool, a string): only a field that names a drawer asks for one
        template <typename T>
        bool VisitNamed(StringView name, T& value, bool& changed) {
            return !CurrentField().drawer.empty() && VisitCustom(name, FieldTypeId::Of<T>(), &value, changed);
        }
        /// A reflected number: a slider with a `range`, a drag otherwise (`DrawNumber`)
        template <typename T>
        bool VisitNumber(StringView name, T& value, int dataType);
        /// A `PoolString` as a text field, with the picker and the drop target of `attributes.asset`
        bool EditText(StringView name, PoolString& value, const FieldAttributes& attributes);
        /// A reference to a node or a component, with a ReferenceHost
        bool EditNodeReference(StringView name, const ReferenceInfo& info, PoolString& text);
        /// The mark and the flash of the top-level field that was just drawn
        void ShowTouch() const;
        /// The default mark of the top-level field that was just drawn, when it differs
        void ShowDifference(float bottom);

        int _idCounter = 0;
        const ComponentTouches* _touches = nullptr;
        const ComponentFieldHelp* _help = nullptr;
        const ReferenceHost* _references = nullptr;
        Span<const ComponentFieldDifference> _differences;
        StringView _resetRequest;
        StringView _fieldName;    ///< of the open top-level field; empty until NameField or a widget of it names it
        float _fieldLeft = 0.0f;  ///< the screen position the open top-level field began at
        float _fieldTop = 0.0f;
        float _fieldWidth = 0.0f;
        bool _fieldEdited = false;  ///< the user changed something of the open top-level field
        /// The name drawn left of a presence check box, for the value after it; empty once the value took it
        Optional<NumberNameRect> _presenceName;
        /// The fields between BeginField and EndField, outermost first (a compound's children are visited inside its bracket). Inline, since the visitor is made again every frame
        SmallVector<FieldAttributes, kInlineListDepth> _fields;
        /// The open lists, innermost last
        SmallVector<OpenList, kInlineListDepth> _lists;
    };

}  // namespace BECore
