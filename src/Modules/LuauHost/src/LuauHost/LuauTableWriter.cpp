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
        /// The stack slots a scope and a value written into it take
        constexpr int kScopeSlots = 4;
        /// The key of an element that is no object or list: a serializer writes it as this attribute of the element
        constexpr StringView kElementValue = "value";

        /**
         * Builds tables on the stack of a state: the table of the innermost scope on top, under it its key and its parent's table.
         * The type of each scope, where it is known, says what a written object stands for.
         */
        class TableSerializer final : public ISerializer {
        public:
            using ISerializer::Write;
            using ISerializer::WriteAttribute;

            TableSerializer(lua_State* state, const TypeInfo& type, const TypeRegistry& registry, FunctionRef<void(uint64_t)> pushNode)
                : _state(state), _root(type), _registry(registry), _pushNode(pushNode) {}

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
                } else if (value != 0) {
                    _pushNode(value);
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
                    return FieldOf(&_root, name);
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
            const TypeInfo& _root;
            const TypeRegistry& _registry;
            FunctionRef<void(uint64_t)> _pushNode;
            /// The scopes under the root's, innermost last
            FixedVector<Scope, kMaxDepth> _scopes;
        };

    }  // namespace

    void PushLuauTable(lua_State* state, const TypeInfo& type, const void* object, const TypeRegistry& registry, FunctionRef<void(uint64_t)> pushNode) {
        lua_createtable(state, 0, 0);
        if (type.serialize != nullptr) {
            TableSerializer serializer(state, type, registry, pushNode);
            type.serialize(object, serializer);
        }
    }

}  // namespace BECore
