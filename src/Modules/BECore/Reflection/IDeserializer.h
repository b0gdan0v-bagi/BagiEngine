#pragma once

#include <BECore/Format/Format.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Utils/EnumUtils.h>
#include <initializer_list>

namespace BECore {

    class IComponent;
    struct Quat;
    class SceneNode;

    /**
     * @brief Error information for deserialization failures
     */
    struct DeserializeError {
        String path;  // Full path to the field, e.g. "player.inventory.items[3].name"
        String errorMessage;
        int32_t line = 0;  // Line number for XML (0 for binary)
    };

    /// A `type` no factory of its base knows, of a list whose unknown element loads as the base class itself
    struct UnknownFactoryType {
        String baseName;
        String typeName;  // As QuotableValue() gives it: it is a text of the input
    };

    /**
     * @brief What a load does with a finding: content that loaded but looks wrong
     *
     * Off records nothing (the default: a save or a UI document rejects the whole document on any error, so a new finding must not
     * make an existing file fail). Warn stores the finding in GetWarnings() and leaves HasErrors() alone. Error makes it an
     * ordinary error.
     */
    CORE_ENUM(DiagnosticsMode, uint8_t, Off, Warn, Error)

    /**
     * @brief What a load does with a name the PoolString table does not hold, for input whose author must not grow the table, which never frees
     *
     * Intern puts it there. KnownOnly refuses it. SkipUnknown takes it as the empty string and reports nothing: the checking pass of a load
     * that is done again under Intern once it found no error. What depends on two new names differing (the keys of one map) shows only in
     * that second load.
     */
    CORE_ENUM(PoolNameMode, uint8_t, Intern, KnownOnly, SkipUnknown)

    /**
     * @brief Interface for deserialization (reading data)
     *
     * A value is read with ReadAttribute. The deprecated `Read` is a second form that only an XML document tells apart, as the text of a
     * child element: by default it is ReadAttribute behind FindsElement, so a reader with one form of a value overrides only those.
     *
     * Path tracking is maintained automatically when subclasses call
     * PushPathSegment / PushPathArrayIndex / PopPathSegment in their
     * BeginObject / EndObject / BeginArray / EndArray / BeginArrayElement /
     * EndArrayElement overrides.
     */
    class IDeserializer : public IArchiveBase {
    public:
        virtual ~IDeserializer() = default;

        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, bool& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, int8_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, uint8_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, int16_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, uint16_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, int32_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, uint32_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, int64_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, uint64_t& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, float& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, double& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, String& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }
        [[deprecated("use ReadAttribute")]] virtual bool Read(StringView name, PoolString& outValue) {
            return FindsElement(name) && ReadAttribute(name, outValue);
        }

        // =================================================================
        // Attribute deserialization (from XML attributes, inline for binary)
        // =================================================================

        virtual bool ReadAttribute(StringView name, bool& outValue) = 0;
        virtual bool ReadAttribute(StringView name, int8_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, uint8_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, int16_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, uint16_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, int32_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, uint32_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, int64_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, uint64_t& outValue) = 0;
        virtual bool ReadAttribute(StringView name, float& outValue) = 0;
        virtual bool ReadAttribute(StringView name, double& outValue) = 0;
        virtual bool ReadAttribute(StringView name, String& outValue) = 0;
        virtual bool ReadAttribute(StringView name, PoolString& outValue) = 0;

        /**
         * @brief The text of an attribute as a view, for a caller that only looks at it (the factory `type`)
         *
         * The view is valid until the next read or load on this reader. The default reads the attribute into a String the reader keeps and reuses,
         * so a reader whose text sits in memory it owns (XmlDeserializer) overrides it and copies nothing. A missing attribute is false and
         * @p outView stays as it was.
         */
        virtual bool ReadAttributeView(StringView name, StringView& outView);

        // =================================================================
        // Links to live objects of a scene (`LinkTraits.h`). A reader that cannot find one reads nothing and answers false, so content that
        // names one has an unknown key
        // =================================================================

