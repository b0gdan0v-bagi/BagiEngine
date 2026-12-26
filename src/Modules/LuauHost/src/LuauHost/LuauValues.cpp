#include "LuauValues.h"

#include <cmath>
#include <lua.h>
#include <lualib.h>

namespace BECore {

    namespace {

        /// The largest integer up to which every integer is a number of a script
        constexpr int64_t kMaxExactInteger = int64_t{1} << 53;
        /// The stack slots a read of one value out of a table takes, the reads of a math value from its table among them
        constexpr int kReadSlots = 4;

        std::unexpected<LeafRefusal> Refuse(PropertyErrorCode code, String reason) {
            return std::unexpected(LeafRefusal{code, std::move(reason)});
        }

        std::unexpected<ScriptError> RefuseTable(String message) {
            return std::unexpected(ScriptError{ScriptStatus::bad_arguments, std::move(message)});
        }

        /// A whole number that is exact is an integer, so that an integer field takes it
        template <typename TValue>
        TValue FromNumber(double number) {
            if (std::trunc(number) == number && std::fabs(number) <= static_cast<double>(kMaxExactInteger)) {
                return TValue(std::in_place_type<int64_t>, static_cast<int64_t>(number));
            }
            return TValue(std::in_place_type<double>, number);
        }

        /// Fills a math value from the fields of the table at `_index`, under the names the value reads itself by
        class TableReader {
        public:
            TableReader(lua_State* state, int index) : _state(state), _index(index) {}

            template <typename T>
            void ReadAttribute(StringView name, T& component) {
                if (_refusal) {
                    return;
                }
                lua_pushlstring(_state, name.data(), name.size());
                lua_rawget(_state, _index);
                if (lua_type(_state, -1) != LUA_TNUMBER) {
                    _refusal = LeafRefusal{PropertyErrorCode::type_mismatch, Format("the table takes a number '{}'", name)};
                } else if (auto converted = ConvertLeaf<T>(FromNumber<PropertyValue>(lua_tonumber(_state, -1)), name)) {
                    component = *converted;
                } else {
                    _refusal = std::move(converted.error());
                }
                lua_pop(_state, 1);
            }

            [[nodiscard]] Optional<LeafRefusal>& Refusal() {
                return _refusal;
            }

        private:
            lua_State* _state;
            int _index;
            Optional<LeafRefusal> _refusal;
        };

        /// Sets the fields of the table on top of the stack to what a math value writes of itself
        class TableWriter {
        public:
            explicit TableWriter(lua_State* state) : _state(state) {}

            template <typename T>
            void WriteAttribute(StringView name, T component) {
                lua_pushlstring(_state, name.data(), name.size());
                lua_pushnumber(_state, static_cast<double>(component));
                lua_rawset(_state, -3);
            }

        private:
            lua_State* _state;
        };

        template <typename T>
        std::expected<ScriptValue, LeafRefusal> ReadTable(lua_State* state, int index) {
            T value{};
            TableReader reader(state, index);
            value.Deserialize(reader);
            if (reader.Refusal()) {
                return std::unexpected(std::move(*reader.Refusal()));
            }
            return ScriptValue(std::in_place_type<T>, value);
        }

        std::expected<ScriptValue, LeafRefusal> ReadTableAs(lua_State* state, int index, Optional<MathType> target) {
            if (!target) {
                return Refuse(PropertyErrorCode::type_mismatch, "a table is no value here");
            }
            switch (*target) {
                case MathType::Vec4:
                    return ReadTable<Vec4>(state, index);
                case MathType::Quat:
                    return ReadTable<Quat>(state, index);
                case MathType::Rect:
                    return ReadTable<Rect>(state, index);
                case MathType::Color:
                    return ReadTable<Color>(state, index);
                case MathType::Vec2d:
                    return ReadTable<Vec2d>(state, index);
                case MathType::Vec3d:
                    return ReadTable<Vec3d>(state, index);
                case MathType::Vec4d:
                    return ReadTable<Vec4d>(state, index);
                case MathType::Quatd:
                    return ReadTable<Quatd>(state, index);
                case MathType::Vec2:
                case MathType::Vec3:
                case MathType::IVec2:
                    break;
            }
            return Refuse(PropertyErrorCode::type_mismatch, Format("a {} is a vector, not a table", EnumUtils<MathType>::ToString(*target)));
        }

