#include "ScriptArgumentReader.h"

#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scripting/IScriptLinks.h>
#include <BECore/Scripting/ScriptHost.h>

namespace BECore {

    namespace {

        /// The name a list element that is no table answers to
        constexpr StringView kElementKey = "value";

        const TypeDesc& Unwrapped(const TypeDesc& type) {
            return type.kind == TypeKind::Optional ? *type.element : type;
        }

        /// Takes the component of one name from a math value that writes itself
        class ComponentPick {
        public:
            explicit ComponentPick(StringView name) : _name(name) {}

            template <typename T>
            void WriteAttribute(StringView name, T component) {
                if (name != _name) {
                    return;
                }
                if constexpr (std::is_floating_point_v<T>) {
                    _picked = PropertyValue(std::in_place_type<double>, static_cast<double>(component));
                } else if constexpr (std::is_signed_v<T>) {
                    _picked = PropertyValue(std::in_place_type<int64_t>, static_cast<int64_t>(component));
                } else {
                    _picked = PropertyValue(std::in_place_type<uint64_t>, static_cast<uint64_t>(component));
                }
            }

            [[nodiscard]] Optional<PropertyValue> Take() {
                return std::move(_picked);
            }

        private:
            StringView _name;
            Optional<PropertyValue> _picked;
        };

    }  // namespace

    bool ScriptArgumentReader::ReadAttribute(StringView name, String& outValue) {
        const HeldValues held(_values);
        const ScriptValue value = Find(name);
        if (std::holds_alternative<std::monostate>(value)) {
            return false;
        }
        const StringView* text = std::get_if<StringView>(&value);
        if (text == nullptr) {
            ReportError(name, "the argument takes a string");
            return false;
        }
        if (!CountText(name, text->size())) {
            return false;
        }
        outValue.assign(text->data(), text->size());
        return true;
    }

    bool ScriptArgumentReader::ReadAttribute(StringView name, PoolString& outValue) {
        const HeldValues held(_values);
        const ScriptValue value = Find(name);
        if (std::holds_alternative<std::monostate>(value)) {
            return false;
        }
        const StringView* text = std::get_if<StringView>(&value);
        if (text == nullptr) {
            ReportError(name, "the argument takes a string");
            return false;
        }
        if (!AcceptPoolStringLength(name, text->size())) {
            return false;
        }
        if (!_host._internBudget.Take(*text)) {
            ReportError(name, "the new texts this caller may add to the PoolString pool, which never frees, are spent");
            return false;
        }
        outValue = PoolString::Intern(*text);
        return true;
    }

    bool ScriptArgumentReader::BeginObject(StringView name) {
        // After a refusal nothing is opened: the method will not run, and a script can make a great many tables
        if (HasErrors() || InMath()) {
            return false;
        }
        const TypeDesc* declared = TypeOfKey(name);
        Scope scope;
        scope.name = name;
        scope.mark = _values != nullptr ? _values->Mark() : 0;
        const ScriptValue value = Find(name);
        if (!std::holds_alternative<std::monostate>(value)) {
            if (declared == nullptr) {
                ReportError(name, "the argument takes no object");
            } else if (Open(Unwrapped(*declared), value, scope)) {
                return true;
            }
        }
        if (_values != nullptr) {
            _values->Release(scope.mark);
        }
        return false;
    }

    bool ScriptArgumentReader::BeginArray(StringView name, StringView /*elementName*/, size_t& count) {
        if (HasErrors() || InMath()) {
            return false;
        }
        const TypeDesc* declared = TypeOfKey(name);
        Scope scope;
        scope.name = name;
        scope.mark = _values != nullptr ? _values->Mark() : 0;
        const ScriptValue value = Find(name);
        if (!std::holds_alternative<std::monostate>(value)) {
            if (declared == nullptr || Unwrapped(*declared).kind != TypeKind::List) {
                ReportError(name, "the argument takes no list");
            } else if (Open(Unwrapped(*declared), value, scope)) {
                count = _scopes.back().count;
                return true;
            }
        }
        if (_values != nullptr) {
            _values->Release(scope.mark);
        }
        return false;
    }

