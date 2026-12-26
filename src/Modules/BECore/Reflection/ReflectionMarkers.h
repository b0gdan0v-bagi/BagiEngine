#pragma once

#include <BECore/Types/Types.h>

/**
 * @file ReflectionMarkers.h
 * @brief The markers meta_generator reads from the source text: BE_CLASS, BE_EVENT, BE_REFLECT_FIELD, BE_FIELD_ATTRS, BE_FUNCTION, BE_EVENT_FIELD, BE_EDITOR_COMMAND.
 *
 * The generated `Generated/<Stem>.gen.hpp` is included by the class's own .cpp only: it holds non-template definitions,
 * so other callers of Serialize / Deserialize / WriteJson link against them without including it. `WriteJson` writes the object
 * `Serialize` saves, keys sorted; a `BE_CLASS` also has `WriteJsonMembers`, which a class with a reflected parent
 * merges with the members of the classes above it (Control/JsonWriteReflect.h).
 */

namespace BECore {

    // The default argument is given here only: repeating it in the definition (TypeTraits.h) is ill-formed
    template <typename T, typename = void>
    struct ReflectionTraits;

    struct ClassMeta;

    class ISerializer;
    class IDeserializer;
    class JsonWriter;

    class IPropertyVisitor;

}  // namespace BECore

namespace BECore::JsonWrite {

    class MemberMerge;

}  // namespace BECore::JsonWrite

// =============================================================================
// BE_CLASS - inside the class body; declares what the generated .gen.hpp defines
// =============================================================================
//
// Usage:
//   BE_CLASS(ClassName)                                 - Standard reflection
//   BE_CLASS(ClassName, FACTORY_BASE)                   - Mark as factory base for enum generation
//   BE_CLASS(ClassName, FACTORY_BASE, ELEMENT=sink)     - Options combine; ELEMENT names the XML element of the base's arrays
//   BE_CLASS(ClassName, FACTORY_BASE, REGISTER_SELF)    - A concrete base registers itself beside its derived classes
//   BE_CLASS(ClassName, ICON=image)                     - Lucide icon name for the editor, read into ClassMeta::icon
//                                                         (kebab case [a-z0-9-]+; other values warn and are ignored)
//   BE_CLASS(ClassName, PURPOSE=visual)                 - Part of an asset the class belongs to (sim, visual or editor),
//                                                         read into ClassMeta::purpose; without it the class is Common,
//                                                         which every part may hold (other values warn and are ignored)
//
// @param ClassName The name of the containing class (required for static methods)
// @param ...       Options, read by meta_generator, not by the preprocessor (an unknown one is ignored without a warning)
// =============================================================================

#define BE_CLASS(ClassName, ...)                                                                                                                                                                       \
public:                                                                                                                                                                                                \
    /** @brief The class this marker stands in: a derived class with none of its own inherits it, and is told by that */                                                                               \
    using ReflectedClass = ClassName;                                                                                                                                                                  \
    /** @brief Get the type name as string_view */                                                                                                                                                     \
    static BECore::StringView GetStaticTypeName();                                                                                                                                                     \
    /** @brief Get the number of reflected fields */                                                                                                                                                   \
    static size_t GetStaticFieldCount();                                                                                                                                                               \
    /** @brief Iterate over all reflected fields (mutable) */                                                                                                                                          \
    template <typename Func>                                                                                                                                                                           \
    static constexpr void ForEachFieldStatic(ClassName& obj, Func&& func);                                                                                                                             \
    /** @brief Iterate over all reflected fields (const) */                                                                                                                                            \
    template <typename Func>                                                                                                                                                                           \
    static constexpr void ForEachFieldStatic(const ClassName& obj, Func&& func);                                                                                                                       \
    /** @brief Get static ClassMeta for this type (defined in generated code) */                                                                                                                       \
    static const ::BECore::ClassMeta& GetStaticTypeMeta();                                                                                                                                             \
    /** @brief Get runtime ClassMeta for this instance (virtual -- correct type returned through base pointer) */                                                                                      \
    virtual const ::BECore::ClassMeta& GetTypeMeta() const {                                                                                                                                           \
        return GetStaticTypeMeta();                                                                                                                                                                    \
    }                                                                                                                                                                                                  \
    /** @brief Check if this instance is of type T */                                                                                                                                                  \
    template <typename T>                                                                                                                                                                              \
    bool Is() const {                                                                                                                                                                                  \
        return GetTypeMeta() == T::GetStaticTypeMeta();                                                                                                                                                \
    }                                                                                                                                                                                                  \
    /** @brief Cast to type T, returns nullptr if type mismatch */                                                                                                                                     \
    template <typename T>                                                                                                                                                                              \
    T* Cast() {                                                                                                                                                                                        \
        return Is<T>() ? static_cast<T*>(this) : nullptr;                                                                                                                                              \
    }                                                                                                                                                                                                  \
    /** @brief Cast to type T (const), returns nullptr if type mismatch */                                                                                                                             \
    template <typename T>                                                                                                                                                                              \
    const T* Cast() const {                                                                                                                                                                            \
        return Is<T>() ? static_cast<const T*>(this) : nullptr;                                                                                                                                        \
    }                                                                                                                                                                                                  \
    /** @brief Serialize all reflected fields to ISerializer (write/save) */                                                                                                                           \
    virtual void Serialize(::BECore::ISerializer& s) const;                                                                                                                                            \
    /** @brief Deserialize all reflected fields from IDeserializer (read/load) */                                                                                                                      \
    virtual void Deserialize(::BECore::IDeserializer& d);                                                                                                                                              \
    /** @brief Write the reflected fields as one JSON object (keys sorted, as `Serialize` saves them) */                                                                                               \
    virtual void WriteJson(::BECore::JsonWriter& w) const;                                                                                                                                             \
    /** @brief Write the members of this class into the object a JsonWriter has open, merged by key with @p outer, the classes below it (JsonWriteReflect.h) */                                        \
    virtual void WriteJsonMembers(::BECore::JsonWriter& w, ::BECore::JsonWrite::MemberMerge* outer) const;                                                                                             \
    /** @brief Visit all reflected fields for in-place editing (e.g. ImGui inspector) */                                                                                                               \
    virtual bool AcceptPropertyVisitor(::BECore::IPropertyVisitor& v);                                                                                                                                 \
                                                                                                                                                                                                       \