        std::expected<ScriptValue, LeafRefusal> ReadVector(const float* vector, MathType target) {
            if (target == MathType::Vec2 || target == MathType::IVec2) {
                if (vector[2] != 0.0f) {
                    return Refuse(PropertyErrorCode::type_mismatch, Format("a {} takes a vector whose z is 0", EnumUtils<MathType>::ToString(target)));
                }
                if (target == MathType::Vec2) {
                    return ScriptValue(Vec2{vector[0], vector[1]});
                }
                IVec2 cell;
                const auto x = ConvertLeaf<int32_t>(FromNumber<PropertyValue>(vector[0]), "IVec2");
                const auto y = ConvertLeaf<int32_t>(FromNumber<PropertyValue>(vector[1]), "IVec2");
                if (!x || !y) {
                    return std::unexpected(!x ? x.error() : y.error());
                }
                cell.x = *x;
                cell.y = *y;
                return ScriptValue(cell);
            }
            if (target == MathType::Vec2d || target == MathType::Vec3d || target == MathType::Vec4d || target == MathType::Quatd) {
                return Refuse(PropertyErrorCode::type_mismatch, Format("a {} takes a table: a vector holds floats", EnumUtils<MathType>::ToString(target)));
            }
            // Also for a target that is no vector: the host refuses a math value of another type
            return ScriptValue(Vec3{vector[0], vector[1], vector[2]});
        }

        template <typename T>
        Optional<LeafRefusal> PushInteger(lua_State* state, T value) {
            const bool exact = std::cmp_less_equal(value, kMaxExactInteger) && std::cmp_greater_equal(value, -kMaxExactInteger);
            if (!exact) {
                return LeafRefusal{PropertyErrorCode::out_of_range, Format("{} has no exact number in a script", value)};
            }
            lua_pushnumber(state, static_cast<double>(value));
            return std::nullopt;
        }

        void PushVector(lua_State* state, float x, float y, float z) {
            lua_pushvector(state, x, y, z);
        }

        /// A `vector` holds floats, which do not hold every int32
        Optional<LeafRefusal> PushCell(lua_State* state, const IVec2& cell) {
            const auto x = static_cast<float>(cell.x);
            const auto y = static_cast<float>(cell.y);
            if (static_cast<int64_t>(x) != cell.x || static_cast<int64_t>(y) != cell.y) {
                return LeafRefusal{PropertyErrorCode::out_of_range, Format("({}, {}) has no exact vector in a script", cell.x, cell.y)};
            }
            PushVector(state, x, y, 0.0f);
            return std::nullopt;
        }

    }  // namespace

    std::expected<ScriptValue, LeafRefusal> ReadLuauValue(lua_State* state, int index, Optional<MathType> target) {
        const int type = lua_type(state, index);
        switch (type) {
            case LUA_TNONE:
            case LUA_TNIL:
                return ScriptValue{};
            case LUA_TBOOLEAN:
                return ScriptValue(std::in_place_type<bool>, lua_toboolean(state, index) != 0);
            case LUA_TNUMBER:
                return FromNumber<ScriptValue>(lua_tonumber(state, index));
            case LUA_TSTRING: {
                size_t size = 0;
                const char* text = lua_tolstring(state, index, &size);
                return ScriptValue(std::in_place_type<StringView>, text, size);
            }
            case LUA_TVECTOR:
                return ReadVector(lua_tovector(state, index), target.value_or(MathType::Vec3));
            case LUA_TTABLE:
                return ReadTableAs(state, lua_absindex(state, index), target);
            case LUA_TUSERDATA:
                if (const ScriptHandle* handle = ToLuauObject(state, index)) {
                    return ScriptValue(*handle);
                }
                if (const auto* node = static_cast<const uint64_t*>(lua_touserdatatagged(state, index, kLuauNodeTag))) {
                    return ScriptValue(NodeId{*node});
                }
                break;
            default:
                break;
        }
        return Refuse(PropertyErrorCode::type_mismatch, Format("a {} is no value", lua_typename(state, type)));
    }

