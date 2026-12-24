// The two conversions of `LuauVm` between a value of a script and `LuauData`

#include <BECore/Reflection/MethodCall.h>
#include <LuauHost/LuauVm.h>
#include <cmath>
#include <lua.h>
#include <lualib.h>

namespace BECore {

    namespace {

        /// The largest whole number up to which a script's number names every integer
        constexpr double kMaxExactInteger = 9007199254740992.0;
        /// The stack slots a table takes while it is walked or filled
        constexpr int kTableSlots = 4;

        /// Takes the value on top of a stack as data; reads raw, so no metamethod runs, and interns nothing
        class DataReader {
        public:
            DataReader(lua_State* state, LuauDataRead& read, StringView root) : _state(state), _read(read), _path(root.data(), root.size()) {}

            /// False for a value that is left out, which is then among the losses
            bool Read(LuauData& data) {
                switch (lua_type(_state, -1)) {
                    case LUA_TBOOLEAN:
                        data.kind = LuauDataKind::Boolean;
                        data.boolean = lua_toboolean(_state, -1) != 0;
                        return true;
                    case LUA_TNUMBER:
                        data.kind = LuauDataKind::Number;
                        data.number = lua_tonumber(_state, -1);
                        return std::isfinite(data.number) || Lose("a number that is not finite");
                    case LUA_TSTRING:
                        data.kind = LuauDataKind::Text;
                        return TakeText(data.text);
                    case LUA_TVECTOR: {
                        const float* const vector = lua_tovector(_state, -1);
                        data.kind = LuauDataKind::Float3;
                        data.vector = Vec3{vector[0], vector[1], vector[2]};
                        return (std::isfinite(vector[0]) && std::isfinite(vector[1]) && std::isfinite(vector[2])) || Lose("a vector that is not finite");
                    }
                    case LUA_TTABLE:
                        data.kind = LuauDataKind::Table;
                        return ReadTable(data);
                    default:
                        return Lose(Format("a {}", lua_typename(_state, lua_type(_state, -1))));
                }
            }

            /// The last row says how many more there were
            void Finish() {
                if (_dropped > 0) {
                    _read.losses.push_back(Format("and {} more", _dropped));
                }
            }

        private:
            bool Lose(StringView why) {
                if (_read.losses.size() < kMaxLuauDataLosses) {
                    _read.losses.push_back(Format("{}: {}", StringView(_path.data(), _path.size()), why));
                } else {
                    ++_dropped;
                }
                return false;
            }

            /// The text in the slot on top, which is a string
            bool TakeText(String& text) {
                size_t size = 0;
                const char* const bytes = lua_tolstring(_state, -1, &size);
                if (StringView(bytes, size).find('\0') != StringView::npos) {
                    return Lose("a text with a zero byte");
                }
                if (size > _textBytes) {
                    return Lose("a text over what a dump holds");
                }
                _textBytes -= size;
                text.assign(bytes, size);
                return true;
            }

            /// Appends the key in the slot -2 to the path and gives it to @p entry; false for a key that no entry can have
            bool ReadKey(LuauDataEntry& entry) {
                if (lua_type(_state, -2) == LUA_TSTRING) {
                    size_t size = 0;
                    const char* const bytes = lua_tolstring(_state, -2, &size);
                    const StringView key(bytes, size);
                    _path += '.';
                    _path += ShownName(key);
                    if (key.find('\0') != StringView::npos) {
                        return Lose("a key with a zero byte");
                    }
                    if (size > _textBytes) {
                        return Lose("a key over what a dump holds");
                    }
                    _textBytes -= size;
                    entry.name = String(bytes, size);
                    return true;
                }
                if (lua_type(_state, -2) != LUA_TNUMBER) {
                    _path += "[?]";
                    return Lose(Format("a key that is a {}", lua_typename(_state, lua_type(_state, -2))));
                }
                const double number = lua_tonumber(_state, -2);
                _path += Format("[{}]", number);
                if (number != std::floor(number) || std::abs(number) > kMaxExactInteger) {
                    return Lose("a key that is no whole number");
                }
                entry.index = static_cast<int64_t>(number);
                return true;
            }

