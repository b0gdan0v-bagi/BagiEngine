#include "ScriptState.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/TypeInfo.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scripting/ScriptHost.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <LuauHost/LuauValues.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptComponent.h>
#include <LuauHost/ScriptSystem.h>
#include <cmath>
#include <lua.h>

namespace BECore {

    // Everything here is raw: a metamethod or a function of the script would run outside its limits, and a Lua error outside a protected call is a panic

    namespace {

        constexpr StringView kComponentName = "ScriptComponent";
        constexpr const char* kIndexMeta = "__index";
        /// What stands for a table below the depth of an answer
        constexpr StringView kDeeper = "...";

        constexpr size_t kMaxAnswerDepth = 6;
        constexpr size_t kMaxAnswerEntries = 200;
        /// Of all the texts of an answer, keys included
        constexpr size_t kMaxAnswerTextBytes = 4096;
        constexpr size_t kMaxWrittenDepth = 32;
        /// The `__index` tables followed from one table: a script can make a loop of them
        constexpr int kMaxDefaultLinks = 16;
        /// Stack slots that one level of a read or of a write pushes, the chain of defaults included
        constexpr int kLevelSlots = kMaxDefaultLinks + 8;
        /// The largest integer up to which every integer is a number of a script
        constexpr double kMaxExactInteger = 9007199254740992.0;

        std::unexpected<ControlError> Refuse(PropertyErrorCode code, String message) {
            return std::unexpected(ControlError{String(EnumUtils<PropertyErrorCode>::ToString(code)), std::move(message)});
        }

        void PushText(lua_State* state, StringView text) {
            lua_pushlstring(state, text.data(), text.size());
        }

        StringView TextAt(lua_State* state, int index) {
            size_t size = 0;
            const char* text = lua_tolstring(state, index, &size);
            return StringView(text, size);
        }

        /// Pushes the table that the table at @p index reads what it lacks from, when its metatable names one
        bool PushDefaults(lua_State* state, int index) {
            if (lua_getmetatable(state, index) == 0) {
                return false;
            }
            lua_pushstring(state, kIndexMeta);
            lua_rawget(state, -2);
            lua_remove(state, -2);
            if (lua_istable(state, -1)) {
                return true;
            }
            lua_pop(state, 1);
            return false;
        }

        /// Replaces the key on top by what `table[key]` reads with no metamethod run; true when the table at @p table holds it itself
        bool ReadRaw(lua_State* state, int table) {
            const int key = lua_gettop(state);
            lua_pushvalue(state, table);
            for (int link = 0; link <= kMaxDefaultLinks; ++link) {
                lua_pushvalue(state, key);
                lua_rawget(state, -2);
                if (!lua_isnil(state, -1)) {
                    lua_replace(state, key);
                    lua_settop(state, key);
                    return link == 0;
                }
                lua_pop(state, 1);
                if (!PushDefaults(state, -1)) {
                    break;
                }
                lua_remove(state, -2);
            }
            lua_settop(state, key - 1);
            lua_pushnil(state);
            return false;
        }

        void PushKey(lua_State* state, const PathSegment& segment) {
            if (segment.kind == PathSegmentKind::Index) {
                lua_pushnumber(state, static_cast<double>(segment.index));
            } else {
                PushText(state, segment.text);
            }
        }

        /// The component of a `vector` that @p segment names, -1 for none
        int AxisOf(const PathSegment& segment) {
            constexpr StringView kAxes = "xyz";
            if (segment.kind == PathSegmentKind::Index || segment.text.size() != 1) {
                return -1;
            }
            const size_t axis = kAxes.find(segment.text[0]);
            return axis == StringView::npos ? -1 : static_cast<int>(axis);
        }

