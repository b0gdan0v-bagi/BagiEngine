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
     * What the attributes of `BE_FIELD_ATTRS(...)` (`.claude/rules/reflection-module.md`), references, containers and marks look like:
     * `src/Widgets/FieldDrawers/CLAUDE.md`, "What the property visitor draws"; the field drawers: "The registry" there.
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