        virtual bool ReadNodeLink(StringView /*name*/, SceneNode*& /*outNode*/) {
            return false;
        }

        /// @p typeName is the class the pointer wants, empty for any component: a reader may let its input leave the class out
        virtual bool ReadComponentLink(StringView /*name*/, StringView /*typeName*/, IComponent*& /*outComponent*/) {
            return false;
        }

        // =================================================================
        // Strict values
        // =================================================================

        /**
         * @brief Opt in to strict reading of numbers and booleans from text
         *
         * Off by default: a text format reads leniently (a malformed number is 0, any
         * text but "true" / "1" is false) and nothing is reported. On, a bool that is not
         * true / false / 1 / 0 and an integer or float whose whole text is not a number
         * of the target type (also out of range) is reported as an error and the target
         * keeps its value (the read returns false). Only text formats have text to check:
         * the default does nothing, and BinaryDeserializer keeps it.
         */
        virtual void SetStrictValues(bool /*strict*/) {}

        /**
         * @brief Whether strict values are on (always false when not supported)
         */
        virtual bool IsStrictValues() const {
            return false;
        }

        // =================================================================
        // Strict layout
        // =================================================================

        /**
         * @brief Opt in to errors for what a read would pass over in silence: a key written twice, a text nothing reads, a second root
         *
         * Off by default, and independent of strict values and of the diagnostics mode: a fault of the layout is always an error. Set it
         * before the load, which parses and keeps lines for it. Only a format that can hold such things implements it: the default does
         * nothing.
         */
        virtual void SetStrictLayout(bool /*strict*/) {}

        /**
         * @brief Whether strict layout is on (always false when not supported)
         */
        virtual bool IsStrictLayout() const {
            return false;
        }

        // =================================================================
        // Names of the input
        // =================================================================

        /**
         * @brief Choose the PoolNameMode; Intern by default
         *
         * Set it before the load; it stays for the next one. JsonDeserializer, the reader of a client's text, honours it for every PoolString
         * it reads. XmlDeserializer and BinaryDeserializer read content and intern their own reads whatever the mode.
         */
        void SetPoolNameMode(PoolNameMode mode) {
            _poolNameMode = mode;
        }

        PoolNameMode GetPoolNameMode() const {
            return _poolNameMode;
        }

        /// Whether KnownOnly has refused a name since the load began or the errors were cleared; the errors say where
        bool HasRefusedName() const {
            return _hasRefusedName;
        }

        /**
         * @brief The PoolString of a name the input gives, under the PoolNameMode
         *
         * **A loader that makes a PoolString by hand out of a text it read takes it from here**: an Intern of its own lets the input grow the
         * pool. Intern gives the text, put in the pool when new. The other modes give the string the pool holds; for a text it does not hold,
         * SkipUnknown gives the empty string and reports nothing, KnownOnly gives nothing, with an error under @p key. They also refuse, with
         * an error, a text over ReaderLimits::kMaxPoolStringBytes.
         */
        [[nodiscard]] Optional<PoolString> MakePoolName(StringView key, StringView text);

        // =================================================================
        // Load diagnostics
        // =================================================================

        /**
         * @brief Choose what ReportFinding does; Off by default, and the same for every format
         *
         * Set it before the load: a finding is recorded when it is found.
         */
        void SetDiagnostics(DiagnosticsMode mode) {
            _diagnostics = mode;
        }

        DiagnosticsMode GetDiagnostics() const {
            return _diagnostics;
        }

        /**
         * @brief Whether a load with diagnostics on checks the `required` and `range` of a field; on by default
         *
         * Off for a reader of values as a live object held them, which is to hear only of what a load leaves out.
         */
        void SetAttributeChecks(bool check) {
            _attributeChecks = check;
        }

        bool ChecksAttributes() const {
            return _attributeChecks;
        }

