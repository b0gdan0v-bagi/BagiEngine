#pragma once

#include <BECore/Reflection/ISerializer.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// The calls a CanonicalSerializer tells apart: two that carry the same name and bytes still encode differently
    CORE_ENUM(HashedCall, uint8_t, Element, Attribute, Object, Array, ArrayElement, End)

    /**
     * @brief A writer that turns the calls made on it (their order, names and values) into one stream of bytes, the same on every platform, compiler and build
     *
     * **The encoding is a stored format**: hashes of it are kept and compared across machines, so a change of it breaks every stored hash.
     * A call is its `HashedCall` (one byte) and its name as a text, then the value of a write. A text is its length as a `uint64_t` and its
     * bytes. A scalar has the width of its type, little-endian, a bool one byte; a `float` or `double` is its IEEE 754 bits, with `-0.0`
     * written as `+0.0` and every NaN as one quiet NaN. The end of a scope and the start of an array element have an empty name. The element
     * name and the count of `BeginArray` are no part of it: the count may be an upper bound, so the elements that are written are what counts.
     */
    class CanonicalSerializer : public ISerializer {
    public:
        using ISerializer::Write;
        using ISerializer::WriteAttribute;

        [[deprecated("use WriteAttribute")]] void Write(StringView name, bool value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, int8_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, uint8_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, int16_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, uint16_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, int32_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, uint32_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, int64_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, uint64_t value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, float value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, double value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, StringView value) override;
        [[deprecated("use WriteAttribute")]] void Write(StringView name, const PoolString& value) override;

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
        bool BeginArray(StringView name, StringView elementName, size_t& count) override;
        void EndArray() override;
        bool BeginArrayElement() override;
        void EndArrayElement() override;

    protected:
        /// The next bytes of the stream; the pieces it arrives in mean nothing
        virtual void AddBytes(const void* data, size_t size) = 0;

    private:
        /// The length goes first, so that a name and the text after it cannot trade characters
        void AddString(StringView text);
        void AddCall(HashedCall call, StringView name);
        template <typename T>
        void AddValue(HashedCall call, StringView name, T value);
        void AddText(HashedCall call, StringView name, StringView value);
    };

}  // namespace BECore
