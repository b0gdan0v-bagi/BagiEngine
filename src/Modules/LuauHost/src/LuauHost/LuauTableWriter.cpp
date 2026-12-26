#include "LuauTableWriter.h"

#include <BECore/Reflection/ISerializer.h>
#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/TypeDesc.h>
#include <lua.h>
#include <lualib.h>

namespace BECore {

    namespace {

        /// How deep objects and lists may nest; what lies deeper is left out
        constexpr size_t kMaxDepth = 16;
        /// The stack slots a scope and a value written into it take, what pushes a link among them
        constexpr int kScopeSlots = 8;
        /// The key of an element that is no object or list: a serializer writes it as this attribute of the element
        constexpr StringView kElementValue = "value";

        /**
         * Builds tables on the stack of a state: the table of the innermost scope on top, under it its key and its parent's table.
         * The type of each scope, where it is known, says what a written object stands for.
         *
         * Over the fields of an object the table that takes them is on the stack already. Over a method result the serializer makes
         * one under the first object or list, which `TakeResult` replaces with what was written into it.
         */
        class TableSerializer final : public ISerializer {
        public:
            using ISerializer::Write;
            using ISerializer::WriteAttribute;

            TableSerializer(lua_State* state, const TypeInfo& type, const TypeRegistry& registry, FunctionRef<bool(const LuauLink&)> pushLink)
                : _state(state), _root(&type), _registry(registry), _pushLink(pushLink) {}

            TableSerializer(lua_State* state, const TypeDesc& result, const TypeRegistry& registry, FunctionRef<bool(const LuauLink&)> pushLink)
                : _state(state), _result(&result), _registry(registry), _pushLink(pushLink) {}

            /// Leaves the result on top of the stack in place of the table it was written into; false when nothing was written
            bool TakeResult() {
                if (_holder == 0) {
                    return false;
                }
                lua_settop(_state, _holder);
                lua_rawgetfield(_state, _holder, Detail::kMethodResultKey.data());
                lua_remove(_state, _holder);
                return true;
            }

            void WriteNodeLink(StringView name, const SceneNode* node) override {
                if (node != nullptr && _pushLink(LuauLink(node))) {
                    Set(name);
                }
            }

            void WriteComponentLink(StringView name, const IComponent* component) override {
                if (component != nullptr && _pushLink(LuauLink(component))) {
                    Set(name);
                }
            }

            bool BeginObject(StringView name) override {
                return Open(name, FieldType(name));
            }

            void EndObject() override {
                Close();
                lua_rawset(_state, -3);
            }

            bool BeginArray(StringView name, StringView /*elementName*/, size_t& /*count*/) override {
                return Open(name, FieldType(name));
            }

            void EndArray() override {
                _scopes.pop_back();
                lua_rawset(_state, -3);
            }

            bool BeginArrayElement() override {
                if (_scopes.full() || lua_checkstack(_state, kScopeSlots) == 0) {
                    return false;
                }
                const TypeDesc* const list = _scopes.empty() ? nullptr : _scopes.back().type;
                Scope element;
                if (list != nullptr && list->kind == TypeKind::Map) {
                    element = {list, 0, true};
                } else if (list != nullptr && list->kind == TypeKind::List) {
                    element.type = Unwrapped(list->element);
                }
                _scopes.push_back(element);
                lua_createtable(_state, 0, 0);
                return true;
            }

            void EndArrayElement() override {
                const Scope element = _scopes.back();
                if (!element.entry && element.type != nullptr && !IsTable(*element.type)) {
                    lua_rawgetfield(_state, -1, kElementValue.data());
                    lua_remove(_state, -2);
                    _scopes.pop_back();
                    // An element that left nothing, a link to what a script may not reach, would be a hole
                    if (_result != nullptr && lua_isnil(_state, -1)) {
                        lua_pop(_state, 1);
                        return;
                    }
                } else {
                    Close();
                }
                lua_rawseti(_state, -2, ++_scopes.back().count);
            }

            void Write(StringView name, bool value) override {
                SetBool(name, value);
            }
            void Write(StringView name, int8_t value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, uint8_t value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, int16_t value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, uint16_t value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, int32_t value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, uint32_t value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, int64_t value) override {
                SetNumber(name, static_cast<double>(value));
            }
            void Write(StringView name, uint64_t value) override {
                if (const TypeDesc* const type = FieldType(name); type == nullptr || !type->nodeId) {
                    SetNumber(name, static_cast<double>(value));
                } else if (value != 0 && _pushLink(LuauLink(NodeId{value}))) {
                    Set(name);
                }
            }
            void Write(StringView name, float value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, double value) override {
                SetNumber(name, value);
            }
            void Write(StringView name, StringView value) override {
                SetText(name, value);
            }
            void Write(StringView name, const PoolString& value) override {
                SetText(name, value.ToStringView());
            }

            void WriteAttribute(StringView name, bool value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, int8_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, uint8_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, int16_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, uint16_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, int32_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, uint32_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, int64_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, uint64_t value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, float value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, double value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, StringView value) override {
                Write(name, value);
            }
            void WriteAttribute(StringView name, const PoolString& value) override {
                Write(name, value);
            }

        private:
            struct Scope {
                /// What the table stands for, null when that is not known
                const TypeDesc* type = nullptr;
                /// The elements a list has so far
                int count = 0;
                /// An entry of the map `type`
                bool entry = false;
            };