        /**
         * @brief The findings recorded under Warn, apart from the errors
         *
         * Same entry as an error and the same limits (ReaderLimits::kMaxRecordedErrors, cut texts).
         */
        const Vector<DeserializeError>& GetWarnings() const {
            return _warnings;
        }

        /**
         * @brief Forget the recorded warnings (ClearErrors() clears errors only)
         */
        void ClearWarnings() {
            _warnings.clear();
        }

        /**
         * @brief Whether the current scope has an entry called @p name (an attribute or a child element; in binary, an entry of any kind)
         *
         * Lets a loader tell a missing key from a key that holds the default. The default is true, so a reader that cannot tell
         * never produces a false "missing".
         */
        virtual bool HasKey(StringView /*name*/) const {
            return true;
        }

        /**
         * @brief Append the names of the attributes of the current scope, in document order
         *
         * For a loader that takes every attribute as an entry (`<context caster="UnitStats"/>`). It is not an ask of the keys: a name that
         * the caller then reads is asked by that read, so the unknown-key finding stays right. The caller passes an empty list. The
         * default adds none (binary and JSON have no attributes apart from the members), so such a loader keeps its list form there.
         */
        virtual void AttributeNames(Vector<String>& /*names*/) const {}

        /**
         * @brief Whether the current scope has @p name as a plain value that BeginObject would refuse with an error
         *
         * The default is false: a text and a binary reader open an object around a plain value without an error. A reader that is
         * strict about the shape of a member (JSON) says true for a member that is neither an object nor an array, so a loader that accepts
         * both forms (`Value<T>`: `damage="12"` and `<damage value="12"/>`) can read the plain one without opening it.
         */
        virtual bool IsScalarMember(StringView /*name*/) const {
            return false;
        }

        /**
         * @brief Whether the current scope has the `Quat` @p name as a turn in degrees rather than by its members
         *
         * False but in a reader of a client's message that was told to take such turns: a content file holds the quaternion.
         */
        virtual bool IsTurnMember(StringView /*name*/) const {
            return false;
        }

        /// Reads a member that `IsTurnMember` said yes to; a refused one is an error of the reader and leaves @p outValue
        virtual bool ReadTurn(StringView /*name*/, Quat& /*outValue*/) {
            return false;
        }

        /**
         * @brief Tell the reader that the current scope has a key that the caller reads by hand
         *
         * A reader that finds keys nobody read (the unknown-key finding) counts it as read. The default does nothing.
         */
        virtual void NoteKnownKey(StringView /*name*/) {}

        /**
         * @brief Close the root scope when the load is done
         *
         * The reflected struct of a config is read at the root with no BeginObject, so nothing else ends that scope. The default does
         * nothing.
         */
        virtual void FinishLoad() {}

        /**
         * @brief Tell the reader that the caller leaves the rest of the current scope unread on purpose
         *
         * For an element a loader drops without reading it (a disabled element, one past the capacity of a fixed container): its keys are
         * not unknown keys. The default does nothing.
         */
        virtual void SkipScope() {}

        /**
         * @brief Say how the value of the next read is written, for a reader whose refusal names it (`a vector {x, y, z}`)
         *
         * @p form is borrowed until the refusal of that read: a literal. The default drops it.
         */
        virtual void ExpectForm(StringView /*form*/) {}

        /**
         * @brief Report content that loaded but looks wrong, at the current path + key; the field keeps what was read
         *
         * Off does nothing, Warn stores a warning, Error stores an error (HasErrors() becomes true).
         */
        void ReportFinding(StringView key, StringView message) {
            if (_diagnostics == DiagnosticsMode::Off) {
                return;
            }
            RecordFinding(key, message);
        }

        // =================================================================
        // Unknown types of factory objects
        // =================================================================

        /**
         * @brief Note that an element of the type @p typeName loaded as a plain @p baseName; each pair is kept once
         *
         * Neither an error nor a warning: HasErrors() does not change, and the caller of the load decides what to say.
         */
        void NoteUnknownType(StringView baseName, StringView typeName);

