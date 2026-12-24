#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Math/Vec3.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>

/// Fields a script declares and the values each owner of the script keeps (BECore/Scripting/CLAUDE.md, "Script fields")
namespace BECore {

    /// The order is that of the alternatives of ScriptFieldValue
    CORE_ENUM(ScriptFieldType, uint8_t, Number, Boolean, String, Vector, Color)

    using ScriptFieldValue = Variant<double, bool, String, Vec3, Color>;

    inline constexpr size_t kMaxScriptFields = 64;
    /// Stored entries, the unused ones included
    inline constexpr size_t kMaxScriptFieldEntries = 256;
    /// The member of the values that lists the unused entries, so no field may take the name
    inline constexpr StringView kScriptUnusedName = "unused";

    /// The name of a type in a declaration and in a stored entry: `number`, `boolean`, `string`, `vector`, `color`
    [[nodiscard]] StringView ScriptFieldTypeName(ScriptFieldType type);
    [[nodiscard]] Optional<ScriptFieldType> ParseScriptFieldType(StringView name);

    struct ScriptFieldDecl {
        String name;
        ScriptFieldType type = ScriptFieldType::Number;
        /// Holds the alternative of `type`
        ScriptFieldValue defaultValue = 0.0;
        /// Bounds of a number, inclusive; other types have none
        Optional<double> min;
        Optional<double> max;
        String tooltip;
    };

    /// What is wrong with a declaration, at a line of the script
    struct ScriptFieldProblem {
        int32_t line = 0;
        String message;
    };

    /**
     * @brief The fields one script declares, in declaration order, shared by all that use the script
     *
     * Updated in place when the script changes, so whoever holds it reads the new declarations; `GetRevision()` tells that it did.
     * Never update it during a property visit of values that read it: the visit holds names and tooltips of it.
     */
    class ScriptFieldSchema : public RefCounted {
    public:
        [[nodiscard]] const Vector<ScriptFieldDecl>& GetFields() const {
            return _fields;
        }

        [[nodiscard]] const Vector<ScriptFieldProblem>& GetProblems() const {
            return _problems;
        }

        [[nodiscard]] const ScriptFieldDecl* Find(StringView name) const;

        [[nodiscard]] uint32_t GetRevision() const {
            return _revision;
        }

        /// Replaces the declarations; fields past `kMaxScriptFields` are left out
        void Assign(Vector<ScriptFieldDecl> fields, Vector<ScriptFieldProblem> problems = {});

    private:
        Vector<ScriptFieldDecl> _fields;
        Vector<ScriptFieldProblem> _problems;
        uint32_t _revision = 0;
    };

    /// A value somebody wrote, as text: `80`, `true`, any string, `x,y,z`, `#RRGGBB[AA]`
    struct ScriptFieldEntry {
        String name;
        /// The name of a ScriptFieldType; empty takes the declared one. Kept as written, known or not
        String type;
        String value;

        void Serialize(ISerializer& s) const;
        void Deserialize(IDeserializer& d);
        /// Every member is read-only: an entry is written through its field and removed from the list
        bool VisitProperties(IPropertyVisitor& v);
    };

    [[nodiscard]] String FormatScriptFieldValue(const ScriptFieldValue& value);

    /// The value @p text spells for the type and the bounds of @p field; nothing for a text that does not fit. Allocates for a string field only
    [[nodiscard]] Optional<ScriptFieldValue> ParseScriptFieldValue(const ScriptFieldDecl& field, StringView text);

    /**
     * @brief The field values of one owner of a script: the stored entries and the schema they are read against
     *
     * Only the entries are saved, as a list of `{name, type, value}`; none are written for an empty list. A load replaces the entries and
     * keeps the schema of the object it loads into.
     *
     * A property visit presents every declared field as a member of its own with its effective value, and a write of one stores an entry.
     * The entries no declared field reads are the member list `unused`, which takes removals only and is left out when empty. With no schema
     * nothing is known about an entry, so a visit presents none.
     */
    class ScriptFieldValues {
    public:
        ScriptFieldValues() = default;
        ScriptFieldValues(const ScriptFieldValues&) = default;
        ScriptFieldValues(ScriptFieldValues&&) = default;
        ScriptFieldValues& operator=(const ScriptFieldValues&) = default;
        /// Keeps the schema held when @p other has none: a load of a field (`FieldDesc::load`) reads into a default-made value and moves it in
        ScriptFieldValues& operator=(ScriptFieldValues&& other) noexcept;
        ~ScriptFieldValues() = default;