    std::expected<ScriptValue, LeafRefusal> ReadLuauWriteValue(lua_State* state, int index, Optional<MathType> target) {
        // A node is an argument of a call only: no property is written one
        if (lua_touserdatatagged(state, index, kLuauNodeTag) != nullptr) {
            return Refuse(PropertyErrorCode::type_mismatch, "a node is no value to write");
        }
        if (target || lua_type(state, index) != LUA_TTABLE) {
            return ReadLuauValue(state, index, target);
        }
        const int table = lua_absindex(state, index);
        lua_pushliteral(state, "token");
        lua_rawget(state, table);
        const int tokenType = lua_type(state, -1);
        if (tokenType != LUA_TNIL) {
            size_t size = 0;
            // The text stays alive in the table, which outlives the write
            const char* text = tokenType == LUA_TSTRING ? lua_tolstring(state, -1, &size) : nullptr;
            lua_pop(state, 1);
            if (size == 0) {
                return Refuse(PropertyErrorCode::type_mismatch, "the 'token' of a colour is the name of a theme token");
            }
            return ScriptValue(ScriptColor{Color{}, StringView(text, size)});
        }
        lua_pop(state, 1);

        lua_pushliteral(state, "r");
        lua_rawget(state, table);
        const bool channels = !lua_isnil(state, -1);
        lua_pop(state, 1);
        if (!channels) {
            return ReadLuauValue(state, table, target);
        }
        Color color;
        TableReader reader(state, table);
        color.Deserialize(reader);
        if (reader.Refusal()) {
            return std::unexpected(std::move(*reader.Refusal()));
        }
        return ScriptValue(ScriptColor{color, {}});
    }

    std::expected<ScriptValue, ScriptError> LuauScriptValues::Field(ScriptTable table, StringView name, Optional<MathType> math) {
        if (lua_checkstack(_state, kReadSlots) == 0) {
            return RefuseTable("the tables of the call need more stack than the VM has");
        }
        lua_pushlstring(_state, name.data(), name.size());
        lua_rawget(_state, static_cast<int>(table.id));
        return Take(math);
    }

    std::expected<size_t, ScriptError> LuauScriptValues::Size(ScriptTable table) {
        if (lua_checkstack(_state, kReadSlots) == 0) {
            return RefuseTable("the tables of the call need more stack than the VM has");
        }
        // `#t` stops at any border and says nothing of the other keys, so every key is looked at
        size_t count = 0;
        double last = 0.0;
        lua_pushnil(_state);
        while (lua_next(_state, static_cast<int>(table.id)) != 0) {
            lua_pop(_state, 1);
            const double key = lua_type(_state, -1) == LUA_TNUMBER ? lua_tonumber(_state, -1) : 0.0;
            if (key < 1.0 || std::trunc(key) != key) {
                lua_pop(_state, 1);
                return RefuseTable("the table is no list: it has a key that is no position");
            }
            last = std::max(last, key);
            ++count;
        }
        if (last != static_cast<double>(count)) {
            return RefuseTable("the table is no list: it has a hole");
        }
        return count;
    }

    std::expected<ScriptValue, ScriptError> LuauScriptValues::Element(ScriptTable table, size_t index, Optional<MathType> math) {
        if (lua_checkstack(_state, kReadSlots) == 0) {
            return RefuseTable("the tables of the call need more stack than the VM has");
        }
        lua_rawgeti(_state, static_cast<int>(table.id), static_cast<int>(index) + 1);
        return Take(math);
    }