            static const TypeDesc* Unwrapped(const TypeDesc* type) {
                return type != nullptr && type->kind == TypeKind::Optional ? type->element : type;
            }

            /// Whether a value of the type is written as a scope, not as one attribute
            static bool IsTable(const TypeDesc& type) {
                return type.kind == TypeKind::Object || type.kind == TypeKind::Pointer || type.kind == TypeKind::Opaque || type.kind == TypeKind::List || type.kind == TypeKind::Map ||
                       type.kind == TypeKind::Variant || type.kind == TypeKind::Pair || type.kind == TypeKind::Value;
            }

            /// The declared field of @p info or of an ancestor
            const TypeDesc* FieldOf(const TypeInfo* info, StringView name) const {
                for (; info != nullptr; info = info->parentHash != 0 ? _registry.Find(info->parentHash) : nullptr) {
                    for (const FieldDesc& field : info->fields) {
                        if (field.name == name) {
                            return Unwrapped(field.type);
                        }
                    }
                }
                return nullptr;
            }

            /// The type of what is written under @p name in the innermost scope
            const TypeDesc* FieldType(StringView name) const {
                if (_scopes.empty()) {
                    if (_result != nullptr) {
                        return name == Detail::kMethodResultKey ? Unwrapped(_result) : nullptr;
                    }
                    return FieldOf(_root, name);
                }
                const Scope& scope = _scopes.back();
                const TypeDesc* type = scope.type;
                // An entry of a map holds its key, then the value as `value` or, for an object, the object's own fields
                if (type != nullptr && scope.entry) {
                    type = Unwrapped(type->element);
                    if (name == kElementValue) {
                        return type;
                    }
                }
                const bool object = type != nullptr && (type->kind == TypeKind::Object || type->kind == TypeKind::Pointer);
                return object && type->objectMeta != nullptr ? FieldOf(_registry.Find(type->objectMeta().typeHash), name) : nullptr;
            }

            bool Open(StringView name, const TypeDesc* type) {
                if (_scopes.full() || lua_checkstack(_state, kScopeSlots) == 0) {
                    return false;
                }
                if (_result != nullptr && _holder == 0) {
                    lua_createtable(_state, 0, 1);
                    _holder = lua_gettop(_state);
                }
                _scopes.push_back({type, 0, false});
                lua_pushlstring(_state, name.data(), name.size());
                lua_createtable(_state, 0, 0);
                return true;
            }

            /// Ends the innermost scope: the table on top becomes a `vector` when that is what it stands for
            void Close() {
                const Scope scope = _scopes.back();
                _scopes.pop_back();
                const Optional<MathType> math = scope.type != nullptr && !scope.entry ? MathTypeOf(*scope.type) : Optional<MathType>{};
                if (math != MathType::Vec2 && math != MathType::Vec3 && math != MathType::IVec2) {
                    return;
                }
                const auto component = [this](const char* key) {
                    lua_rawgetfield(_state, -1, key);
                    const auto number = static_cast<float>(lua_tonumber(_state, -1));
                    lua_pop(_state, 1);
                    return number;
                };
                const float x = component("x");
                const float y = component("y");
                const float z = component("z");
                lua_pop(_state, 1);
                lua_pushvector(_state, x, y, z);
            }

            void Set(StringView name) {
                lua_pushlstring(_state, name.data(), name.size());
                lua_insert(_state, -2);
                lua_rawset(_state, -3);
            }

            void SetBool(StringView name, bool value) {
                lua_pushboolean(_state, value ? 1 : 0);
                Set(name);
            }

            void SetNumber(StringView name, double value) {
                lua_pushnumber(_state, value);
                Set(name);
            }

            void SetText(StringView name, StringView value) {
                lua_pushlstring(_state, value.data(), value.size());
                Set(name);
            }

            lua_State* _state;
            /// One of the two is set: the object whose fields are written, or the type of the result
            const TypeInfo* _root = nullptr;
            const TypeDesc* _result = nullptr;
            const TypeRegistry& _registry;
            FunctionRef<bool(const LuauLink&)> _pushLink;
            /// The stack slot of the table a result is written into, 0 while none is
            int _holder = 0;
            /// The scopes under the root's, innermost last
            FixedVector<Scope, kMaxDepth> _scopes;
        };

    }  // namespace

    void PushLuauTable(lua_State* state, const TypeInfo& type, const void* object, const TypeRegistry& registry, FunctionRef<void(uint64_t)> pushNode) {
        lua_createtable(state, 0, 0);
        if (type.serialize != nullptr) {
            // An event holds no link that a script is given, so only its node numbers are
            const auto pushLink = [pushNode](const LuauLink& link) {
                const NodeId* const node = std::get_if<NodeId>(&link);
                if (node != nullptr) {
                    pushNode(node->value);
                }
                return node != nullptr;
            };
            TableSerializer serializer(state, type, registry, pushLink);
            type.serialize(object, serializer);
        }
    }

    bool PushLuauResult(lua_State* state, const TypeDesc& type, const TypeRegistry& registry, FunctionRef<bool(const LuauLink&)> pushLink, FunctionRef<void(ISerializer&)> write) {
        TableSerializer serializer(state, type, registry, pushLink);
        write(serializer);
        return serializer.TakeResult();
    }

}  // namespace BECore