    bool ScriptArgumentReader::BeginArrayElement() {
        if (HasErrors() || _scopes.empty() || _scopes.back().kind != ScriptScopeKind::List || _scopes.back().next >= _scopes.back().count) {
            return false;
        }
        Scope& list = _scopes.back();
        const ScriptTable table = list.table;
        const TypeDesc& type = *list.type;
        Scope scope;
        scope.type = &type;
        scope.element = true;
        scope.index = list.next++;
        scope.mark = _values->Mark();
        // Never past the capacity: a list is one of at most `kMaxDepth` tables, and there is room for one value above them
        _scopes.push_back(scope);

        const Optional<MathType> math = MathTypeOf(type);
        auto value = _values->Element(table, scope.index, math);
        if (!value) {
            ReportError({}, value.error().message);
        } else if (std::holds_alternative<std::monostate>(*value)) {
            // Left out it would arrive as a shorter list, or as a default element nobody gave
            ReportError({}, "the element is empty");
        } else if (math) {
            if (MathTypeOfValue(*value) == math) {
                _scopes.back().kind = ScriptScopeKind::Math;
                _scopes.back().value = *value;
                return true;
            }
            ReportError({}, Format("the argument takes a {}", EnumUtils<MathType>::ToString(*math)));
        } else if (type.kind == TypeKind::Object && std::holds_alternative<ScriptTable>(*value)) {
            if (OpenStruct(type, *value)) {
                return true;
            }
        } else if (type.kind == TypeKind::Object) {
            const TypeInfo* info = _host._registry.Find(type.ObjectHash());
            const FieldDesc* only = info != nullptr ? FindField(*info, kElementKey) : nullptr;
            if (only != nullptr) {
                _scopes.back().type = only->type;
                _scopes.back().value = *value;
                return true;
            }
            ReportError({}, "the argument takes a table");
        } else {
            _scopes.back().value = *value;
            return true;
        }
        CloseScope();
        return false;
    }

    bool ScriptArgumentReader::ReadNodeLink(StringView name, SceneNode*& outNode) {
        const HeldValues held(_values);
        const ScriptValue value = Find(name);
        if (std::holds_alternative<std::monostate>(value)) {
            return false;
        }
        const NodeId* id = std::get_if<NodeId>(&value);
        if (id == nullptr) {
            ReportError(name, "the argument takes a node");
            return false;
        }
        SceneNode* const node = _host._links != nullptr ? _host._links->FindNode(*id) : nullptr;
        if (node == nullptr) {
            ReportError(name, "the node is gone");
            return false;
        }
        outNode = node;
        return true;
    }

    bool ScriptArgumentReader::ReadComponentLink(StringView name, StringView /*typeName*/, IComponent*& outComponent) {
        const HeldValues held(_values);
        const ScriptValue value = Find(name);
        if (std::holds_alternative<std::monostate>(value)) {
            return false;
        }
        const ScriptHandle* handle = std::get_if<ScriptHandle>(&value);
        if (handle == nullptr) {
            ReportError(name, "the argument takes a component");
            return false;
        }
        const TypeDesc* declared = TypeOfKey(name);
        const auto component = _host.ComponentOf(*handle, declared == nullptr || !Unwrapped(*declared).constPointee);
        if (!component) {
            ReportError(name, component.error().message);
            return false;
        }
        outComponent = *component;
        return true;
    }

    bool ScriptArgumentReader::HasKey(StringView name) const {
        if (InMath()) {
            return FindComponent(name).has_value();
        }
        const HeldValues held(_values);
        // A refusal of the binding is something there: the read of it reports it
        const auto value = Lookup(name);
        return !value || !std::holds_alternative<std::monostate>(*value);
    }

    void ScriptArgumentReader::FinishLoad() {
        if (_arguments.size() > _method.params.size()) {
            ReportError({}, Format("too many arguments: the method takes {}, got {}", _method.params.size(), _arguments.size()));
        }
    }

    void ScriptArgumentReader::AddError(StringView path, StringView message, int32_t line) {
        if (_scopes.empty()) {
            StoreError(_errors, path, message, line);
            return;
        }
        String full = ScopePath();
        // A value that is no table answers to a key that is no part of its path
        const bool itself = _scopes.back().kind == ScriptScopeKind::Single && path == kElementKey;
        if (!path.empty() && !itself) {
            if (path.front() != '[') {
                full += '.';
            }
            full.append(path.data(), path.size());
        }
        StoreError(_errors, full, message, line);
    }

