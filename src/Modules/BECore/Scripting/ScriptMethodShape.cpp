#include "ScriptMethodShape.h"

#include <BECore/Reflection/MathTypes.h>

namespace BECore {

    namespace {

        /// One direction of a signature: what is taken and what is given have different rules for a `const` link
        class TypeWalk {
        public:
            TypeWalk(const TypeRegistry& registry, bool given, ScriptMethodShape& shape) : _registry(registry), _given(given), _shape(shape) {}

            /// Whether a call carries @p type and everything in it
            bool Carries(const TypeDesc& type) {
                if (MathTypeOf(type)) {
                    return true;
                }
                switch (type.kind) {
                    case TypeKind::Bool:
                    case TypeKind::Int8:
                    case TypeKind::Int16:
                    case TypeKind::Int32:
                    case TypeKind::Int64:
                    case TypeKind::UInt8:
                    case TypeKind::UInt16:
                    case TypeKind::UInt32:
                    case TypeKind::UInt64:
                    case TypeKind::Float:
                    case TypeKind::Double:
                    case TypeKind::String:
                    case TypeKind::Enum:
                        return true;
                    case TypeKind::Optional:
                    case TypeKind::List:
                        return type.element != nullptr && Carries(*type.element);
                    case TypeKind::Node:
                    case TypeKind::Component:
                        _shape.needsLinks = true;
                        return !(_given && type.constPointee);
                    case TypeKind::Object:
                        return CarriesFields(type.ObjectHash());
                    default:
                        return false;
                }
            }

        private:
            bool CarriesFields(uint64_t hash) {
                const TypeInfo* info = _registry.Find(hash);
                if (info == nullptr) {
                    return false;
                }
                // A struct that is being walked answers for itself
                if (!_entered.insert(hash).second) {
                    return true;
                }
                for (const FieldRef& field : _registry.AllFields(*info)) {
                    if (field.field->type == nullptr || !Carries(*field.field->type)) {
                        return false;
                    }
                }
                return true;
            }

            const TypeRegistry& _registry;
            const bool _given;
            ScriptMethodShape& _shape;
            HashSet<uint64_t> _entered;
        };

        /// Whether a value of @p type is a table for a script
        bool IsTable(const TypeDesc& type) {
            const TypeDesc& value = type.kind == TypeKind::Optional ? *type.element : type;
            return value.kind == TypeKind::List || (value.kind == TypeKind::Object && !MathTypeOf(value));
        }

    }  // namespace

    ScriptMethodShape ScriptShapeOf(const MethodDesc& method, const TypeRegistry& registry) {
        ScriptMethodShape shape;
        TypeWalk taken(registry, false, shape);
        for (const ParamDesc& param : method.params) {
            shape.carried = shape.carried && taken.Carries(*param.type);
            shape.takesTables = shape.takesTables || IsTable(*param.type);
        }
        if (method.result->kind != TypeKind::Void) {
            TypeWalk given(registry, true, shape);
            shape.carried = shape.carried && given.Carries(*method.result);
            shape.givesTable = IsTable(*method.result);
        }
        return shape;
    }

}  // namespace BECore