        /// What NoteUnknownType() kept since the last document was loaded, at most ReaderLimits::kMaxRecordedErrors
        const Vector<UnknownFactoryType>& GetUnknownTypes() const {
            return _unknownTypes;
        }

        // =================================================================
        // Purpose filter (asset parts)
        // =================================================================

        /**
         * @brief Load one part of an asset only: a reflected type of another purpose is refused
         *
         * Empty (the default) accepts every type. With a part set, the generated `Deserialize` of a class of
         * another purpose than `Common` and @p part returns at once without reading a field, and a factory
         * element of such a type is dropped before it is created (see Ser::Detail::LoadElement). The filter
         * stays when the reader loads another document.
         */
        void SetPurposeFilter(Optional<AssetPurpose> part) {
            _purposeFilter = part;
        }

        Optional<AssetPurpose> GetPurposeFilter() const {
            return _purposeFilter;
        }

        /**
         * @brief Whether the filter lets a type of @p typePurpose be read; reports an error at the current path when it does not
         *
         * Called by generated code and by the factory sites with the type's own name, so the error reads
         * `Type 'X' (purpose visual) is not allowed in the sim part`.
         */
        bool AcceptsPurpose(AssetPurpose typePurpose, StringView typeName) {
            if (!_purposeFilter || IsAllowedIn(typePurpose, *_purposeFilter)) {
                return true;
            }
            ReportError({}, Format("Type '{}' (purpose {}) is not allowed in the {} part", typeName, PurposeName(typePurpose), PurposeName(*_purposeFilter)));
            return false;
        }

        // =================================================================
        // Error tracking
        // =================================================================

        virtual bool HasErrors() const = 0;
        virtual const Vector<DeserializeError>& GetErrors() const = 0;
        virtual void ClearErrors() = 0;

        // =================================================================
        // Path-based error reporting (non-virtual, uses path stack)
        // =================================================================

        /**
         * @brief Build the full path string from the current path stack + key
         *
         * Format: "player.inventory.items[3].name"
         */
        String GetCurrentPath(StringView leafKey = {}) const {
            String result;
            result.reserve(64);
            for (const auto& seg : _pathStack) {
                if (seg.isArrayIndex) {
                    result += '[';
                    result += seg.name;
                    result += ']';
                } else {
                    if (!result.empty()) {
                        result += '.';
                    }
                    result += seg.name;
                }
            }
            if (!leafKey.empty()) {
                if (!result.empty()) {
                    result += '.';
                }
                result.append(leafKey.data(), leafKey.size());
            }
            return result;
        }

        /// @brief Report an error at the current path + key
        void ReportError(StringView key, StringView message) {
            String fullPath = GetCurrentPath(key);
            AddError(StringView(fullPath), message, 0);
        }

    protected:
        IDeserializer() = default;
        IDeserializer(const IDeserializer&) = default;
        IDeserializer& operator=(const IDeserializer&) = default;
        IDeserializer(IDeserializer&&) = default;
        IDeserializer& operator=(IDeserializer&&) = default;

        /**
         * @brief Whether the deprecated `Read` of @p name goes on to read; on false it reads nothing and answers false
         *
         * True by default, which leaves a missing key to ReadAttribute. A reader whose `Read` reports a missing element does it here.
         */
        virtual bool FindsElement(StringView /*name*/) {
            return true;
        }

        /// Whether the list the findings go to (the warnings under `Warn`, else the errors) holds all it records, so a check may stop looking
        bool FindingsFull() const;

        /**
         * @brief Whether a text of @p length bytes may become a PoolString; when not, reports the limit and the length under @p key
         *
         * A reader calls it before PoolString::Intern and leaves the field as it was on false.
         */
        bool AcceptPoolStringLength(StringView key, size_t length);

        /// For a reader that starts a document or clears its errors
        void ForgetRefusedName() {
            _hasRefusedName = false;
        }

