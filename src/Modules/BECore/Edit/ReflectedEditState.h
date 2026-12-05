#pragma once

#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The fields of a type that a ReflectedEditState captures, those with both `save` and `load`, hidden and readonly ones too; found once per type
    class ReflectedFieldLayouts {
    public:
        /// Answers true for a field the owner of the states captures in some other way
        using IsLeftOut = bool (*)(const FieldRef& field);

        explicit ReflectedFieldLayouts(IsLeftOut isLeftOut = nullptr) : _isLeftOut(isLeftOut) {}

        /// The fields of @p type and its parents; the reference lives as long as this, through a move too
        [[nodiscard]] const Vector<FieldRef>& Of(const TypeInfo& type);

    private:
        IsLeftOut _isLeftOut = nullptr;
        HashMap<uint64_t, UniquePtr<Vector<FieldRef>>> _layouts;
    };

    /// One captured field, as the XML text its `FieldDesc::save` writes
    struct ReflectedFieldText {
        /// The field of the reflected type (static storage)
        const FieldDesc* field = nullptr;
        String text;
    };

    /// One field that saves otherwise than at a capture, as the texts of both moments
    struct ReflectedFieldChange {
        const FieldDesc* field = nullptr;
        String before;
        String after;
    };

    /**
     * @brief What the fields of one reflected object hold at one moment, to tell afterwards what an edit changed
     *
     * Kept and captured again and again by its user: a capture serializes a field only when the hash of what it saves moved, so capturing an unchanged
     * object again allocates nothing (unless the save of a field itself does, as a hash map's does).
     */
    class ReflectedEditState {
    public:
        /// Takes the fields of @p object, none for an empty handle. @p layouts must outlive this state, and be the same for every capture of it
        void Capture(const TypedRef& object, ReflectedFieldLayouts& layouts);

        /// The fields that changed since the last `Capture`, which must have been of an object of the type of @p object
        [[nodiscard]] Vector<ReflectedFieldChange> Diff(const TypedRef& object) const;

        /// Every captured field with its text
        [[nodiscard]] Vector<ReflectedFieldText> Texts() const;

    private:
        struct Field {
            const FieldDesc* desc = nullptr;
            uint64_t hash = 0;
            String text;
        };

        /// Of the captured object's type, owned by the layouts; null while nothing is captured
        const Vector<FieldRef>* _layout = nullptr;
        Vector<Field> _fields;
    };

    /// The hash of what `save` of @p field, a field of the type of @p object, writes; allocates nothing (unless that save does)
    [[nodiscard]] uint64_t HashReflectedField(const TypedRef& object, const FieldRef& field);

    /// What that `save` writes, as the XML text a ReflectedEditState holds
    [[nodiscard]] String SaveReflectedField(const TypedRef& object, const FieldRef& field);

    /**
     * @brief Replaces @p field of @p object by what @p text, written by the `save` of that field, holds
     *
     * False, with the field as it was, when the type of @p object has no such field or the text is refused (the errors are logged).
     */
    [[nodiscard]] bool LoadReflectedField(const TypedRef& object, const FieldDesc& field, const String& text);

}  // namespace BECore
