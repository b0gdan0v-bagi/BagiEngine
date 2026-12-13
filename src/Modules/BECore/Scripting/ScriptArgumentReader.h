#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The arguments of one call by name, read from `ScriptValue`s: parameter `i` of the method is `arguments[i]`
     *
     * What `CallMethod` reads: a parameter by its declared name, a math value component by component. Numbers follow `ConvertLeaf`,
     * a text is a `StringView`, an enum its name, `monostate` an argument left out. More arguments than parameters are an error.
     * It borrows both and serves one call. A successful read allocates only what the parameter itself does. A `PoolString` argument
     * past @p internBudget is an error, when one is given.
     */
    class ScriptArgumentReader final : public IDeserializer {
    public:
        ScriptArgumentReader(const MethodDesc& method, Span<const ScriptValue> arguments, InternBudget* internBudget = nullptr) : _method(method), _arguments(arguments), _internBudget(internBudget) {}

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

        /// A math parameter, the only object an argument can be
        bool BeginObject(StringView name) override;
        void EndObject() override;

        /// No parameter of a call by name is a list
        bool BeginArray(StringView /*name*/, StringView /*elementName*/, size_t& /*count*/) override {
            return false;
        }
        void EndArray() override {}
        bool BeginArrayElement() override {
            return false;
        }
        void EndArrayElement() override {}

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
        void AddError(StringView path, StringView message, int32_t line) override {
            StoreError(_errors, path, message, line);
        }

    private:
        /// The argument of the parameter @p name; null when there is none or it is `monostate`
        const ScriptValue* FindArgument(StringView name) const;
        /// The number, bool or component @p name of what is open now; empty when it is not there
        Optional<PropertyValue> FindScalar(StringView name) const;
        /// An error under @p name, under the open argument's name when a math value is open
        void Fail(StringView name, StringView reason);

        template <typename T>
        bool ReadNumber(StringView name, T& outValue);

        const MethodDesc& _method;
        Span<const ScriptValue> _arguments;
        InternBudget* _internBudget = nullptr;
        /// The math argument whose components are being read, and its name
        const ScriptValue* _object = nullptr;
        StringView _objectName;
        Vector<DeserializeError> _errors;
    };

}  // namespace BECore
