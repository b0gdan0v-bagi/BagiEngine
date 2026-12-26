#pragma once

#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>

namespace BECore::Fuzz::ScriptCallInput {

    // =============================================================================
    // FuzzScriptCall: a stream of operations on a script host, each `[op][arguments]`. The arguments are a name (a byte that picks it from the table below, or, from
    // kLiteralFrom on, `[length][bytes]`), a handle (a byte that picks one of those obtained so far, or, from kForgedFrom on, `[slot][generation]`), a value
    // (`[kind: the index in ScriptValue][payload]`, numbers and math values as their raw bytes, so NaN and huge integers appear) or a plain byte. A stream that ends early
    // reads zeros. A `ScriptTable` value names a table that a `Table` operation made (its number modulo how many there are), so a table may hold itself. The target reads
    // and the seed maker writes with the two classes below, so they cannot drift apart.
    // =============================================================================

    /// What an operation does and what follows it. The value is the place in the list, which the seeds on disk depend on
    CORE_ENUM(Op, uint8_t,
              Root,             // name
              Attach,           // object
              Follow,           // object
              Child,            // handle, name
              TypeOf,           // handle
              ResolveProperty,  // handle (its type), name
              Get,              // handle, name
              GetById,          // handle, id
              Set,              // handle, name, value
              SetById,          // handle, id, value
              Call,             // handle, name, count, values
              Detach,           // handle
              Gone,             // followed: the object of a followed handle dies or comes back
              DetachOnWrite,    // followed: the next write tells the object, which ends its handle
              Table)            // count, (name, value) per entry: the next table of the values of a call

    /// The objects of the target, in the order an `object` byte picks them
    CORE_ENUM(Object, uint8_t, Probe, Calls, Script)

    inline constexpr size_t kMaxOperations = 64;
    /// The arguments of a call: what `ProbeCalls::Scalars` takes and one too many
    inline constexpr size_t kMaxArguments = 9;
    inline constexpr size_t kMaxTables = 32;
    inline constexpr size_t kMaxTableEntries = 8;
    inline constexpr uint8_t kLiteralFrom = 0xC0;
    inline constexpr uint8_t kForgedFrom = 0xF0;

    /// Roots, paths, method names and texts a script could give. The seeds on disk hold places in the list: add at the end only
    inline constexpr StringView kNames[] = {
        "probe",
        "calls",
        "math",
        "",
        "flag",
        "i8",
        "u8",
        "i16",
        "u16",
        "i32",
        "u32",
        "i64",
        "u64",
        "f32",
        "f64",
        "text",
        "name",
        "mode",
        "leaf",
        "leaf.id",
        "leaf.weight",
        "leaf.label",
        "leaves",
        "leaves[0]",
        "leaves[1].label",
        "leaves[9].id",
        "numbers",
        "numbers[0]",
        "words[1]",
        "tree",
        "tree.id",
        "tree.children[0].id",
        "planar",
        "planar.x",
        "spot",
        "spot.z",
        "weights",
        "cell",
        "cell.y",
        "turn",
        "area",
        "tint",
        "tint.r",
        "y",
        "ratio",
        "bounded",
        "bounded.x",
        "serial",
        "secret",
        "frozen",
        "frozen.id",
        "concealed",
        "concealed.label",
        "calls",
        "last",
        "Scalars",
        "Echo",
        "Total",
        "Leaf",
        "Maybe",
        "Leaves",
        "Touch",
        "Self",
        "Planar",
        "Sum",
        "Weights",
        "Cell",
        "Area",
        "Tint",
        "Name",
        "Count",
        "On",
        "Off",
        "Auto",
        "a text",
        "nope",
        "leaf..id",
        "leaves[-1]",
        "[0]",
        "leaf.",
        "tree.children[0]",
        "precise",
        "precise.z",
        "SumPrecise",
        "Follow",
        "Collect",
        "weight",
        "children",
    };
    inline constexpr size_t kNameCount = std::size(kNames);
    static_assert(kNameCount <= kLiteralFrom);

    /// Reads the fields of an input. A text it gives views the input or the table
    class Reader {
    public:
        Reader(const uint8_t* data, size_t size) : _data(data), _size(size) {}

        [[nodiscard]] bool Done() const {
            return _position >= _size;
        }

        uint8_t Byte() {
            const uint8_t byte = _position < _size ? _data[_position] : uint8_t{0};
            ++_position;
            return byte;
        }

