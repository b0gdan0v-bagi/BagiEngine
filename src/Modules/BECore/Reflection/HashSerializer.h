#pragma once

#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/StringUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The calls a HashSerializer tells apart: two that carry the same name and bytes still hash differently
    CORE_ENUM(HashedCall, uint8_t, Element, Attribute, Object, Array, ArrayElement, End)

    /// A writer that keeps only a hash of the calls made on it (their order, names and values), so two values saved alike hash alike with nothing allocated by it
    class HashSerializer final : public ISerializer {
    public:
        [[nodiscard]] uint64_t Hash() const {
            return _hash;
        }

        using ISerializer::Write;
        using ISerializer::WriteAttribute;

        void Write(StringView name, bool value) override;
        void Write(StringView name, int8_t value) override;
        void Write(StringView name, uint8_t value) override;
        void Write(StringView name, int16_t value) override;
        void Write(StringView name, uint16_t value) override;
        void Write(StringView name, int32_t value) override;
        void Write(StringView name, uint32_t value) override;
        void Write(StringView name, int64_t value) override;
        void Write(StringView name, uint64_t value) override;
        void Write(StringView name, float value) override;
        void Write(StringView name, double value) override;
        void Write(StringView name, StringView value) override;
        void Write(StringView name, const PoolString& value) override;

        void WriteAttribute(StringView name, bool value) override;
        void WriteAttribute(StringView name, int8_t value) override;
        void WriteAttribute(StringView name, uint8_t value) override;
        void WriteAttribute(StringView name, int16_t value) override;
        void WriteAttribute(StringView name, uint16_t value) override;
        void WriteAttribute(StringView name, int32_t value) override;
        void WriteAttribute(StringView name, uint32_t value) override;
        void WriteAttribute(StringView name, int64_t value) override;
        void WriteAttribute(StringView name, uint64_t value) override;
        void WriteAttribute(StringView name, float value) override;
        void WriteAttribute(StringView name, double value) override;
        void WriteAttribute(StringView name, StringView value) override;
        void WriteAttribute(StringView name, const PoolString& value) override;

        bool BeginObject(StringView name) override;
        void EndObject() override;
        /// @p count may be an upper bound, so the elements that are written are what counts
        bool BeginArray(StringView name, StringView elementName, size_t& count) override;
        void EndArray() override;
        bool BeginArrayElement() override;
        void EndArrayElement() override;

    private:
        void AddBytes(const void* data, size_t size);
        /// The length goes first, so that a name and the text after it cannot trade characters
        void AddString(StringView text);
        void AddCall(HashedCall call, StringView name);
        template <typename T>
        void AddValue(HashedCall call, StringView name, T value);
        void AddText(HashedCall call, StringView name, StringView value);

        uint64_t _hash = StringUtils::hashOffset;
    };

    /// Whether a value of this type is, or holds at any depth, a pointer to an object
    [[nodiscard]] bool HoldsObjectPointer(const TypeDesc& desc);

}  // namespace BECore