        /**
         * @brief Subclasses call this to register a named path segment
         *        (BeginObject, BeginArray)
         */
        void PushPathSegment(StringView name) {
            PathSegment seg;
            seg.name.assign(name.data(), name.size());
            seg.isArrayIndex = false;
            _pathStack.push_back(eastl::move(seg));
        }

        /**
         * @brief Subclasses call this to register an array index segment
         *        (BeginArrayElement)
         */
        void PushPathArrayIndex(size_t index) {
            PathSegment seg;
            // Convert index to decimal string without external dependencies
            char buf[24];
            char* p = buf + sizeof(buf);
            *--p = '\0';
            size_t n = index;
            do {
                *--p = static_cast<char>('0' + (n % 10));
                n /= 10;
            } while (n != 0);
            seg.name.assign(p);
            seg.isArrayIndex = true;
            _pathStack.push_back(eastl::move(seg));
        }

        /**
         * @brief Subclasses call this in EndObject / EndArray / EndArrayElement
         */
        void PopPathSegment() {
            if (!_pathStack.empty()) {
                _pathStack.pop_back();
            }
        }

        /**
         * @brief Store an error; both readers store it with StoreError()
         */
        virtual void AddError(StringView path, StringView message, int32_t line) = 0;

        /**
         * @brief Forget the open objects and arrays and the unknown types, for a reader that is about to load another document
         */
        void ClearPathSegments() {
            _pathStack.clear();
            _unknownTypes.clear();
        }

        /**
         * @brief Append an error to @p errors within the limits of ReaderLimits
         *
         * The path and the message are cut to kMaxErrorTextBytes (they can hold text of the input), and a control character in them is replaced by '?' (they reach a log line and a reply). The list
         * holds at most kMaxRecordedErrors: the last place says once that the rest were dropped.
         */
        static void StoreError(Vector<DeserializeError>& errors, StringView path, StringView message, int32_t line);

        /**
         * @brief The first @p maxBytes of @p text, or fewer so that no UTF-8 sequence is split
         */
        static StringView CutText(StringView text, size_t maxBytes);

    public:
        /**
         * @brief A text of the input as a message outside a reader may quote it
         *
         * Cut to ReaderLimits::kMaxQuotedValueBytes (then ends in "..."), control characters replaced as in a reader error.
         */
        static String QuotableValue(StringView text);

        /**
         * @brief ", did you mean 'y'?" for an unknown key, or an empty text
         *
         * y is the nearest name of @p askedKeys (at most 2 edits away and under half the length of @p unknown, case of ASCII letters
         * ignored). Both sides are cut before the comparison, so the work of one hint is bounded whatever the input.
         */
        static String MakeDidYouMeanHint(StringView unknown, std::initializer_list<const Vector<String>*> askedKeys);

        /// The same over lists of views (the lists of XmlDeserializer's scopes, which live in an arena); include <BECore/Memory/ArenaAllocator.h> to call it
        static String MakeDidYouMeanHint(StringView unknown, std::initializer_list<const ArenaVector<StringView>*> askedKeys);

    private:
        /// The one routine behind both MakeDidYouMeanHint overloads; the lists hold Strings or views
        template <typename List>
        static String BuildDidYouMeanHint(StringView unknown, std::initializer_list<const List*> askedKeys);

        void RecordFinding(StringView key, StringView message);

        struct PathSegment {
            String name;
            bool isArrayIndex = false;
        };
        Vector<PathSegment> _pathStack;
        String _attributeViewText;
        Vector<DeserializeError> _warnings;
        Vector<UnknownFactoryType> _unknownTypes;
        DiagnosticsMode _diagnostics = DiagnosticsMode::Off;
        bool _attributeChecks = true;
        PoolNameMode _poolNameMode = PoolNameMode::Intern;
        bool _hasRefusedName = false;
        Optional<AssetPurpose> _purposeFilter;
    };

}  // namespace BECore