private:                                                                                                                                                                                               \
    template <typename, typename>                                                                                                                                                                      \
    friend struct ::BECore::ReflectionTraits;                                                                                                                                                          \
                                                                                                                                                                                                       \
public:

// =============================================================================
// BE_EVENT - BE_CLASS without virtual functions (no vptr): an event is never used through a base pointer, so it has
// no GetTypeMeta(), Is<T>() or Cast<T>() and no AcceptPropertyVisitor.
// =============================================================================

#define BE_EVENT(EventName)                                                                                                                                                                            \
public:                                                                                                                                                                                                \
    /** @brief Get the event type name as string_view */                                                                                                                                               \
    static BECore::StringView GetStaticTypeName();                                                                                                                                                     \
    /** @brief Get static ClassMeta for this event type (defined in generated code) */                                                                                                                 \
    static const ::BECore::ClassMeta& GetStaticTypeMeta();                                                                                                                                             \
    /** @brief Get event type hash for efficient dispatch */                                                                                                                                           \
    static uint64_t GetStaticTypeHash();                                                                                                                                                               \
    /** @brief Get the number of reflected fields */                                                                                                                                                   \
    static size_t GetStaticFieldCount();                                                                                                                                                               \
    /** @brief Iterate over all reflected fields (const) */                                                                                                                                            \
    template <typename Func>                                                                                                                                                                           \
    static constexpr void ForEachFieldStatic(const EventName& obj, Func&& func);                                                                                                                       \
    /** @brief Serialize all reflected fields to ISerializer (write/save) */                                                                                                                           \
    void Serialize(::BECore::ISerializer& s) const;                                                                                                                                                    \
    /** @brief Deserialize all reflected fields from IDeserializer (read/load) */                                                                                                                      \
    void Deserialize(::BECore::IDeserializer& d);                                                                                                                                                      \
    /** @brief Write the reflected fields as one JSON object (keys sorted, as `Serialize` saves them) */                                                                                               \
    void WriteJson(::BECore::JsonWriter& w) const;                                                                                                                                                     \
                                                                                                                                                                                                       \
private:                                                                                                                                                                                               \
    template <typename, typename>                                                                                                                                                                      \
    friend struct ::BECore::ReflectionTraits;                                                                                                                                                          \
                                                                                                                                                                                                       \
public:

#if defined(__clang__) || defined(__GNUC__)
/// Marks a field for ReflectionTraits<T>::fields; written on the same line as the declaration.
#define BE_REFLECT_FIELD [[clang::annotate("reflect_field")]]