        StringView Name() {
            const uint8_t selector = Byte();
            if (selector < kLiteralFrom) {
                return kNames[selector % kNameCount];
            }
            const size_t length = Byte();
            const size_t left = _position < _size ? _size - _position : 0;
            const size_t taken = std::min(length, left);
            const StringView text = taken == 0 ? StringView() : StringView(reinterpret_cast<const char*>(_data) + _position, taken);
            _position += taken;
            return text;
        }

        ScriptHandle Handle(Span<const ScriptHandle> known) {
            const uint8_t selector = Byte();
            if (selector >= kForgedFrom) {
                const uint32_t slot = Byte();
                const uint32_t generation = Byte();
                return ScriptHandle{slot, generation};
            }
            return known.empty() ? ScriptHandle{} : known[selector % known.size()];
        }

        ScriptValue Value(Span<const ScriptHandle> known) {
            switch (Byte() % std::variant_size_v<ScriptValue>) {
                case 1:
                    return ScriptValue((Byte() & 1) != 0);
                case 2:
                    return ScriptValue(Raw<int64_t>());
                case 3:
                    return ScriptValue(Raw<uint64_t>());
                case 4:
                    return ScriptValue(Raw<double>());
                case 5:
                    return ScriptValue(Name());
                case 6:
                    return ScriptValue(Raw<Vec2>());
                case 7:
                    return ScriptValue(Raw<Vec3>());
                case 8:
                    return ScriptValue(Raw<Vec4>());
                case 9:
                    return ScriptValue(Raw<IVec2>());
                case 10:
                    return ScriptValue(Raw<Quat>());
                case 11:
                    return ScriptValue(Raw<Rect>());
                case 12:
                    return ScriptValue(Raw<Color>());
                case 13:
                    return ScriptValue(Handle(known));
                case 14:
                    return ScriptValue(Raw<Vec2d>());
                case 15:
                    return ScriptValue(Raw<Vec3d>());
                case 16:
                    return ScriptValue(Raw<Vec4d>());
                case 17:
                    return ScriptValue(Raw<Quatd>());
                case 18: {
                    const Color color = Raw<Color>();
                    return ScriptValue(ScriptColor{color, Name()});
                }
                case 19:
                    return ScriptValue(NodeId{Raw<uint64_t>()});
                case 20:
                    return ScriptValue(ScriptTable{Raw<uint32_t>()});
                default:
                    return ScriptValue();
            }
        }

    private:
        template <typename T>
        T Raw() {
            static_assert(std::is_trivially_copyable_v<T>);
            uint8_t bytes[sizeof(T)];
            for (uint8_t& byte : bytes) {
                byte = Byte();
            }
            T value;
            std::memcpy(static_cast<void*>(&value), bytes, sizeof(T));
            return value;
        }

        const uint8_t* _data;
        size_t _size;
        size_t _position = 0;
    };

    /// Writes the fields in the form the Reader reads
    class Writer {
    public:
        Vector<uint8_t> bytes;

        Writer& Byte(uint8_t byte) {
            bytes.push_back(byte);
            return *this;
        }

        Writer& Begin(Op op) {
            return Byte(static_cast<uint8_t>(op));
        }

        Writer& Name(StringView name) {
            for (size_t i = 0; i < kNameCount; ++i) {
                if (kNames[i] == name) {
                    return Byte(static_cast<uint8_t>(i));
                }
            }
            Byte(kLiteralFrom).Byte(static_cast<uint8_t>(name.size()));
            bytes.insert(bytes.end(), name.begin(), name.end());
            return *this;
        }

        /// The @p index -th handle obtained
        Writer& Handle(uint8_t index) {
            return Byte(index);
        }

        /// A value of any kind but a text and a handle, which `Text` and `HandleValue` write
        template <typename T>
        Writer& Value(const T& value) {
            Byte(static_cast<uint8_t>(ScriptValue(value).index()));
            if constexpr (std::is_same_v<T, bool>) {
                Byte(value ? 1 : 0);
            } else if constexpr (!std::is_same_v<T, std::monostate>) {
                static_assert(std::is_trivially_copyable_v<T>);
                const auto* begin = reinterpret_cast<const uint8_t*>(&value);
                bytes.insert(bytes.end(), begin, begin + sizeof(T));
            }
            return *this;
        }

        Writer& Text(StringView text) {
            Byte(static_cast<uint8_t>(ScriptValue(StringView()).index()));
            return Name(text);
        }

        Writer& HandleValue(uint8_t index) {
            Byte(static_cast<uint8_t>(ScriptValue(ScriptHandle{}).index()));
            return Handle(index);
        }
    };

}  // namespace BECore::Fuzz::ScriptCallInput