    const ScriptValue* ScriptArgumentReader::FindArgument(StringView name) const {
        const size_t count = _arguments.size() < _method.params.size() ? _arguments.size() : _method.params.size();
        for (size_t i = 0; i < count; ++i) {
            if (_method.params[i].name == name) {
                return std::holds_alternative<std::monostate>(_arguments[i]) ? nullptr : &_arguments[i];
            }
        }
        return nullptr;
    }

    const TypeDesc* ScriptArgumentReader::TypeOfKey(StringView name) const {
        if (_scopes.empty()) {
            for (const ParamDesc& param : _method.params) {
                if (param.name == name) {
                    return param.type;
                }
            }
            return nullptr;
        }
        const Scope& top = _scopes.back();
        if (top.kind == ScriptScopeKind::Struct) {
            const FieldDesc* field = FindField(*top.info, name);
            return field != nullptr ? field->type : nullptr;
        }
        return top.kind == ScriptScopeKind::Single && name == kElementKey ? top.type : nullptr;
    }

    std::expected<ScriptValue, ScriptError> ScriptArgumentReader::Lookup(StringView name) const {
        if (_scopes.empty()) {
            const ScriptValue* argument = FindArgument(name);
            return argument != nullptr ? *argument : ScriptValue{};
        }
        const Scope& top = _scopes.back();
        if (top.kind == ScriptScopeKind::Struct) {
            const TypeDesc* type = TypeOfKey(name);
            if (type != nullptr) {
                return _values->Field(top.table, name, MathTypeOf(Unwrapped(*type)));
            }
        } else if (top.kind == ScriptScopeKind::Single && name == kElementKey) {
            return top.value;
        }
        return ScriptValue{};
    }

    ScriptValue ScriptArgumentReader::Find(StringView name) {
        auto value = Lookup(name);
        if (!value) {
            ReportError(name, value.error().message);
            return ScriptValue{};
        }
        return *value;
    }

    Optional<PropertyValue> ScriptArgumentReader::FindComponent(StringView name) const {
        ComponentPick pick(name);
        VisitMathValue(_scopes.back().value, [&pick](const auto& math) { math.Serialize(pick); });
        return pick.Take();
    }

    bool ScriptArgumentReader::Open(const TypeDesc& declared, const ScriptValue& value, Scope scope) {
        if (_scopes.full()) {
            ReportError(scope.name, "the tables are nested too deep");
            return false;
        }
        _scopes.push_back(scope);
        Scope& top = _scopes.back();
        if (const Optional<MathType> math = MathTypeOf(declared)) {
            if (MathTypeOfValue(value) == math) {
                top.kind = ScriptScopeKind::Math;
                top.value = value;
                return true;
            }
            ReportError({}, Format("the argument takes a {}", EnumUtils<MathType>::ToString(*math)));
        } else if (declared.kind == TypeKind::Object) {
            if (OpenStruct(declared, value)) {
                return true;
            }
        } else if (declared.kind == TypeKind::List) {
            const ScriptTable* table = std::get_if<ScriptTable>(&value);
            if (table == nullptr || _values == nullptr) {
                ReportError({}, "the argument takes a list");
            } else if (CheckDepth()) {
                const auto size = _values->Size(*table);
                if (!size) {
                    ReportError({}, size.error().message);
                } else if (!declared.resizable && *size > declared.capacity) {
                    // The loader of an array would pass over the rest
                    ReportError({}, Format("the argument takes at most {} elements, got {}", declared.capacity, *size));
                } else if (*size > kMaxElements - _elements) {
                    ReportError({}, Format("the lists of one call hold more than {} elements", kMaxElements));
                } else {
                    _elements += *size;
                    ++_depth;
                    top.kind = ScriptScopeKind::List;
                    top.table = *table;
                    top.type = declared.element;
                    top.count = *size;
                    return true;
                }
            }
        } else {
            ReportError({}, "the argument takes no object");
        }
        _scopes.pop_back();
        return false;
    }

    bool ScriptArgumentReader::OpenStruct(const TypeDesc& type, const ScriptValue& value) {
        const ScriptTable* table = std::get_if<ScriptTable>(&value);
        const TypeInfo* info = _host._registry.Find(type.ObjectHash());
        if (table == nullptr || info == nullptr || _values == nullptr) {
            ReportError({}, "the argument takes a table");
            return false;
        }
        if (!CheckDepth() || !CheckKeys(*table, *info)) {
            return false;
        }
        ++_depth;
        Scope& top = _scopes.back();
        top.kind = ScriptScopeKind::Struct;
        top.table = *table;
        top.info = info;
        return true;
    }

