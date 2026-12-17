#include "ScriptArgumentReader.h"

#include <BECore/Reflection/LeafConvert.h>

namespace BECore {

    namespace {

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

    bool ScriptArgumentReader::Read(StringView name, String& outValue) {
        const ScriptValue* value = FindArgument(name);
        if (value == nullptr) {
            return false;
        }
        const StringView* text = std::get_if<StringView>(value);
        if (text == nullptr) {
            Fail(name, "the argument takes a string");
            return false;
        }
        outValue.assign(text->data(), text->size());
        return true;
    }

    bool ScriptArgumentReader::Read(StringView name, PoolString& outValue) {
        const ScriptValue* value = FindArgument(name);
        if (value == nullptr) {
            return false;
        }
        const StringView* text = std::get_if<StringView>(value);
        if (text == nullptr) {
            Fail(name, "the argument takes a string");
            return false;
        }
        if (!AcceptPoolStringLength(name, text->size())) {
            return false;
        }
        if (_internBudget != nullptr && !_internBudget->Take(*text)) {
            Fail(name, "the new texts this caller may add to the PoolString pool, which never frees, are spent");
            return false;
        }
        outValue = PoolString::Intern(*text);
        return true;
    }

    bool ScriptArgumentReader::BeginObject(StringView name) {
        const ScriptValue* value = _object == nullptr ? FindArgument(name) : nullptr;
        if (value == nullptr) {
            return false;
        }
        for (const ParamDesc& param : _method.params) {
            if (param.name != name) {
                continue;
            }
            const TypeDesc& type = param.type->kind == TypeKind::Optional ? *param.type->element : *param.type;
            const Optional<MathType> expected = MathTypeOf(type);
            if (!expected) {
                break;
            }
            if (MathTypeOfValue(*value) != expected) {
                Fail(name, Format("the argument takes a {}", EnumUtils<MathType>::ToString(*expected)));
                return false;
            }
            _object = value;
            _objectName = param.name;
            return true;
        }
        Fail(name, "the argument takes no object");
        return false;
    }

    void ScriptArgumentReader::EndObject() {
        _object = nullptr;
        _objectName = {};
    }

    bool ScriptArgumentReader::HasKey(StringView name) const {
        if (_object != nullptr) {
            return FindScalar(name).has_value();
        }
        return FindArgument(name) != nullptr;
    }

    void ScriptArgumentReader::FinishLoad() {
        if (_arguments.size() > _method.params.size()) {
            ReportError({}, Format("too many arguments: the method takes {}, got {}", _method.params.size(), _arguments.size()));
        }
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

    Optional<PropertyValue> ScriptArgumentReader::FindScalar(StringView name) const {
        if (_object != nullptr) {
            ComponentPick pick(name);
            VisitMathValue(*_object, [&pick](const auto& math) { math.Serialize(pick); });
            return pick.Take();
        }
        const ScriptValue* value = FindArgument(name);
        if (value == nullptr) {
            return std::nullopt;
        }
        return ToPropertyValue(*value);
    }

    void ScriptArgumentReader::Fail(StringView name, StringView reason) {
        if (_object != nullptr) {
            ReportError(Format("{}.{}", _objectName, name), reason);
        } else {
            ReportError(name, reason);
        }
    }

    template <typename T>
    bool ScriptArgumentReader::ReadNumber(StringView name, T& outValue) {
        const Optional<PropertyValue> value = FindScalar(name);
        if (!value) {
            // Not there is the loader's to report; a value that is no scalar is this one's
            if (_object == nullptr && FindArgument(name) != nullptr) {
                Fail(name, "the argument takes a scalar");
            }
            return false;
        }
        const auto converted = ConvertLeaf<T>(*value, "argument");
        if (!converted) {
            Fail(name, converted.error().reason);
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
