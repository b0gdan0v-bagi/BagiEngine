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

    class IComponent;
    class SceneNode;

    CORE_ENUM(ScriptFieldType, uint8_t, Number, Boolean, String, Vector, Color, Node, Nodes, Choice)

    /// A text is the value of a string field, the reference text of a node field (Scene/CLAUDE.md, "Object references") and the option of a choice;
    /// a list of texts is the reference texts of a node list
    using ScriptFieldValue = Variant<double, bool, String, Vec3, Color, Vector<String>>;

    inline constexpr size_t kMaxScriptFields = 64;
    /// Stored entries, the unused ones included
    inline constexpr size_t kMaxScriptFieldEntries = 256;
    /// Links of one node list; a stored list past it is unused
    inline constexpr size_t kMaxScriptListItems = 256;
    inline constexpr size_t kMaxScriptOptions = 64;
    /// The member of the values that lists the unused entries, so no field may take the name
    inline constexpr StringView kScriptUnusedName = "unused";

    /// The name of a type in a declaration and in a stored entry: `number`, `boolean`, `string`, `vector`, `color`, `node`, `nodes`, `choice`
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
        /// The texts a choice takes, distinct, in declaration order; other types have none
        Vector<String> options;
        String tooltip;
        /// A node or node list field that may be left unset; a link that names no node is said all the same
        bool optional = false;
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

        /// No read has given the declarations: what an owner stores is unused for that reason, not because the script lacks the field. Assign() ends it
        void MarkUnread() {
            _unread = true;
        }

        [[nodiscard]] bool IsUnread() const {
            return _unread;
        }

    private:
        Vector<ScriptFieldDecl> _fields;
        Vector<ScriptFieldProblem> _problems;
        uint32_t _revision = 0;
        bool _unread = false;
    };

    /// A value somebody wrote, as text: `80`, `true`, any string, `x,y,z`, `#RRGGBB[AA]`, a reference text, an option; a node list in `items`
    struct ScriptFieldEntry {
        String name;
        /// The name of a ScriptFieldType; empty takes the declared one. Kept as written, known or not
        String type;
        String value;
        /// The reference texts of a node list; saved only when there are some
        Vector<String> items;

        void Serialize(ISerializer& s) const;
        void Deserialize(IDeserializer& d);
        /// Every member is read-only: an entry is written through its field and removed from the list. The links of a `node` or `nodes` entry are
        /// visited as dormant references
        bool VisitProperties(IPropertyVisitor& v);
    };

    /// The text of a value; a list is its texts joined, which nothing reads back
    [[nodiscard]] String FormatScriptFieldValue(const ScriptFieldValue& value);

    /// The value @p text spells for the type, the bounds and the options of @p field; nothing for a text that does not fit and for a node list, which
    /// no one text spells. Allocates only for a string, a node and a choice field
    [[nodiscard]] Optional<ScriptFieldValue> ParseScriptFieldValue(const ScriptFieldDecl& field, StringView text);

    /**
     * @brief The field values of one owner of a script: the stored entries and the schema they are read against
     *
     * Only the entries are saved, as a list of `{name, type, value, items}`; none are written for an empty list. A load replaces the entries and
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

        /// Calls @p link with each reference text, empty ones left out, that the node or node list field @p field holds, and with its place in the
        /// list (none for a node field); nothing for a field of another type. Allocates nothing
        void ForEachLink(const ScriptFieldDecl& field, FunctionRef<void(Optional<size_t>, StringView)> link) const;

        /// Calls @p add with a line for each link of the node or node list field @p field that is not set: the field or its whole list, else each
        /// empty element. Nothing for an optional field and for one of another type
        void ForEachUnsetLink(const ScriptFieldDecl& field, FunctionRef<void(StringView)> add) const;

        /// Calls @p add with a line for each link of @p field that names no node as seen from @p node; a node being removed counts as none
        void ForEachBrokenLink(const ScriptFieldDecl& field, const SceneNode& node, FunctionRef<void(StringView)> add) const;

        bool VisitProperties(IPropertyVisitor& v);

    private:
        [[nodiscard]] Optional<size_t> FindFitting(const ScriptFieldDecl& field) const;
        bool VisitDeclared(IPropertyVisitor& v, const ScriptFieldDecl& field);
        bool VisitNodeList(IPropertyVisitor& v, const ScriptFieldDecl& field, Optional<size_t> at, bool readOnly);
        bool VisitUnused(IPropertyVisitor& v);
        /// The entry at @p at, the one that fits the field; with none, a new one for it, ahead of the entries of the field that do not fit
        ScriptFieldEntry& Claim(const ScriptFieldDecl& field, Optional<size_t> at);
        /// Puts @p value into the entry Claim() gives
        void Store(const ScriptFieldDecl& field, Optional<size_t> at, const ScriptFieldValue& value);

        IntrusivePtr<ScriptFieldSchema> _schema;
        Vector<ScriptFieldEntry> _entries;
        /// What a string member is visited through; kept so that a repeated visit does not allocate
        String _text;
    };

    /// `line N: message`
    [[nodiscard]] String FormatScriptFieldProblem(const ScriptFieldProblem& problem);

    /// A report of an owner of values, made at every read: the declared fields as a list of `{name, type, value, set}`, a choice with its `options`,
    /// and `min`, `max`, `tooltip` and `optional` where the declaration has them.
    /// The value of a node list is a list. With an @p owner that has a node, a node or node list field with links has `targets`: per link its `ref`
    /// and the `path` of the node it names now, or `missing`
    struct ScriptFieldList {
        static constexpr bool kWriteOnly = true;

        const ScriptFieldValues* values = nullptr;
        /// The component that holds the values, from whose node the links are read
        const IComponent* owner = nullptr;

        /// A client reads the values themselves by their own paths
        bool VisitProperties(IPropertyVisitor& /*v*/) {
            return false;
        }
    };

    /// A report of an owner of values, made at every read: what is wrong with the declarations, the unused entries, the links that are not set and
    /// those that name no node (only with an @p owner that has a node), a line each, empty when well
    struct ScriptFieldWarnings {
        static constexpr bool kWriteOnly = true;

        const ScriptFieldValues* values = nullptr;
        /// The component that holds the values, from whose node the links are read
        const IComponent* owner = nullptr;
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