        /// Pushes what the first @p count segments of @p path read from the table on top, or says which step reads nothing
        std::expected<void, ControlError> Walk(lua_State* state, const PropertyPath& path, size_t count) {
            lua_pushvalue(state, -1);
            for (size_t i = 0; i < count; ++i) {
                const PathSegment& segment = path.segments[i];
                const Span<const PathSegment> segments(path.segments.data(), path.segments.size());
                const int type = lua_type(state, -1);
                if (type == LUA_TTABLE) {
                    PushKey(state, segment);
                    ReadRaw(state, lua_gettop(state) - 1);
                } else if (type == LUA_TVECTOR && AxisOf(segment) >= 0) {
                    lua_pushnumber(state, static_cast<double>(lua_tovector(state, -1)[AxisOf(segment)]));
                } else if (type == LUA_TVECTOR) {
                    return Refuse(PropertyErrorCode::not_found, Format("'{}' is a vector: its members are x, y and z", FormatPropertyPath(segments, i)));
                } else {
                    return Refuse(PropertyErrorCode::not_a_value, Format("'{}' is a {}, which has no members to read here", FormatPropertyPath(segments, i), lua_typename(state, type)));
                }
                lua_remove(state, -2);
                if (lua_isnil(state, -1)) {
                    return Refuse(PropertyErrorCode::not_found, Format("the state has no '{}': ask with no 'member' for what there is", FormatPropertyPath(segments, i + 1)));
                }
            }
            return {};
        }

        /// A JSON object of exactly the numbers x, y and z
        Optional<Array<float, 3>> ToVector(JsonView value) {
            constexpr Array<StringView, 3> kAxes{"x", "y", "z"};
            if (!value.IsObject() || value.Size() != kAxes.size()) {
                return std::nullopt;
            }
            Array<float, 3> vector{};
            for (size_t i = 0; i < kAxes.size(); ++i) {
                const Optional<JsonView> member = value.Find(kAxes[i]);
                const Optional<double> number = member ? member->AsDouble() : std::nullopt;
                if (!number || !std::isfinite(static_cast<float>(*number))) {
                    return std::nullopt;
                }
                vector[i] = static_cast<float>(*number);
            }
            return vector;
        }

        /**
         * @brief Pushes @p json as a value of a script, @p hint being the stack slot of what it replaces
         *
         * The hint keeps a `vector` a vector, in the tables below too: JSON does not tell one from a table.
         */
        std::expected<void, ControlError> PushJson(lua_State* state, JsonView json, int hint, size_t depth) {
            if (depth > kMaxWrittenDepth || lua_checkstack(state, kLevelSlots) == 0) {
                return Refuse(PropertyErrorCode::too_long, Format("'value' is nested deeper than {} levels", kMaxWrittenDepth));
            }
            const int hintType = lua_type(state, hint);
            if (hintType == LUA_TVECTOR && (json.IsObject() || json.IsArray())) {
                const auto vector = ToVector(json);
                if (!vector) {
                    return Refuse(PropertyErrorCode::type_mismatch, "what 'value' writes over is a vector: give {x, y, z}, three numbers");
                }
                lua_pushvector(state, (*vector)[0], (*vector)[1], (*vector)[2]);
                return {};
            }
            switch (json.Kind()) {
                case JsonKind::Null:
                    lua_pushnil(state);
                    return {};
                case JsonKind::Bool:
                    lua_pushboolean(state, json.AsBool().value_or(false) ? 1 : 0);
                    return {};
                case JsonKind::Integer:
                case JsonKind::Number: {
                    const Optional<double> number = json.AsDouble();
                    if (!number || !std::isfinite(*number)) {
                        return Refuse(PropertyErrorCode::out_of_range, "'value' holds a number that is not finite");
                    }
                    lua_pushnumber(state, *number);
                    return {};
                }
                case JsonKind::String: {
                    String text;
                    json.ReadText(text);
                    PushText(state, text);
                    return {};
                }
                case JsonKind::Array:
                case JsonKind::Object:
                    break;
            }

            lua_createtable(state, 0, 0);
            const int table = lua_gettop(state);
            const auto child = [state, hint, hintType, table, depth](JsonView value) -> std::expected<void, ControlError> {
                // The key is on top
                lua_pushvalue(state, -1);
                if (hintType == LUA_TTABLE) {
                    lua_rawget(state, hint);
                    // A list that grows takes the form of its first element
                    if (lua_isnil(state, -1) && lua_type(state, -2) == LUA_TNUMBER) {
                        lua_pop(state, 1);
                        lua_rawgeti(state, hint, 1);
                    }
                } else {
                    lua_pop(state, 1);
                    lua_pushnil(state);
                }
                const int below = lua_gettop(state);
                if (const auto pushed = PushJson(state, value, below, depth + 1); !pushed) {
                    return pushed;
                }
                lua_remove(state, below);
                if (lua_isnil(state, -1)) {
                    lua_pop(state, 2);
                } else {
                    lua_rawset(state, table);
                }
                return {};
            };
            if (json.IsArray()) {
                int place = 0;
                for (const JsonView item : json.Items()) {
                    lua_pushnumber(state, static_cast<double>(++place));
                    if (const auto added = child(item); !added) {
                        return added;
                    }
                }
            } else {
                String key;
                for (const JsonMember member : json.Members()) {
                    member.key.ReadText(key);
                    PushText(state, key);
                    if (const auto added = child(member.value); !added) {
                        return added;
                    }
                }
            }
            return {};
        }