            bool ReadTable(LuauData& data) {
                const void* const table = lua_topointer(_state, -1);
                if (eastl::find(_open.begin(), _open.end(), table) != _open.end()) {
                    return Lose("a table that holds itself");
                }
                if (_open.size() >= kMaxLuauDataDepth || lua_checkstack(_state, kTableSlots) == 0) {
                    return Lose("a table nested too deep");
                }
                _open.push_back(table);
                const int at = lua_gettop(_state);
                lua_pushnil(_state);
                while (lua_next(_state, at) != 0) {
                    if (_entries == 0) {
                        Lose("more entries than a dump holds");
                        lua_pop(_state, 2);
                        break;
                    }
                    const size_t length = _path.size();
                    LuauDataEntry entry;
                    if (ReadKey(entry)) {
                        // Taken before the value, whose tables spend the same count
                        --_entries;
                        if (Read(entry.value)) {
                            data.entries.push_back(std::move(entry));
                        } else {
                            ++_entries;
                        }
                    }
                    _path.resize(length);
                    lua_pop(_state, 1);
                }
                _open.pop_back();
                SortLuauDataEntries(data.entries);
                return true;
            }

            lua_State* _state;
            LuauDataRead& _read;
            String _path;
            /// The tables being walked, outermost first
            Vector<const void*> _open;
            size_t _entries = kMaxLuauDataEntries;
            size_t _textBytes = kMaxLuauDataTextBytes;
            size_t _dropped = 0;
        };

        /// Pushes the value of @p data; false, with nothing pushed, when the stack has no room for it
        bool PushData(lua_State* state, const LuauData& data) {
            if (lua_checkstack(state, kTableSlots) == 0) {
                return false;
            }
            switch (data.kind) {
                case LuauDataKind::Boolean:
                    lua_pushboolean(state, data.boolean ? 1 : 0);
                    break;
                case LuauDataKind::Number:
                    lua_pushnumber(state, data.number);
                    break;
                case LuauDataKind::Text:
                    lua_pushlstring(state, data.text.data(), data.text.size());
                    break;
                case LuauDataKind::Float3:
                    lua_pushvector(state, data.vector.x, data.vector.y, data.vector.z);
                    break;
                case LuauDataKind::Table: {
                    // The keys 1, 2, 3 and so on go into the array part, as they were in a list
                    int list = 0;
                    for (const LuauDataEntry& entry : data.entries) {
                        list += !entry.name && entry.index == list + 1 ? 1 : 0;
                    }
                    lua_createtable(state, list, static_cast<int>(data.entries.size()) - list);
                    for (const LuauDataEntry& entry : data.entries) {
                        if (entry.name) {
                            lua_pushlstring(state, entry.name->data(), entry.name->size());
                        } else {
                            lua_pushnumber(state, static_cast<double>(entry.index));
                        }
                        if (!PushData(state, entry.value)) {
                            lua_pop(state, 2);
                            return false;
                        }
                        lua_rawset(state, -3);
                    }
                    break;
                }
            }
            return true;
        }

    }  // namespace

    LuauDataRead LuauVm::ReadData(const LuauRef& value, StringView root) {
        LuauDataRead read;
        const auto frame = Enter();
        if (!frame) {
            read.losses.push_back(frame.error());
            return read;
        }
        // The C++ objects of the walk live on a stack a memory error would jump over
        const bool enforced = _guard.Suspend();
        lua_getref(frame->thread, value._id);
        DataReader reader(frame->thread, read, root);
        LuauData data;
        if (reader.Read(data)) {
            read.data = std::move(data);
        }
        reader.Finish();
        lua_settop(frame->thread, frame->top);
        _guard.Resume(enforced);
        return read;
    }

    std::expected<LuauRef, String> LuauVm::MakeData(const LuauData& data) {
        const auto frame = Enter();
        if (!frame) {
            return std::unexpected(frame.error());
        }
        const bool enforced = _guard.Suspend();
        LuauRef made;
        const bool pushed = PushData(frame->thread, data);
        if (pushed) {
            made = Keep(frame->thread);
        }
        lua_settop(frame->thread, frame->top);
        _guard.Resume(enforced);
        if (!pushed) {
            return std::unexpected(String("the script stack is full"));
        }
        return made;
    }

}  // namespace BECore
