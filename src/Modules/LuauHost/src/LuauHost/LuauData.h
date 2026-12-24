#pragma once

#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class IDeserializer;
    class ISerializer;

    /// How deep tables may nest, the outermost one counting as the first
    inline constexpr size_t kMaxLuauDataDepth = 16;
    /// The entries of all tables of one value together
    inline constexpr size_t kMaxLuauDataEntries = 4096;
    /// The bytes of all texts of one value together, keys included
    inline constexpr size_t kMaxLuauDataTextBytes = size_t{64} * 1024;

    /// `Float3` is a `vector` of a script
    CORE_ENUM(LuauDataKind, uint8_t, Boolean, Number, Text, Float3, Table)

    struct LuauDataEntry;

    /**
     * @brief A value of a script without its VM: what `LuauVm::ReadData` takes of it and `LuauVm::MakeData` makes again
     *
     * A number is finite and a text holds no zero byte. A table is its raw entries, by integer keys and then by texts; it has no metatable.
     * A table held twice in one value is two tables here.
     */
    struct LuauData {
        LuauDataKind kind = LuauDataKind::Boolean;
        bool boolean = false;
        double number = 0.0;
        String text;
        Vec3 vector;
        Vector<LuauDataEntry> entries;
    };

    /// One entry of a table: its key is the text `name` when there is one, else the integer `index`
    struct LuauDataEntry {
        Optional<String> name;
        int64_t index = 0;
        LuauData value;
    };

    /// Puts the entries of a table in the order LuauData keeps them in, which is the same whatever order a VM gave them in
    void SortLuauDataEntries(Vector<LuauDataEntry>& entries);

    /// Writes @p data as the object @p name
    void WriteLuauData(ISerializer& serializer, StringView name, const LuauData& data);

    /**
     * @brief Reads what WriteLuauData() wrote into @p data
     *
     * The text is untrusted. False for an object that is not there or not such a value: a kind, a number or a key that does not read, a key
     * twice, or more than the limits above allow.
     */
    [[nodiscard]] bool ReadLuauData(IDeserializer& deserializer, StringView name, LuauData& data);

}  // namespace BECore