    bool ScriptArgumentReader::CheckKeys(ScriptTable table, const TypeInfo& info) {
        bool known = true;
        const auto visited = _values->Keys(table, [this, &info, &known](StringView key) {
            known = FindField(info, key) != nullptr;
            if (!known) {
                Vector<String> names;
                for (const FieldRef& field : _host._registry.AllFields(info)) {
                    names.emplace_back(field.field->name.data(), field.field->name.size());
                }
                String path = ScopePath();
                path += '.';
                path += QuotableValue(key);
                // The text `ArgumentMessage` turns into "Unknown argument"
                ReportError({}, Format("Unknown key '{}'{}", path, MakeDidYouMeanHint(key, {&names})));
            }
            return known;
        });
        if (!visited) {
            ReportError({}, visited.error().message);
        }
        return known && visited.has_value();
    }

    bool ScriptArgumentReader::CheckDepth() {
        if (_depth >= kMaxDepth) {
            ReportError({}, Format("the tables are nested more than {} deep", kMaxDepth));
            return false;
        }
        return true;
    }

    const FieldDesc* ScriptArgumentReader::FindField(const TypeInfo& info, StringView name) const {
        for (const TypeInfo* type = &info; type != nullptr; type = type->parentHash != 0 ? _host._registry.Find(type->parentHash) : nullptr) {
            for (const FieldDesc& field : type->fields) {
                if (field.name == name) {
                    return &field;
                }
            }
        }
        return nullptr;
    }

    void ScriptArgumentReader::CloseScope() {
        if (_scopes.empty()) {
            return;
        }
        const ScriptScopeKind kind = _scopes.back().kind;
        const size_t mark = _scopes.back().mark;
        if (kind == ScriptScopeKind::Struct || kind == ScriptScopeKind::List) {
            --_depth;
        }
        _scopes.pop_back();
        if (_values != nullptr) {
            _values->Release(mark);
        }
    }

    String ScriptArgumentReader::ScopePath() const {
        String path;
        for (const Scope& scope : _scopes) {
            if (scope.element) {
                path += Format("[{}]", scope.index);
            } else {
                if (!path.empty()) {
                    path += '.';
                }
                path.append(scope.name.data(), scope.name.size());
            }
        }
        return path;
    }

    bool ScriptArgumentReader::CountText(StringView name, size_t length) {
        if (_scopes.empty()) {
            return true;
        }
        if (length > kMaxTableTextBytes - _textBytes) {
            ReportError(name, "the texts in the tables of one call are too long together");
            return false;
        }
        _textBytes += length;
        return true;
    }

    template <typename T>
    bool ScriptArgumentReader::ReadNumber(StringView name, T& outValue) {
        Optional<PropertyValue> scalar;
        if (InMath()) {
            scalar = FindComponent(name);
            if (!scalar) {
                return false;
            }
        } else {
            const HeldValues held(_values);
            const ScriptValue value = Find(name);
            if (std::holds_alternative<std::monostate>(value)) {
                return false;
            }
            if constexpr (std::is_same_v<T, uint64_t>) {
                const TypeDesc* declared = TypeOfKey(name);
                if (declared != nullptr && Unwrapped(*declared).nodeId) {
                    const NodeId* id = std::get_if<NodeId>(&value);
                    if (id == nullptr) {
                        ReportError(name, "the argument takes a node");
                        return false;
                    }
                    outValue = id->value;
                    return true;
                }
            }
            scalar = ToPropertyValue(value);
            if (!scalar) {
                ReportError(name, "the argument takes a scalar");
                return false;
            }
        }
        const auto converted = ConvertLeaf<T>(*scalar, "argument");
        if (!converted) {
            ReportError(name, converted.error().reason);
            return false;
        }
        outValue = *converted;
        return true;
    }

    // The inline overrides of the header call ReadNumber in every unit that emits the vtable (MSVC: each one that constructs the reader),
    // so each type is instantiated here once; the implicit instantiation of this unit is not exported
    template bool ScriptArgumentReader::ReadNumber(StringView, bool&);
    template bool ScriptArgumentReader::ReadNumber(StringView, int8_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, uint8_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, int16_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, uint16_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, int32_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, uint32_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, int64_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, uint64_t&);
    template bool ScriptArgumentReader::ReadNumber(StringView, float&);
    template bool ScriptArgumentReader::ReadNumber(StringView, double&);

}  // namespace BECore
