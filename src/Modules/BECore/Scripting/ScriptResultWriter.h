#pragma once

#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <cstddef>

namespace BECore {

    /**
     * @brief The result of one call by name as a `ScriptValue`: the one value `CallMethod` writes under `result`
     *
     * @p type is the method's `MethodDesc::result`, which says what math value the components are of. A text is copied into
     * @p scratch, which the value then views; a `PoolString` is viewed in the pool. Nothing written (a `void` method, an empty
     * `Optional`) is `monostate`.
     */
    class ScriptResultWriter final : public ISerializer {
    public:
        ScriptResultWriter(const TypeDesc& type, String& scratch) : _type(type), _scratch(scratch) {}

        ScriptResultWriter(const ScriptResultWriter&) = delete;
        ScriptResultWriter& operator=(const ScriptResultWriter&) = delete;
        ScriptResultWriter(ScriptResultWriter&&) = delete;
        ScriptResultWriter& operator=(ScriptResultWriter&&) = delete;

        [[nodiscard]] const ScriptValue& Value() const {
            return _value;
        }

        void Write(StringView name, bool value) override {
            Store(name, value);
        }
        void Write(StringView name, int8_t value) override {
            Store(name, value);
        }
        void Write(StringView name, uint8_t value) override {
            Store(name, value);
        }
        void Write(StringView name, int16_t value) override {
            Store(name, value);
        }
        void Write(StringView name, uint16_t value) override {
            Store(name, value);
        }
        void Write(StringView name, int32_t value) override {
            Store(name, value);
        }
        void Write(StringView name, uint32_t value) override {
            Store(name, value);
        }
        void Write(StringView name, int64_t value) override {
            Store(name, value);
        }
        void Write(StringView name, uint64_t value) override {
            Store(name, value);
        }
        void Write(StringView name, float value) override {
            Store(name, value);
        }
        void Write(StringView name, double value) override {
            Store(name, value);
        }
        void Write(StringView name, StringView value) override;
        void Write(StringView name, const PoolString& value) override;

        void WriteAttribute(StringView name, bool value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, int8_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, uint8_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, int16_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, uint16_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, int32_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, uint32_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, int64_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, uint64_t value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, float value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, double value) override {
            Store(name, value);
        }
        void WriteAttribute(StringView name, StringView value) override {
            Write(name, value);
        }
        void WriteAttribute(StringView name, const PoolString& value) override {
            Write(name, value);
        }

        /// A math result, the only object a result can be
        bool BeginObject(StringView name) override;
        void EndObject() override {
            _inObject = false;
        }

        /// No result of a call by name is a list
        bool BeginArray(StringView /*name*/, StringView /*elementName*/, size_t& /*count*/) override {
            return false;
        }
        void EndArray() override {}
        bool BeginArrayElement() override {
            return false;
        }
        void EndArrayElement() override {}

    private:
        /// A bool or a number: the whole result, or a component of the open math value
        template <typename T>
        void Store(StringView name, T value);

        const TypeDesc& _type;
        String& _scratch;
        ScriptValue _value;
        bool _inObject = false;
    };

}  // namespace BECore
