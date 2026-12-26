#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Scripting/IScriptValues.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    class ScriptHost;

    CORE_ENUM(ScriptScopeKind, uint8_t, Struct, List, Math, Single)

    /**
     * @brief The arguments of one call by name, read from `ScriptValue`s: parameter `i` of the method is `arguments[i]`
     *
     * What `CallMethod` reads: a parameter by its declared name, a math value component by component, a struct or a list from the
     * `ScriptTable` that @p values reads, by the field types of the host's registry, a link through the host's handles and links.
     * Numbers follow `ConvertLeaf`, a text is a `StringView`, an enum its name, `monostate` an argument or a field left out. An element
     * of a list that is no table is read as `value`. A key a struct does not have, an empty element and more arguments than parameters
     * are errors. It borrows everything and serves one call. A successful read allocates only what the parameter itself does.
     */
    class ScriptArgumentReader final : public IDeserializer {
    public:
        /// Tables inside tables, the most one call reads
        static constexpr size_t kMaxDepth = 16;
        /// Elements of all the lists of one call: a script can name one table many times, so the length of each list alone bounds nothing
        static constexpr size_t kMaxElements = ReaderLimits::kMaxArrayElements;
        /// Bytes of the texts copied out of the tables of one call, for the same reason
        static constexpr size_t kMaxTableTextBytes = ReaderLimits::kMaxBinaryStreamBytes;

        /// @p values is null for a method that takes no struct and no list
        ScriptArgumentReader(ScriptHost& host, const MethodDesc& method, Span<const ScriptValue> arguments, IScriptValues* values)
            : _host(host), _method(method), _arguments(arguments), _values(values) {}

        ScriptArgumentReader(const ScriptArgumentReader&) = delete;
        ScriptArgumentReader& operator=(const ScriptArgumentReader&) = delete;
        ScriptArgumentReader(ScriptArgumentReader&&) = delete;
        ScriptArgumentReader& operator=(ScriptArgumentReader&&) = delete;

        bool Read(StringView name, bool& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, int8_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, uint8_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, int16_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, uint16_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, int32_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, uint32_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, int64_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, uint64_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, float& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, double& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool Read(StringView name, String& outValue) override;
        bool Read(StringView name, PoolString& outValue) override;

        bool ReadAttribute(StringView name, bool& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, int8_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, uint8_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, int16_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, uint16_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, int32_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, uint32_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, int64_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, uint64_t& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, float& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, double& outValue) override {
            return ReadNumber(name, outValue);
        }
        bool ReadAttribute(StringView name, String& outValue) override {
            return Read(name, outValue);
        }
        bool ReadAttribute(StringView name, PoolString& outValue) override {
            return Read(name, outValue);
        }

        /// A math value or a struct
        bool BeginObject(StringView name) override;
        void EndObject() override {
            CloseScope();
        }

        bool BeginArray(StringView name, StringView elementName, size_t& count) override;
        void EndArray() override {
            CloseScope();
        }
        bool BeginArrayElement() override;
        void EndArrayElement() override {
            CloseScope();
        }

        bool ReadNodeLink(StringView name, SceneNode*& outNode) override;
        bool ReadComponentLink(StringView name, StringView typeName, IComponent*& outComponent) override;

        bool IsStrictValues() const override {
            return true;
        }

        bool HasKey(StringView name) const override;
        /// Reports the arguments past the last parameter
        void FinishLoad() override;

        bool HasErrors() const override {
            return !_errors.empty();
        }
        const Vector<DeserializeError>& GetErrors() const override {
            return _errors;
        }
        void ClearErrors() override {
            _errors.clear();
        }

    protected:
        /// Puts the way through the open scopes in front of the path
        void AddError(StringView path, StringView message, int32_t line) override;

    private:
        /// What is being read inside the argument list
        struct Scope {
            ScriptScopeKind kind = ScriptScopeKind::Single;
            /// Struct and List
            ScriptTable table;
            /// Math and Single: the value
            ScriptValue value;
            /// Struct
            const TypeInfo* info = nullptr;
            /// List: the element. Single: the value
            const TypeDesc* type = nullptr;
            /// The parameter or field that opened it; an element of a list has `index` instead
            StringView name;
            bool element = false;
            size_t index = 0;
            /// List: how many elements, and the one to open next
            size_t count = 0;
            size_t next = 0;
            /// The values made since are dropped when the scope ends
            size_t mark = 0;
        };

        /// Drops what the reads of its life made the binding hold
        class HeldValues {
        public:
            explicit HeldValues(IScriptValues* values) : _values(values), _mark(values != nullptr ? values->Mark() : 0) {}
            ~HeldValues() {
                if (_values != nullptr) {
                    _values->Release(_mark);
                }
            }

            HeldValues(const HeldValues&) = delete;
            HeldValues& operator=(const HeldValues&) = delete;

        private:
            IScriptValues* _values;
            size_t _mark;
        };

        /// The argument of the parameter @p name; null when there is none or it is `monostate`
        const ScriptValue* FindArgument(StringView name) const;
        /// The type of the parameter, field or element @p name of the open scope; null when it has none
        const TypeDesc* TypeOfKey(StringView name) const;
        /// The value @p name of the open scope that is no math value, `monostate` for none. One from a table lives as long as the `HeldValues` around it
        std::expected<ScriptValue, ScriptError> Lookup(StringView name) const;
        /// `Lookup` that reports a refusal of the binding
        ScriptValue Find(StringView name);
        /// The component @p name of the open math value
        Optional<PropertyValue> FindComponent(StringView name) const;
        [[nodiscard]] bool InMath() const {
            return !_scopes.empty() && _scopes.back().kind == ScriptScopeKind::Math;
        }

        /// Opens @p value, of the type @p declared, as the scope the next reads go to; false with an error, and nothing open
        bool Open(const TypeDesc& declared, const ScriptValue& value, Scope scope);
        /// Makes the scope on top the struct @p value is; false with an error
        bool OpenStruct(const TypeDesc& type, const ScriptValue& value);
        /// Whether every key of @p table is a field of @p info; the first that is not is an error
        bool CheckKeys(ScriptTable table, const TypeInfo& info);
        /// Whether one more table may be opened; an error when not
        bool CheckDepth();
        const FieldDesc* FindField(const TypeInfo& info, StringView name) const;
        /// Ends the scope on top and drops the values it holds
        void CloseScope();
        [[nodiscard]] String ScopePath() const;
        /// Whether a text of @p length bytes may be copied; a text of a table counts against `kMaxTableTextBytes`
        bool CountText(StringView name, size_t length);

        template <typename T>
        bool ReadNumber(StringView name, T& outValue);

        ScriptHost& _host;
        const MethodDesc& _method;
        Span<const ScriptValue> _arguments;
        IScriptValues* _values = nullptr;
        /// The open tables, and above them at most one math or single value
        FixedVector<Scope, kMaxDepth + 1> _scopes;
        size_t _depth = 0;
        size_t _elements = 0;
        size_t _textBytes = 0;
        Vector<DeserializeError> _errors;
    };

}  // namespace BECore