        /// What a member holds that a client can neither make nor give back
        bool IsOwnedByProgram(int type) {
            return type == LUA_TFUNCTION || type == LUA_TUSERDATA || type == LUA_TLIGHTUSERDATA || type == LUA_TTHREAD || type == LUA_TBUFFER;
        }

        /**
         * @brief Writes @p value, or with none removes, the member @p path of the table on top
         *
         * Everything that can be refused is, before anything changes. @return whether the path read nothing before
         */
        std::expected<bool, ControlError> WriteMember(lua_State* state, const PropertyPath& path, Optional<JsonView> value) {
            const int self = lua_gettop(state);
            const Span<const PathSegment> segments(path.segments.data(), path.segments.size());
            size_t count = path.segments.size();
            if (lua_checkstack(state, 2 * static_cast<int>(count) + kLevelSlots) == 0) {
                return Refuse(PropertyErrorCode::too_long, "the path is too deep for the script stack");
            }

            if (const auto parent = Walk(state, path, count - 1); !parent) {
                return std::unexpected(parent.error());
            }
            const int parent = lua_gettop(state);
            int held = 0;
            bool created = false;
            if (lua_type(state, parent) == LUA_TVECTOR) {
                // A vector cannot change: the member that holds it takes a new one
                const int axis = AxisOf(path.segments[count - 1]);
                const Optional<double> number = value ? value->AsDouble() : std::nullopt;
                if (axis < 0 || !number || !std::isfinite(static_cast<float>(*number))) {
                    return Refuse(PropertyErrorCode::type_mismatch, Format("'{}' is a vector: write x, y or z with a number, or the whole {{x, y, z}}", FormatPropertyPath(segments, count - 1)));
                }
                const float* const old = lua_tovector(state, parent);
                Array<float, 3> vector{old[0], old[1], old[2]};
                vector[static_cast<size_t>(axis)] = static_cast<float>(*number);
                lua_pushvector(state, vector[0], vector[1], vector[2]);
                held = lua_gettop(state);
                --count;
            } else if (lua_type(state, parent) == LUA_TTABLE) {
                PushKey(state, path.segments[count - 1]);
                ReadRaw(state, parent);
                const int type = lua_type(state, -1);
                if (IsOwnedByProgram(type)) {
                    return Refuse(PropertyErrorCode::read_only,
                                  Format("'{}' holds a {}, which is not written from outside the script", FormatPropertyPath(segments, count), lua_typename(state, type)));
                }
                created = value.has_value() && type == LUA_TNIL;
                const int old = lua_gettop(state);
                if (!value) {
                    lua_pushnil(state);
                } else if (const auto pushed = PushJson(state, *value, old, 0); !pushed) {
                    return std::unexpected(pushed.error());
                }
                held = lua_gettop(state);
            } else {
                return Refuse(PropertyErrorCode::not_a_value,
                              Format("'{}' is a {}, which has no members to write", FormatPropertyPath(segments, count - 1), lua_typename(state, lua_type(state, parent))));
            }

            // Every table of the way is asked before one is copied: a clone of a frozen table of the class is writable
            lua_pushvalue(state, self);
            for (size_t depth = 0;; ++depth) {
                if (lua_getreadonly(state, -1) != 0) {
                    return Refuse(PropertyErrorCode::read_only, depth == 0 ? String("'self' is frozen") : Format("'{}' is frozen", FormatPropertyPath(segments, depth)));
                }
                if (depth + 1 == count) {
                    break;
                }
                PushKey(state, path.segments[depth]);
                ReadRaw(state, lua_gettop(state) - 1);
                lua_remove(state, -2);
            }
            lua_pop(state, 1);

            // Down again from self, copying the tables that are the class's: every instance reads those. A copy is shallow, so what is below
            // one is found by being the very table the class holds at the same place
            lua_pushvalue(state, self);
            int current = lua_gettop(state);
            if (!PushDefaults(state, self)) {
                lua_pushnil(state);
            }
            int defaults = lua_gettop(state);
            for (size_t i = 0; i + 1 < count; ++i) {
                if (lua_istable(state, defaults)) {
                    PushKey(state, path.segments[i]);
                    ReadRaw(state, defaults);
                } else {
                    lua_pushnil(state);
                }
                defaults = lua_gettop(state);
                PushKey(state, path.segments[i]);
                const bool own = ReadRaw(state, current);
                if (!own || lua_rawequal(state, -1, defaults) != 0) {
                    lua_clonetable(state, -1);
                    lua_remove(state, -2);
                    PushKey(state, path.segments[i]);
                    lua_pushvalue(state, -2);
                    lua_rawset(state, current);
                }
                current = lua_gettop(state);
            }
            PushKey(state, path.segments[count - 1]);
            lua_pushvalue(state, held);
            lua_rawset(state, current);
            lua_settop(state, self);
            return created;
        }

