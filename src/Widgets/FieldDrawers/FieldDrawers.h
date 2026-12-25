#pragma once

#include <BECore/Assert/AssertMacros.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/FieldAttributes.h>
#include <BECore/Reflection/FieldTypeId.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstddef>
#include <cstdio>
#include <type_traits>
#include <utility>

namespace BECore {

    /// What the inspector tells a field drawer about the value it is to draw; valid during the call only
    struct FieldDrawerContext {
        /// The field's name, or the label of an element of a container
        StringView name{};
        /// The inspector's id of this value: a drawer labels its widget `<name>##<id>`, as the inspector labels its own, and one of several widgets makes their ids of it
        int id = 0;
        /// What `BE_FIELD_ATTRS(...)` says about the field, of an element about its container; `range` and `step` are the drawer's to apply
        const FieldAttributes& attributes;
        /// The text the inspector shows while anything the drawer drew is hovered (the field help's, else the attribute's), null for none. It is here
        /// for a place that hover does not reach, such as a popup: a drawer that shows it over its own items shows it twice
        const char* tooltip = nullptr;
    };

    /// While it lives, a field's name stands in a column on the left of its value, as in the Scene Editor's component cards; scopes nest. Main thread only
    class ScopedNamesOnLeft {
    public:
        ScopedNamesOnLeft();
        ~ScopedNamesOnLeft();
        ScopedNamesOnLeft(const ScopedNamesOnLeft&) = delete;
        ScopedNamesOnLeft& operator=(const ScopedNamesOnLeft&) = delete;
    };

    [[nodiscard]] bool AreNamesOnLeft();

    /**
     * @brief Draws @p name in its column, for a value drawn right after it; only inside ScopedNamesOnLeft
     *
     * The next item starts at the value's column and fills the line but for @p trailing pixels. The cell of the name is the last item until that value
     * is drawn; its tooltip is that of ShowNameTooltip. An empty @p name leaves the column blank, for a row that carries on the value above.
     *
     * @p tooltip is the field's: draw no tooltip between this call and the value, since its items would take the value's width
     */
    void BeginNamedValue(StringView name, float trailing = 0.0f, const char* tooltip = nullptr);

    /// The tooltip of the last item, a name that had @p width pixels: the whole name when it did not fit, then @p tooltip (may be null)
    void ShowNameTooltip(StringView name, float width, const char* tooltip);

    /// The label of a widget written as `##<name>##<id>`: with names on the left @p hidden itself, after BeginNamedValue has drawn the name; elsewhere
    /// @p hidden without its first `##`, so ImGui draws the name. @p tooltip is that of BeginNamedValue
    [[nodiscard]] const char* BeginNamedLabel(const char* hidden, const char* tooltip = nullptr);

    /// `<name>##<id>`, the label of the widget of a value, the inspector's own and a drawer's: the QA helpers find a field by it. With names on the left
    /// it is `##<name>##<id>`, which shows nothing: the inspector draws the name apart
    template <size_t Size>
    void WriteFieldLabel(char (&label)[Size], StringView name, int id) {
        snprintf(label, Size, "%s%.*s##%d", AreNamesOnLeft() ? "##" : "", static_cast<int>(name.size()), name.data(), id);
    }

    template <size_t Size>
    void WriteFieldLabel(char (&label)[Size], const FieldDrawerContext& context) {
        WriteFieldLabel(label, context.name, context.id);
    }

    /// The id of the button of the picker that stands before the field of the same @p name and @p id
    template <size_t Size>
    void WritePickerButtonId(char (&button)[Size], StringView name, int id) {
        snprintf(button, Size, "%.*s_pick%d", static_cast<int>(name.size()), name.data(), id);
    }

    /// Draws one value in place of the inspector's own editor and answers whether it changed it
    template <typename T>
    using FieldDrawerFunc = MoveOnlyFunction<bool(const FieldDrawerContext&, T&)>;

    /// A registered drawer; the pointer is to an object of the type it was registered for
    using ErasedFieldDrawer = MoveOnlyFunction<bool(const FieldDrawerContext&, void*)>;

    namespace Detail {

        void AddFieldDrawer(FieldTypeId type, StringView name, ErasedFieldDrawer drawer);
        void RemoveFieldDrawer(FieldTypeId type, StringView name);

        /// The wrapper is bigger than the function's buffer: one allocation per registration
        template <typename T>
        ErasedFieldDrawer EraseFieldDrawer(FieldDrawerFunc<T> func) {
            return [f = std::move(func)](const FieldDrawerContext& context, void* value) -> bool { return f(context, *static_cast<T*>(value)); };
        }

    }  // namespace Detail

    /**
     * @brief The drawer of every value of the type @p T whose field asks for no other one by name: a reflected enum or a compound (`Color`, `Vec2`, a struct)
     *
     * Numbers, `bool` and strings are drawn by a drawer only in a field that names it, and containers and the object behind an `IntrusivePtr` by none
     * (`IPropertyVisitor::VisitCustom`). A later registration for the same type replaces the earlier one. Main thread only, and safe from a static initializer.
     */
    template <typename T>
    void RegisterFieldDrawer(FieldDrawerFunc<T> func) {
        static_assert(!std::is_arithmetic_v<T> && !std::is_same_v<T, PoolString> && !std::is_same_v<T, String>, "a number, a bool and a string take a named drawer only");
        Detail::AddFieldDrawer(FieldTypeId::Of<T>(), {}, Detail::EraseFieldDrawer<T>(std::move(func)));
    }

    /// The drawer of a value of the type @p T in a field marked `BE_FIELD_ATTRS(drawer(<name>))`; otherwise as the registration by type alone
    template <typename T>
    void RegisterFieldDrawer(StringView name, FieldDrawerFunc<T> func) {
        ASSERT(!name.empty(), "a named field drawer needs a name");
        Detail::AddFieldDrawer(FieldTypeId::Of<T>(), name, Detail::EraseFieldDrawer<T>(std::move(func)));
    }

    /// Takes back what RegisterFieldDrawer added for @p T under @p name (empty: the drawer of the type)
    template <typename T>
    void UnregisterFieldDrawer(StringView name = {}) {
        Detail::RemoveFieldDrawer(FieldTypeId::Of<T>(), name);
    }

    /**
     * @brief The drawer of a value of @p type in a field whose `drawer` attribute is @p name (empty: it has none)
     *
     * The one for this name and type, else the drawer of the type, else null: a name nothing is registered under changes nothing. At each of the two
     * steps a registered drawer wins over a built-in one of the editor. Allocates nothing after the first call. The pointer holds until the next
     * registration or removal, so a drawer does neither while it draws.
     */
    ErasedFieldDrawer* FindFieldDrawer(FieldTypeId type, StringView name);

}  // namespace BECore
