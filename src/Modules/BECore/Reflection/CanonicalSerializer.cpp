#include "CanonicalSerializer.h"

#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        static_assert(std::endian::native == std::endian::little, "The canonical encoding is little-endian and is made with plain copies of the scalars");
        static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559, "The canonical encoding stores floats as IEEE 754 bit patterns");

        // Fixed here, because the NaN a CPU or a library makes differs in its sign and payload
        constexpr uint32_t kQuietNan32 = 0x7fc00000u;
        constexpr uint64_t kQuietNan64 = 0x7ff8000000000000ull;

        uint32_t CanonicalBits(float value) {
            if (std::isnan(value)) {
                return kQuietNan32;
            }
            // -0.0 equals 0.0, so both zeros leave as +0.0
            return std::bit_cast<uint32_t>(value == 0.0f ? 0.0f : value);
        }

        uint64_t CanonicalBits(double value) {
            if (std::isnan(value)) {
                return kQuietNan64;
            }
            return std::bit_cast<uint64_t>(value == 0.0 ? 0.0 : value);
        }

    }  // namespace

    template <typename T>
    void CanonicalSerializer::AddValue(HashedCall call, StringView name, T value) {
        AddCall(call, name);
        AddBytes(&value, sizeof(value));
    }

    void CanonicalSerializer::Write(StringView name, bool value) {
        AddValue(HashedCall::Element, name, static_cast<uint8_t>(value ? 1 : 0));
    }

    void CanonicalSerializer::Write(StringView name, int8_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, uint8_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, int16_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, uint16_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, int32_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, uint32_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, int64_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, uint64_t value) {
        AddValue(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, float value) {
        AddValue(HashedCall::Element, name, CanonicalBits(value));
    }

    void CanonicalSerializer::Write(StringView name, double value) {
        AddValue(HashedCall::Element, name, CanonicalBits(value));
    }

    void CanonicalSerializer::Write(StringView name, StringView value) {
        AddText(HashedCall::Element, name, value);
    }

    void CanonicalSerializer::Write(StringView name, const PoolString& value) {
        AddText(HashedCall::Element, name, value.ToStringView());
    }

    void CanonicalSerializer::WriteAttribute(StringView name, bool value) {
        AddValue(HashedCall::Attribute, name, static_cast<uint8_t>(value ? 1 : 0));
    }

    void CanonicalSerializer::WriteAttribute(StringView name, int8_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, uint8_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, int16_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, uint16_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, int32_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, uint32_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, int64_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, uint64_t value) {
        AddValue(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, float value) {
        AddValue(HashedCall::Attribute, name, CanonicalBits(value));
    }

    void CanonicalSerializer::WriteAttribute(StringView name, double value) {
        AddValue(HashedCall::Attribute, name, CanonicalBits(value));
    }

    void CanonicalSerializer::WriteAttribute(StringView name, StringView value) {
        AddText(HashedCall::Attribute, name, value);
    }

    void CanonicalSerializer::WriteAttribute(StringView name, const PoolString& value) {
        AddText(HashedCall::Attribute, name, value.ToStringView());
    }

    bool CanonicalSerializer::BeginObject(StringView name) {
        AddCall(HashedCall::Object, name);
        return true;
    }

    void CanonicalSerializer::EndObject() {
        AddCall(HashedCall::End, {});
    }

    bool CanonicalSerializer::BeginArray(StringView name, StringView /*elementName*/, size_t& /*count*/) {
        AddCall(HashedCall::Array, name);
        return true;
    }

    void CanonicalSerializer::EndArray() {
        AddCall(HashedCall::End, {});
    }

    bool CanonicalSerializer::BeginArrayElement() {
        AddCall(HashedCall::ArrayElement, {});
        return true;
    }

    void CanonicalSerializer::EndArrayElement() {
        AddCall(HashedCall::End, {});
    }

    void CanonicalSerializer::AddString(StringView text) {
        // Not size_t: that is 4 bytes on a 32-bit target
        const uint64_t size = text.size();
        AddBytes(&size, sizeof(size));
        AddBytes(text.data(), text.size());
    }

    void CanonicalSerializer::AddCall(HashedCall call, StringView name) {
        AddBytes(&call, sizeof(call));
        AddString(name);
    }

    void CanonicalSerializer::AddText(HashedCall call, StringView name, StringView value) {
        AddCall(call, name);
        AddString(value);
    }

}  // namespace BECore