        /// Writes what a script holds as JSON, within the budgets of one answer
        class StateWriter {
        public:
            StateWriter(lua_State* state, ScriptRuntime& runtime, String& out) : _state(state), _runtime(runtime), _writer(out) {}

            /// The value at @p index, which is not one that IsOwnedByProgram() leaves out
            void Write(int index, size_t depth) {
                switch (lua_type(_state, index)) {
                    case LUA_TBOOLEAN:
                        _writer.Value(lua_toboolean(_state, index) != 0);
                        break;
                    case LUA_TNUMBER:
                        WriteNumber(lua_tonumber(_state, index));
                        break;
                    case LUA_TSTRING:
                        _writer.Value(Cut(TextAt(_state, index)));
                        break;
                    case LUA_TVECTOR: {
                        const float* const vector = lua_tovector(_state, index);
                        _writer.BeginObject();
                        _writer.Member("x", vector[0]);
                        _writer.Member("y", vector[1]);
                        _writer.Member("z", vector[2]);
                        _writer.EndObject();
                        break;
                    }
                    case LUA_TTABLE:
                        WriteTable(index, depth, false);
                        break;
                    case LUA_TUSERDATA:
                        WriteUserdata(index);
                        break;
                    default:
                        _writer.Null();
                        break;
                }
            }

            /// The table at @p index; @p members writes it as an object even when it is a list
            void WriteTable(int index, size_t depth, bool members) {
                if (depth >= kMaxAnswerDepth || lua_checkstack(_state, kLevelSlots) == 0) {
                    _truncated = true;
                    _writer.Value(kDeeper);
                    return;
                }
                Vector<Key> keys;
                CollectKeys(index, keys);
                bool list = !members && !keys.empty();
                for (size_t i = 0; list && i < keys.size(); ++i) {
                    list = keys[i].isNumber && keys[i].number == static_cast<double>(i + 1);
                }
                // An empty table does not say which it is
                const bool array = list || (!members && keys.empty());
                if (array) {
                    _writer.BeginArray();
                } else {
                    _writer.BeginObject();
                }
                for (const Key& key : keys) {
                    if (key.isNumber) {
                        lua_pushnumber(_state, key.number);
                    } else {
                        PushText(_state, key.text);
                    }
                    ReadRaw(_state, index);
                    const int type = lua_type(_state, -1);
                    // A place of a list is kept, so that the next ones keep theirs
                    if (!list && (type == LUA_TFUNCTION || type == LUA_TTHREAD || type == LUA_TBUFFER)) {
                        lua_pop(_state, 1);
                        continue;
                    }
                    if (_entries == kMaxAnswerEntries || _textBytes >= kMaxAnswerTextBytes) {
                        _truncated = true;
                        lua_pop(_state, 1);
                        break;
                    }
                    ++_entries;
                    if (!list) {
                        _writer.Key(key.isNumber ? StringView(NumberName(key.number)) : Cut(key.text));
                    }
                    Write(lua_gettop(_state), depth + 1);
                    lua_pop(_state, 1);
                }
                if (array) {
                    _writer.EndArray();
                } else {
                    _writer.EndObject();
                }
            }

