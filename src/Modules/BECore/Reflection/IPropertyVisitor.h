#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/FieldAttributes.h>
#include <BECore/Reflection/FieldTypeId.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    class Context;
    class ContextDecl;
    class IDeserializer;
    class ISerializer;
    struct ValueExplanation;

    /// What a container field lets its visitor do (IPropertyVisitor::BeginList)
    struct ListInfo {
        size_t size = 0;
        /// An element can be appended: a resizable container with room, or a map whose key the visitor can supply (text or integer)
        bool canAdd = false;
        /// An element can be removed: a resizable container or a map that is not empty
        bool canRemove = false;
        /// A map: its entries stand under keys, so there is no position to insert at
        bool keyed = false;
    };

    /**
     * @brief What a visitor is told about a `Value<T>` field (`IPropertyVisitor::VisitValueField`): where its value comes from
     *
     * Valid during the call only. @p source is the path of a `Slot` and the formula text of a `Program`; a `Const` has none, its literal is visited right after as the child `value`. @p explain
     * fills the explanation of this value against a context (`ExplainValue`): it allocates, so a visitor calls it only for a field the person looks at, never for every field of every frame.
     */
    struct ValueFieldInfo {
        StringView kind;
        StringView source;
        FunctionRef<void(const Context&, const ContextDecl&, ValueExplanation&)> explain;
    };

    /// What a visitor is told about a reference field (`IPropertyVisitor::VisitReference`)
    struct ReferenceInfo {
        ReferenceTarget target = ReferenceTarget::None;
        bool soft = false;
        /// The class of the component or the asset; empty for a node and for a class with no `BE_CLASS`
        StringView typeName;
        /// What a file of the asset is; `None` when the target is no asset
        AssetKind assetKind = AssetKind::None;
        /// A hard asset reference only, else null: what `AssetRef::Get()` does for @p reference, false when the asset cannot be loaded. Call it during the visit only
        bool (*loadAsset)(const void* reference) = nullptr;
        const void* reference = nullptr;
        /// A reference that is kept and read by nothing: a copy repoints it with the others, no check reports it
        bool dormant = false;
    };

    CORE_ENUM(ListAction, uint8_t, None, Add, Remove, Insert)

    /**
     * @brief What a visitor asks of a container during its visit
     *
     * Advisory: the dispatch applies it once, after `EndList` (never while the elements are visited, so no element moves under
     * a visit), and drops it when the `ListInfo` of the list did not allow it. Add appends a default element (a map: a default
     * value under the key of `VisitNewKey`); Remove takes out the element at `index`, its position in the visit; Insert puts a
     * default element at position `index`, which may be the size (a sequence that `canAdd`, never a map).
     */
    struct ListRequest {
        ListAction action = ListAction::None;
        size_t index = 0;
    };

    /// What `IPointerList::Insert` did; everything but `Inserted` changed nothing
    CORE_ENUM(PointerInsertResult, uint8_t, Inserted, Full, TypeRequired, TypeNotTaken, UnknownType, NotMakeable)

    /**
     * @brief A resizable list of intrusive pointers as a visitor edits it, whatever the element class (`IPropertyVisitor::VisitPointerList`)
     *
     * Valid during that call only. The positions are the caller's to check: an insert takes one up to `Size()`, the others one below it.
     */
    class IPointerList {
    public:
        [[nodiscard]] virtual size_t Size() const = 0;

        /**
         * @brief Puts a new element at @p at, made and initialized as a load makes one
         * @param type The class of a list whose element class has a factory, one of the names of that factory; empty for another list. Never interns
         *
         * `NotMakeable`: the element class is abstract with no factory, or reads more of its own element at a load (`Initialize(IDeserializer&)`).
         */
        [[nodiscard]] virtual PointerInsertResult Insert(size_t at, StringView type) = 0;

        virtual void Erase(size_t at) = 0;

        /// Writes the element at @p at, with its class, as an object of the open scope of @p serializer; nothing for a null element
        virtual void Save(size_t at, ISerializer& serializer) const = 0;

        /// Puts the element `Save` wrote at @p at (null when it wrote nothing); false, with nothing changed, when the list is full or no object can be made of the data
        [[nodiscard]] virtual bool InsertSaved(size_t at, IDeserializer& deserializer) = 0;

        /**
         * @brief Puts at @p at a new element made of what the current scope of @p element holds, as a load of the list makes one
         * @return False, with nothing changed, when the list is full or the data makes no object; what the load reports stays in @p element
         */
        [[nodiscard]] virtual bool InsertLoaded(size_t at, IDeserializer& element) = 0;

    protected:
        IPointerList() = default;
        ~IPointerList() = default;
        IPointerList(const IPointerList&) = default;
        IPointerList& operator=(const IPointerList&) = default;
    };

    /**
     * @brief Abstract interface for visiting (mutable) reflected fields in-place
     *
     * Mirrors ISerializer/IDeserializer but for live editing (e.g. ImGui inspector).
     * Visit() returns true when the field value was modified by the visitor.
     *
     * Compound types (Color, Rect, ...) use BeginCompound/EndCompound to group
     * their sub-fields, analogous to BeginObject/EndObject in IArchiveBase.
     *
     * Every reflected field is visited between `BeginField(attributes)` and `EndField()` (see `PropVisit::VisitField`): the
     * brackets nest around a compound's `BeginCompound` / `EndCompound` and the visits of its children, and `EndField`
     * always follows its `BeginField`. All three field hooks have a default, so a visitor that overrides none of them
     * edits every field except the ones marked `hidden` (see `ShowsHidden`).
     *
     * A container field is visited inside its own `BeginField` / `EndField` too, so its elements see the field's attributes
     * (`range` and `step` mean its numeric elements). The container hooks (`BeginList` ... `EndList`, `VisitNewKey`,
     * `VisitPresence`, `VisitAlternative`) all have defaults: a visitor that overrides none sees a sequence or a map as a
     * compound of its elements, cannot add, remove, engage or switch anything, and edits the elements. A `hidden` field
     * reaches none of the hooks.
     */
    class IPropertyVisitor {
    public:
        virtual ~IPropertyVisitor() = default;

        virtual bool Visit(StringView name, bool& value) = 0;
        virtual bool Visit(StringView name, int8_t& value) = 0;
        virtual bool Visit(StringView name, uint8_t& value) = 0;
        virtual bool Visit(StringView name, int16_t& value) = 0;
        virtual bool Visit(StringView name, uint16_t& value) = 0;
        virtual bool Visit(StringView name, int32_t& value) = 0;
        virtual bool Visit(StringView name, uint32_t& value) = 0;
        virtual bool Visit(StringView name, int64_t& value) = 0;
        virtual bool Visit(StringView name, uint64_t& value) = 0;
        virtual bool Visit(StringView name, float& value) = 0;
        virtual bool Visit(StringView name, double& value) = 0;
        virtual bool Visit(StringView name, PoolString& value) = 0;
        virtual bool Visit(StringView name, String& value) = 0;

        /**
         * @brief Visit a reference (`ObjectRef.h`): @p text is what names the target
         * @return true if the text was changed
         *
         * The default edits it as any other text, so a visitor that overrides nothing sees a `PoolString` field. A visitor that wraps another forwards the call, or the kind is lost.
         */
        virtual bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) {
            return Visit(name, text);
        }

        /**
         * @brief Visit a reflected enum field; @p selectedIndex is in [0, enumCount)
         * @return true if the selection was changed; the default changes nothing
         */
        virtual bool VisitEnum(StringView name, const StringView* enumNames, size_t enumCount, size_t& selectedIndex) {
            return false;
        }

        /**
         * @brief A reflected enum or a compound value (a type with `VisitProperties` or `AcceptPropertyVisitor`) is about to be visited: a visitor may take it over, told its type
         * @param value An object of exactly @p type (a class derived from a type has its own id); not kept past the call
         * @param changed Comes in false; a visitor that takes the value sets it when it changed the value
         * @return true when the visitor handled the value: no other call is made for it. The default answers false, and a visitor that answers false leaves the value as it is
         *
         * Offered for a field, a container element and the value of an `Optional` alike, before `VisitEnum` or `BeginCompound`. Strings, numbers, containers and the object behind
         * an `IntrusivePtr` get no offer.
         */
        virtual bool VisitCustom(StringView name, FieldTypeId type, void* value, bool& changed) {
            return false;
        }

        /**
         * @brief Begin a compound field group (e.g. tree node in ImGui)
         * @return true if the group is open (children should be visited)
         */
        virtual bool BeginCompound(StringView name) {
            return true;
        }

        /**
         * @brief End the compound field group opened by BeginCompound
         *
         * Only called when BeginCompound returned true.
         */
        virtual void EndCompound() {}

        /**
         * @brief A reflected field is about to be visited
         * @param attributes What `BE_FIELD_ATTRS(...)` says about the field (`FieldAttributes{}` when it has none); valid until `EndField`
         *
         * A visitor that draws or checks the field reads them here and applies them to the `Visit` / `VisitEnum` /
         * `BeginCompound` calls that follow.
         */
        virtual void BeginField(const FieldAttributes& attributes) {}

        /// @brief The field opened by `BeginField` has been visited (after its compound's `EndCompound`, when it is one)
        virtual void EndField() {}

        /**
         * @brief A sequence (`Vector`, `SmallVector`, `FixedVector`, `Array`) or a map (`HashMap`, `FixedHashMap`, `Map`) begins
         * @return true when its elements are to be visited; the default opens a compound, `BeginCompound(name)`
         *
         * Then each element is visited under its label (`[i]` in a sequence; in a map the text of a string, integer or enum key,
         * `[i]` for another key) and followed by `EndListElement`; a map that allows an add gets `VisitNewKey` after the last
         * element; `EndList` closes the list, only when this returned true.
         */
        virtual bool BeginList(StringView name, const ListInfo& info) {
            return BeginCompound(name);
        }

        /// @brief Element @p index has been visited; a visitor that removes it writes the request here
        virtual void EndListElement(size_t index, ListRequest& request) {}

        /// @brief The list opened by BeginList ends (the default closes the compound, `EndCompound()`); the request is applied after this call
        virtual void EndList(ListRequest& request) {
            EndCompound();
        }

        /**
         * @brief The key an add to a map would use, for a map with text keys; called before `EndList` when the list allows an add
         * @param key Comes in empty; what it holds when an `Add` request is applied is the key of the new entry
         *
         * A key the map already has is not added. The default leaves the key empty.
         */
        virtual void VisitNewKey(String& key) {}

        /// @brief The same for a map with integer keys: @p key comes in as the smallest non-negative integer that is no key yet
        virtual void VisitNewKey(int64_t& key) {}

        /**
         * @brief An `Optional` field: whether it holds a value, before the value is visited (under the same name, when it holds one)
         * @return true when the visitor changed @p present: the dispatch then engages a default value or resets the optional
         */
        virtual bool VisitPresence(StringView name, bool& present) {
            return false;
        }

        /**
         * @brief A `Variant` field: which alternative is active, inside its compound and before the active alternative is visited
         *        under `value`
         * @param count How many alternatives the variant has; @p index is the active one
         * @return true when the visitor set another index: the dispatch emplaces a default value of that alternative
         */
        virtual bool VisitAlternative(StringView name, size_t count, size_t& index) {
            return false;
        }

        /**
         * @brief A resizable sequence of intrusive pointers (`Vector<IntrusivePtr<T>>` and its fixed forms), before its compound opens under the same name
         * @return true when the visitor changed the list; the default changes nothing, so a visitor that overrides it not only edits the objects
         */
        virtual bool VisitPointerList(StringView name, IPointerList& list) {
            return false;
        }

        /**
         * @brief A sequence whose elements no visit reaches (the variants of a canvas have no property visit), so only their number can change
         * @param request What the visitor writes here is applied right after the call, when @p info allows it; the default asks for nothing
         */
        virtual void VisitSealedList(StringView name, const ListInfo& info, ListRequest& request) {}

        /**
         * @brief A `Value<T>` field (a literal, a read of a context or a formula) opens its compound: what it is, before its literal is visited
         *
         * Called for every kind, inside the compound of the field and only when the compound is open (`BeginCompound` returned true), so a closed node costs nothing. The default does nothing.
         */
        virtual void VisitValueField(StringView name, const ValueFieldInfo& info) {}

        /**
         * @brief Whether the visitor wants the fields marked `hidden` too
         *
         * `false` by default: a `hidden` field gets no `BeginField`, no `Visit` and no `EndField`. A visitor that lists
         * every field (a dump, a diff) returns true.
         */
        virtual bool ShowsHidden() const {
            return false;
        }

        /**
         * @brief The String a text field that is not a `String` (a FixedString, another allocator) is edited through, for the dispatch (`VisitText` of PropertyVisitorDispatch.h)
         *
         * One per visitor, so its capacity is kept from field to field: a text that fits the inline buffer never allocates and a longer one allocates once, not once per field. Nothing else
         * uses it, and a text field has no children, so no visit of one is open while another starts.
         */
        String& TextScratch() {
            return _textScratch;
        }

    protected:
        IPropertyVisitor() = default;
        IPropertyVisitor(const IPropertyVisitor&) = default;
        IPropertyVisitor& operator=(const IPropertyVisitor&) = default;
        IPropertyVisitor(IPropertyVisitor&&) = default;
        IPropertyVisitor& operator=(IPropertyVisitor&&) = default;

    private:
        String _textScratch;
    };

}  // namespace BECore