    std::expected<void, ScriptError> LuauScriptValues::Keys(ScriptTable table, FunctionRef<bool(StringView)> visitor) {
        if (lua_checkstack(_state, kReadSlots) == 0) {
            return RefuseTable("the tables of the call need more stack than the VM has");
        }
        lua_pushnil(_state);
        while (lua_next(_state, static_cast<int>(table.id)) != 0) {
            lua_pop(_state, 1);
            // Not converted: lua_next() goes on from the key as it is
            if (lua_type(_state, -1) != LUA_TSTRING) {
                const char* const type = lua_typename(_state, lua_type(_state, -1));
                lua_pop(_state, 1);
                return RefuseTable(Format("a key of the table is a {}, not the name of a field", type));
            }
            size_t size = 0;
            const char* const key = lua_tolstring(_state, -1, &size);
            if (!visitor(StringView(key, size))) {
                lua_pop(_state, 1);
                break;
            }
        }
        return {};
    }

    size_t LuauScriptValues::Mark() {
        return static_cast<size_t>(lua_gettop(_state));
    }

    void LuauScriptValues::Release(size_t mark) {
        lua_settop(_state, static_cast<int>(mark));
    }

    std::expected<ScriptValue, ScriptError> LuauScriptValues::Take(Optional<MathType> math) {
        const int type = lua_type(_state, -1);
        if (type == LUA_TTABLE && !math) {
            return ScriptValue(ScriptTable{static_cast<uint32_t>(lua_gettop(_state))});
        }
        auto value = ReadLuauValue(_state, -1, math);
        if (!value) {
            lua_pop(_state, 1);
            return RefuseTable(std::move(value.error().reason));
        }
        if (type != LUA_TSTRING) {
            lua_pop(_state, 1);
        }
        return std::move(*value);
    }

    Optional<LeafRefusal> PushLuauValue(lua_State* state, const ScriptValue& value) {
        return std::visit(
            [state](const auto& held) -> Optional<LeafRefusal> {
                using T = std::remove_cvref_t<decltype(held)>;
                if constexpr (std::is_same_v<T, std::monostate> || std::is_same_v<T, ScriptHandle> || std::is_same_v<T, NodeId> || std::is_same_v<T, ScriptTable>) {
                    lua_pushnil(state);
                } else if constexpr (std::is_same_v<T, bool>) {
                    lua_pushboolean(state, held ? 1 : 0);
                } else if constexpr (std::is_same_v<T, int64_t> || std::is_same_v<T, uint64_t>) {
                    return PushInteger(state, held);
                } else if constexpr (std::is_same_v<T, double>) {
                    lua_pushnumber(state, held);
                } else if constexpr (std::is_same_v<T, StringView>) {
                    lua_pushlstring(state, held.data(), held.size());
                } else if constexpr (std::is_same_v<T, Vec2>) {
                    PushVector(state, held.x, held.y, 0.0f);
                } else if constexpr (std::is_same_v<T, Vec3>) {
                    PushVector(state, held.x, held.y, held.z);
                } else if constexpr (std::is_same_v<T, IVec2>) {
                    return PushCell(state, held);
                } else if constexpr (std::is_same_v<T, ScriptColor>) {
                    lua_createtable(state, 0, 5);
                    TableWriter writer(state);
                    held.color.Serialize(writer);
                    if (!held.token.empty()) {
                        lua_pushlstring(state, held.token.data(), held.token.size());
                        lua_setfield(state, -2, "token");
                    }
                } else {
                    lua_createtable(state, 0, 4);
                    TableWriter writer(state);
                    held.Serialize(writer);
                }
                return std::nullopt;
            },
            value);
    }

    const ScriptHandle* ToLuauObject(lua_State* state, int index) {
        return static_cast<const ScriptHandle*>(lua_touserdatatagged(state, index, kLuauObjectTag));
    }

}  // namespace BECore