            [[nodiscard]] bool IsTruncated() const {
                return _truncated;
            }

        private:
            struct Key {
                bool isNumber = false;
                double number = 0.0;
                /// The VM's own text: nothing changes the table while it is read
                StringView text;
            };

            /// The keys of the table at @p index and of its defaults, numbers first, each once
            void CollectKeys(int index, Vector<Key>& keys) {
                const int top = lua_gettop(_state);
                lua_pushvalue(_state, index);
                for (int link = 0; link <= kMaxDefaultLinks; ++link) {
                    const int table = lua_gettop(_state);
                    lua_pushnil(_state);
                    while (lua_next(_state, table) != 0) {
                        if (lua_type(_state, -2) == LUA_TNUMBER) {
                            keys.push_back({.isNumber = true, .number = lua_tonumber(_state, -2)});
                        } else if (lua_type(_state, -2) == LUA_TSTRING) {
                            // `__index` and the other metamethods of a class are no state
                            if (const StringView text = TextAt(_state, -2); !text.starts_with("__")) {
                                keys.push_back({.text = text});
                            }
                        } else {
                            _truncated = true;
                        }
                        lua_pop(_state, 1);
                    }
                    if (!PushDefaults(_state, table)) {
                        break;
                    }
                }
                lua_settop(_state, top);
                eastl::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
                    if (a.isNumber != b.isNumber) {
                        return a.isNumber;
                    }
                    return a.isNumber ? a.number < b.number : a.text < b.text;
                });
                keys.erase(eastl::unique(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.isNumber == b.isNumber && a.number == b.number && a.text == b.text; }), keys.end());
            }

            static bool IsExactInteger(double number) {
                return std::trunc(number) == number && std::fabs(number) <= kMaxExactInteger;
            }

            static String NumberName(double number) {
                return IsExactInteger(number) ? Format("{}", static_cast<int64_t>(number)) : Format("{}", number);
            }

            void WriteNumber(double number) {
                if (IsExactInteger(number)) {
                    _writer.Value(static_cast<int64_t>(number));
                } else {
                    _writer.Value(number);
                }
            }

            /// @p text as far as the answer has room for it, cut between code points
            StringView Cut(StringView text) {
                const size_t room = kMaxAnswerTextBytes - std::min(_textBytes, kMaxAnswerTextBytes);
                if (text.size() > room) {
                    size_t end = room;
                    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
                        --end;
                    }
                    text = text.substr(0, end);
                    _truncated = true;
                }
                _textBytes += text.size();
                return text;
            }

            void WriteUserdata(int index) {
                if (const ScriptHandle* const handle = ToLuauObject(_state, index)) {
                    const auto type = _runtime.GetHost().TypeOf(*handle);
                    _writer.BeginObject();
                    _writer.Key("object");
                    if (type) {
                        _writer.Value((*type)->meta.typeName);
                    } else {
                        _writer.Null();
                    }
                    _writer.EndObject();
                } else if (const auto* const id = static_cast<const uint64_t*>(lua_touserdatatagged(_state, index, kLuauNodeTag))) {
                    const SceneNode* const node = _runtime.ResolveNode(*id);
                    _writer.BeginObject();
                    _writer.Key("node");
                    if (node != nullptr) {
                        String path;
                        AppendSceneNodePath(path, *node);
                        _writer.Value(StringView(path));
                    } else {
                        _writer.Null();
                    }
                    _writer.EndObject();
                } else {
                    _writer.Null();
                }
            }

            lua_State* _state;
            ScriptRuntime& _runtime;
            JsonWriter _writer;
            size_t _entries = 0;
            size_t _textBytes = 0;
            bool _truncated = false;
        };

        /// The params of one call
        struct StateRequest {
            SceneNodeRef node;
            /// Which script of the node, by place among them or by file; at most one is set
            Optional<size_t> index;
            Optional<String> script;
            Optional<PropertyPath> member;
            String memberText;
            /// Empty for a removal and for a read
            Optional<JsonView> value;
            bool write = false;
        };

        std::expected<StateRequest, ControlError> ReadStateRequest(JsonView params) {
            constexpr Array<StringView, 6> kNames{"index", "member", "node", "remove", "script", "value"};
            if (const auto unknown = CheckParamNames(params, "script_state", kNames)) {
                return std::unexpected(*unknown);
            }
            StateRequest request;
            auto node = RequireParamNode(params);
            if (!node) {
                return std::unexpected(node.error());
            }
            request.node = std::move(*node);
            if (const Optional<JsonView> index = FindParam(params, "index"); index && !index->IsNull()) {
                const auto read = ReadParamCount(params, "index", 0, 0, Scene::kMaxComponentsPerNode - 1);
                if (!read) {
                    return std::unexpected(read.error());
                }
                request.index = *read;
            }
            if (const Optional<JsonView> script = FindParam(params, "script"); script && !script->IsNull()) {
                const auto text = GetParamString(params, "script");
                if (!text) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'script' has to be the path of a script file"));
                }
                request.script = String(*text);
            }
            if (request.index && request.script) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "give 'index' or 'script', not both"));
            }
            if (FindParam(params, "member")) {
                const auto text = GetParamString(params, "member");
                if (!text) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'member' has to be a path into the state, such as \"score\" or \"turns[1]\""));
                }
                auto path = ParsePropertyPath(*text);
                if (!path) {
                    return Refuse(path.error().code, Format("'member': {}", path.error().message));
                }
                request.memberText = *text;
                request.member = std::move(*path);
            }
            bool remove = false;
            if (FindParam(params, "remove")) {
                const Optional<bool> flag = GetParamBool(params, "remove");
                if (!flag) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'remove' has to be a boolean"));
                }
                remove = *flag;
            }
            const Optional<JsonView> value = FindParam(params, "value");
            request.write = value.has_value() || remove;
            if (request.write && (!request.member || (value && remove))) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "a write takes 'member' and either 'value' or 'remove'"));
            }
            if (value && !value->IsNull()) {
                request.value = *value;
            }
            return request;
        }

        /// The script of the node the request names. With several and neither `index` nor `script` the refusal lists their files in order
        std::expected<ScriptComponent*, ControlError> RequireScript(const NamedSceneNode& named, const StateRequest& request) {
            if (request.index) {
                const auto component = RequireNodeComponent(named, kComponentName, *request.index);
                if (!component) {
                    return std::unexpected(component.error());
                }
                return static_cast<ScriptComponent*>(*component);
            }
            ScriptComponent* found = nullptr;
            size_t count = 0;
            String files;
            for (const IntrusivePtr<IComponent>& component : named.node->GetComponents()) {
                ScriptComponent* const script = AsScript(*component);
                if (script == nullptr || (request.script && script->_script != *request.script)) {
                    continue;
                }
                if (found == nullptr) {
                    found = script;
                }
                ++count;
                files += count == 1 ? "" : ", ";
                files += script->_script.empty() ? "(no file)" : script->_script.c_str();
            }
            if (found == nullptr) {
                return std::unexpected(MakeControlError(SceneControlErrors::kComponentNotFound, request.script ? Format("node '{}' has no script '{}'", named.path, ShownClientText(*request.script))
                                                                                                               : Format("node '{}' has no {}", named.path, kComponentName)));
            }
            if (count > 1 && !request.script) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("node '{}' holds {} scripts, give 'index' or 'script'; in order from 0: {}", named.path, count, files)));
            }
            return found;
        }

        void HandleState(ControlCall& call, ControlService& service, SceneProvider& activeScene) {
            const auto request = ReadStateRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            if (!request->write) {
                call.MarkQuiet();
            }
            if (CoreManager::GetPlaySession().IsEditing()) {
                call.Fail(ControlErrors::kNoActiveApp, "no script runs while the scenes are edited: call 'play' first");
                return;
            }
            const auto scene = RequireActiveScene(activeScene);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto named = RequireSceneNode(**scene, request->node);
            if (!named) {
                call.Fail(named.error());
                return;
            }
            const auto script = RequireScript(*named, *request);
            if (!script) {
                call.Fail(script.error());
                return;
            }
            const IntrusivePtr<ScriptComponent> component(*script);
            const IntrusivePtr<ScriptInstance> instance(component->GetInstance());
            if (!instance) {
                call.Fail(ScriptStateErrors::kNotStarted, component->_error.empty() ? Format("the script '{}' of node '{}' has not started: step a frame", component->_script, named->path)
                                                                                    : Format("the script '{}' of node '{}' did not start: {}", component->_script, named->path, component->_error));
                return;
            }

            ScriptRuntime& runtime = instance->GetRuntime();
            String answer;
            bool truncated = false;
            bool created = false;
            Optional<ControlError> refused;
            const auto accessed = runtime.GetVm().Access(instance->GetSelf(), [&](lua_State* state) {
                const int self = lua_gettop(state);
                if (request->write) {
                    const auto written = WriteMember(state, *request->member, request->value);
                    if (!written) {
                        refused = written.error();
                        return;
                    }
                    created = *written;
                    lua_settop(state, self);
                }
                StateWriter writer(state, runtime, answer);
                if (!request->member) {
                    writer.WriteTable(self, 0, true);
                } else if (const auto read = Walk(state, *request->member, request->member->segments.size()); !read) {
                    // What a removal left nothing of reads as `null`
                    if (!request->write) {
                        refused = read.error();
                        return;
                    }
                    answer = "null";
                } else if (const int type = lua_type(state, -1); type == LUA_TFUNCTION || type == LUA_TTHREAD || type == LUA_TBUFFER) {
                    refused = Refuse(PropertyErrorCode::not_a_value, Format("'{}' is a {}, not a value", request->memberText, lua_typename(state, type))).error();
                } else {
                    writer.Write(lua_gettop(state), 0);
                }
                truncated = writer.IsTruncated();
            });
            if (!accessed) {
                call.Fail(ControlErrors::kInternalError, accessed.error());
                return;
            }
            if (refused) {
                call.Fail(*refused);
                return;
            }
            if (request->write) {
                const SceneNode* const node = component->TryGetNode();
                service.ReportTouch(named->id, kComponentName, {}, node != nullptr ? ComponentOrdinalOf(*node, *component) : 0);
            }

            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                if (created) {
                    writer.Member("created", true);
                }
                if (!component->_error.empty()) {
                    writer.Member("error", StringView(component->_error));
                }
                writer.Member("id", named->id);
                if (request->member) {
                    writer.Member("member", StringView(request->memberText));
                }
                writer.Member("node", StringView(named->path));
                writer.Member("script", StringView(instance->GetPath()));
                if (!request->member) {
                    writer.Key("state");
                    writer.Raw(answer);
                }
                if (truncated) {
                    writer.Member("truncated", true);
                }
                if (request->member) {
                    writer.Key("value");
                    writer.Raw(answer);
                }
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterScriptStateControl(ControlService& service, SceneProvider activeScene) {
        service.RegisterHandler("script_state", [&service, activeScene = std::move(activeScene)](ControlCall& call) mutable { HandleState(call, service, activeScene); });
        service.DescribeMethod("script_state", {"Reads or writes what the running script of a node keeps in 'self'; only while the app plays",
                                                {{"node", "any", true, "The path or the id of a node with a ScriptComponent"},
                                                 {"index", "integer", false, "Which ScriptComponent of the node, from 0; with several, this or 'script'"},
                                                 {"script", "string", false, "The script file of the one meant, the first of two, in place of 'index'"},
                                                 {"member", "string", false, "A path into the state, a list counted from 1; the whole state when omitted"},
                                                 {"value", "any", false, "What to write to 'member'; null removes it"},
                                                 {"remove", "boolean", false, "Removes 'member'"}}});
    }

}  // namespace BECore