/**
 * @brief Marks a method for ReflectionTraits<T>::methods: it is listed in the type's schema and, when `MethodDesc::callable`, found
 * and called by name from outside (`CallMethod`); `InvokeMethod` calls it by name with arguments known at compile time.
 *
 * A method nothing outside may call (a lifecycle override the loader calls through its base) is not marked.
 *
 * @example
 *   class MyClass {
 *       BE_CLASS(MyClass)
 *   public:
 *       BE_FUNCTION void Update();
 *       BE_FUNCTION bool Initialize(IDeserializer& deserializer);
 *   };
 */
#define BE_FUNCTION [[clang::annotate("reflect_function")]]

/**
 * @brief Marks an event member of a `BE_CLASS` (an `ObjectEvent<Payload>`, `Reflection/ObjectEvent.h`), written on the same line as the declaration.
 *
 * The generator lists it in `ReflectionTraits<T>::eventFields` under the member's name without its leading underscore, so a client
 * subscribes to and emits it by `(object, name)`. The member is no serialized field. `Payload` is a reflected type (`BE_EVENT` or
 * `BE_CLASS`); one declarator per marker. The generator does not check the member's type: a C++ `static_assert` does.
 *
 * @example
 *   class Button {
 *       BE_CLASS(Button)
 *   public:
 *       BE_EVENT_FIELD ObjectEvent<ButtonClicked> _clicked;  // reached by name as "clicked"
 *   };
 */
#define BE_EVENT_FIELD [[clang::annotate("reflect_event_field")]]
#else
// MSVC has no [[clang::annotate]]: the markers expand to nothing; meta_generator reads their names from the source text either way
#define BE_REFLECT_FIELD /* BE_REFLECT_FIELD */
#define BE_FUNCTION      /* BE_FUNCTION */
#define BE_EVENT_FIELD   /* BE_EVENT_FIELD */
#endif

/**
 * @brief Says that a public method of a component is for C++ only, and why; stands where `BE_FUNCTION` would
 *
 * Every public method of an engine component has one of the two, so that a method a script cannot reach is a decision and not an
 * omission. One marker per declaration and overload; the reason is a non-empty string literal. `CI/scripts/check_component_api.py`
 * holds this and says which methods need no marker. Expands to nothing: the generator does not read it.
 *
 * @example
 *   BE_CPP_ONLY("engine: the renderer calls it") void Submit(RenderQueue& queue);
 */
#define BE_CPP_ONLY(Reason)

/**
 * @brief Attributes of a reflected field, written right after `BE_REFLECT_FIELD`
 *
 * Expands to nothing on every compiler: only the meta generator reads it, from the source text, and writes the values into
 * `ReflectionTraits<T>::fields` as a `FieldAttributes` (`Reflection/FieldAttributes.h`). It is not an argument of
 * `BE_REFLECT_FIELD` so that the marker keeps its one form everywhere.
 *
 * Attributes (comma separated, each at most once): `range(min, max)`, `step(s)`, `tooltip("text")`, `readonly`, `hidden`, `required`,
 * `asset(Texture | Font | Sound | UiDocument | Model)`, `drawer(<name>)`. `range` and `step` need a numeric field, `asset` a string one; `drawer` takes one identifier on a field of any type, the name
 * of the editor the field asks for. An attribute the generator cannot use is a reflection warning. `no_factory` is the generator's own flag, not a `FieldAttributes` member: the `IntrusivePtr<Base>`
 * of the field is not a factory field, so the generated file inlines no `FactoryTraits<Base>` for it (the scene tree: `Scene::_nodes`, `SceneNode::_children`).
 *
 * @example
 *   BE_REFLECT_FIELD BE_FIELD_ATTRS(range(0, 1), step(0.05), tooltip("Share of the screen")) float _opacity = 1.0f;
 */
#define BE_FIELD_ATTRS(...)

/**
 * @brief Declares the id constant of an editor command and its category: `BE_EDITOR_COMMAND(kName, "view.todo", CATEGORY = Agents);`
 *
 * Expands to `inline constexpr auto kName = "view.todo"_intern`; the options are ignored by the compiler. Only meta_generator reads
 * `CATEGORY` (an enumerator of `EditorCommandCategory`), from the source text, and writes `GetGeneratedEditorCommands()`; a marker with no
 * `CATEGORY`, another option, an id that is no plain string literal or an id or name declared twice stops the configure. The id is a
 * literal of its own, not `"..."_intern`, so a header carries no loose pool string.
 *
 * @example
 *   namespace EditorCommandIds {
 *       BE_EDITOR_COMMAND(kViewTodo, "view.todo", CATEGORY = Agents);
 *   }
 */
// clang-format off: it writes `operator""_intern < Id>`
#define BE_EDITOR_COMMAND(Name, Id, ...) inline constexpr auto Name = ::BECore::operator""_intern<Id>()
// clang-format on