        void SetSchema(IntrusivePtr<ScriptFieldSchema> schema) {
            _schema = eastl::move(schema);
        }

        [[nodiscard]] const ScriptFieldSchema* GetSchema() const {
            return _schema.Get();
        }

        [[nodiscard]] const Vector<ScriptFieldEntry>& GetEntries() const {
            return _entries;
        }

        /// False when entries past `kMaxScriptFieldEntries` were left out
        bool SetEntries(Vector<ScriptFieldEntry> entries);

        /// The value of the entry that fits @p field, else its default
        [[nodiscard]] ScriptFieldValue Effective(const ScriptFieldDecl& field) const;

        /// Whether an entry gives @p field its value
        [[nodiscard]] bool IsSet(const ScriptFieldDecl& field) const {
            return FindFitting(field).has_value();
        }

        /// Whether a declared field reads the entry at @p index: false for an undeclared name, a type or text that does not fit and a second entry of a field
        [[nodiscard]] bool IsUsed(size_t index) const;

        /// Calls @p add with a line for each stored entry no field reads: its field, type, value and why
        void ForEachUnused(FunctionRef<void(StringView)> add) const;

        bool VisitProperties(IPropertyVisitor& v);

    private:
        [[nodiscard]] Optional<size_t> FindFitting(const ScriptFieldDecl& field) const;
        bool VisitDeclared(IPropertyVisitor& v, const ScriptFieldDecl& field);
        bool VisitUnused(IPropertyVisitor& v);
        /// Puts @p value into the entry at @p at, the one that fits the field; with none, into a new entry
        void Store(const ScriptFieldDecl& field, Optional<size_t> at, const ScriptFieldValue& value);

        IntrusivePtr<ScriptFieldSchema> _schema;
        Vector<ScriptFieldEntry> _entries;
        /// What a string member is visited through; kept so that a repeated visit does not allocate
        String _text;
    };

    /// `line N: message`
    [[nodiscard]] String FormatScriptFieldProblem(const ScriptFieldProblem& problem);

    /// A report of an owner of values, made at every read: the declared fields as a list of `{name, type, value, set}`
    struct ScriptFieldList {
        static constexpr bool kWriteOnly = true;

        const ScriptFieldValues* values = nullptr;

        /// A client reads the values themselves by their own paths
        bool VisitProperties(IPropertyVisitor& /*v*/) {
            return false;
        }
    };

    /// A report of an owner of values, made at every read: what is wrong with the declarations and the unused entries, a line each, empty when well
    struct ScriptFieldWarnings {
        static constexpr bool kWriteOnly = true;

        const ScriptFieldValues* values = nullptr;
        /// What a visit of the text shows; kept so that a repeated one does not allocate
        String text;

        /// Appends the lines to @p out
        void Collect(String& out) const;
    };

    namespace PropVisit {

        /// The warnings show as one text, and as no member while there is none
        bool Visit(IPropertyVisitor& v, ScriptFieldWarnings& warnings, StringView key);

    }  // namespace PropVisit

    namespace Ser {

        template <>
        struct DataAccessor<ScriptFieldValues> {
            static void Save(ISerializer& s, const ScriptFieldValues& values, StringView key);
            static bool Load(IDeserializer& d, ScriptFieldValues& values, StringView key);
        };

        template <>
        struct DataAccessor<ScriptFieldList> {
            static void Save(ISerializer& s, const ScriptFieldList& list, StringView key);
            // Never taken, but known: a state dump holds it and is read with unknown names as faults
            static bool Load(IDeserializer& d, ScriptFieldList& /*list*/, StringView key) {
                d.NoteKnownKey(key);
                return false;
            }
        };

        template <>
        struct DataAccessor<ScriptFieldWarnings> {
            static void Save(ISerializer& s, const ScriptFieldWarnings& warnings, StringView key);
            // Never taken, but known: a state dump holds it and is read with unknown names as faults
            static bool Load(IDeserializer& d, ScriptFieldWarnings& /*warnings*/, StringView key) {
                d.NoteKnownKey(key);
                return false;
            }
        };

    }  // namespace Ser

}  // namespace BECore
