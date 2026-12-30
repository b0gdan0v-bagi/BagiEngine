#include "ScriptHost.h"

#include <BECore/Control/ReflectionControl.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scripting/ScriptArgumentReader.h>
#include <BECore/Scripting/ScriptResultWriter.h>
#include <BECore/Scripting/ScriptTurn.h>
#include <BECore/UI/UIThemes.h>
#include <cmath>

namespace BECore {

    namespace {

        std::unexpected<ScriptError> Refuse(ScriptStatus code, String message) {
            return std::unexpected(ScriptError{code, std::move(message)});
        }

        /// The library's refusal under the same name
        std::unexpected<ScriptError> Refuse(PropertyError error) {
            return Refuse(ScriptStatusOf(error.code), std::move(error.message));
        }

        /// The refusal of a write, under `limit_exceeded` when it is the budget of new texts that refused it
        std::unexpected<ScriptError> RefuseWrite(PropertyError error, InternBudget& budget) {
            auto refusal = Refuse(std::move(error));
            if (std::exchange(budget.refused, false)) {
                refusal.error().code = ScriptStatus::limit_exceeded;
            }
            return refusal;
        }

        std::unexpected<ScriptError> RefusePath(ScriptStatus code, StringView path, StringView reason) {
            return Refuse(code, Format("path '{}': {}", ShownName(path), reason));
        }

        std::unexpected<ScriptError> RefuseValue(StringView path) {
            return RefusePath(ScriptStatus::unsupported_type, path, "no value, a handle, a node and a table cannot be written");
        }

        /// Why a math value does not go where @p path leads: what a read of the path says, or a mismatch with the leaf it gives
        std::unexpected<ScriptError> RefuseMath(TypedRef object, StringView path) {
            auto read = GetProperty(object, path);
            if (!read) {
                return Refuse(std::move(read.error()));
            }
            return RefusePath(ScriptStatus::type_mismatch, path, "the field does not take a math value");
        }

        ScriptValue ReadMath(MathType type, const void* address) {
            switch (type) {
                case MathType::Vec2:
                    return *static_cast<const Vec2*>(address);
                case MathType::Vec3:
                    return *static_cast<const Vec3*>(address);
                case MathType::Vec4:
                    return *static_cast<const Vec4*>(address);
                case MathType::IVec2:
                    return *static_cast<const IVec2*>(address);
                case MathType::Quat:
                    return *static_cast<const Quat*>(address);
                case MathType::Rect:
                    return *static_cast<const Rect*>(address);
                case MathType::Color:
                    return *static_cast<const Color*>(address);
                case MathType::Vec2d:
                    return *static_cast<const Vec2d*>(address);
                case MathType::Vec3d:
                    return *static_cast<const Vec3d*>(address);
                case MathType::Vec4d:
                    return *static_cast<const Vec4d*>(address);
                case MathType::Quatd:
                    return *static_cast<const Quatd*>(address);
            }
            return {};
        }

        bool IsUIColor(const TypeDesc& type) {
            return SameType(DescribeType<UIColor>(), type);
        }

        /// A token's channels are asked of the theme, not taken from the field: an element not drawn since the theme changed, or ever, still holds old ones
        ScriptValue ReadColor(UIColor color) {
            CoreManager::GetUIThemes().Resolve(color);
            return ScriptColor{color, color.token.ToStringView()};
        }

        /// Takes the components a math value writes of itself and keeps the first that a field of these attributes refuses
        class ComponentCheck {
        public:
            explicit ComponentCheck(const FieldAttributes& attributes) : _attributes(attributes) {}

            template <typename T>
            void WriteAttribute(StringView /*name*/, T component) {
                if (_refusal) {
                    return;
                }
                if constexpr (std::is_floating_point_v<T>) {
                    if (!std::isfinite(component)) {
                        _refusal = LeafRefusal{PropertyErrorCode::out_of_range, "the number is not finite"};
                        return;
                    }
                }
                if (const auto inside = CheckLeafRange(_attributes, static_cast<double>(component)); !inside) {
                    _refusal = inside.error();
                }
            }

            [[nodiscard]] const Optional<LeafRefusal>& Refusal() const {
                return _refusal;
            }

        private:
            const FieldAttributes& _attributes;
            Optional<LeafRefusal> _refusal;
        };

        /// The name a path starts with
        StringView FirstSegment(StringView path) {
            return path.substr(0, path.find_first_of(".["));
        }

        /// Longer field names are still passed on, over the heap
        constexpr size_t kFieldNameCapacity = 64;

        std::unexpected<ScriptError> RefuseType(const TypedRef& object, const CompiledPath& compiled, StringView path) {
            return Refuse(ScriptStatus::type_mismatch, Format("path '{}': the object is a '{}', the property was resolved for '{}'", ShownName(path), object.type->Name(), compiled.root->Name()));
        }

    }  // namespace

    std::expected<ScriptHandle, ScriptError> ScriptHost::Root(StringView name) {
        const ControlRoot* root = _roots.Find(name);
        if (root == nullptr) {
            return Refuse(ScriptStatus::unknown_root, Format("there is no root '{}'", ShownName(name)));
        }
        if (!(root->resolve ? root->resolve() : TypedRef{})) {
            return Refuse(ScriptStatus::no_object, Format("the root '{}' has no object now", ShownName(name)));
        }
        if (const auto found = _rootSlots.find(name); found != _rootSlots.end()) {
            return HandleOf(found->second);
        }
        const uint32_t index = AllocateSlot();
        _slots[index].kind = ScriptSlotKind::Root;
        _slots[index].name.assign(name.data(), name.size());
        _rootSlots.emplace(_slots[index].name, index);
        return HandleOf(index);
    }

    std::expected<ScriptHandle, ScriptError> ScriptHost::Attach(TypedRef object, bool allowInterning) {
        if (!object) {
            return Refuse(ScriptStatus::no_object, "there is no object to attach");
        }
        const uint32_t index = AllocateSlot();
        _slots[index].kind = ScriptSlotKind::Attached;
        _slots[index].object = object;
        _slots[index].allowInterning = allowInterning;
        return HandleOf(index);
    }

    std::expected<ScriptHandle, ScriptError> ScriptHost::Follow(IntrusivePtr<IScriptObject> object, bool allowInterning) {
        if (!object || !object->Resolve()) {
            return Refuse(ScriptStatus::no_object, "there is no object to follow");
        }
        const uint32_t index = AllocateSlot();
        _slots[index].kind = ScriptSlotKind::Followed;
        _slots[index].followed = std::move(object);
        _slots[index].allowInterning = allowInterning;
        return HandleOf(index);
    }

    std::expected<void, ScriptError> ScriptHost::Detach(ScriptHandle handle) {
        if (!IsAlive(handle)) {
            return Refuse(ScriptStatus::stale_handle, "the handle is of no live object");
        }
        Release(handle.slot);
        return {};
    }

    std::expected<ScriptHandle, ScriptError> ScriptHost::Child(ScriptHandle parent, StringView path) {
        const auto target = Resolve(parent);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (path.empty()) {
            return parent;
        }
        for (const uint32_t child : _slots[parent.slot].children) {
            if (StringView(_slots[child].name) == path) {
                if (const auto resolved = ResolveChildSlot(child); !resolved) {
                    return std::unexpected(resolved.error());
                }
                return HandleOf(child);
            }
        }
        auto found = ResolveObject(target->object, path, _registry);
        if (!found) {
            return Refuse(std::move(found.error()));
        }
        const uint32_t index = AllocateSlot();
        Slot& slot = _slots[index];
        slot.kind = ScriptSlotKind::Child;
        slot.name.assign(path.data(), path.size());
        slot.parent = parent.slot;
        slot.parentType = target->object.type;
        slot.type = found->object.type;
        slot.offset = static_cast<size_t>(static_cast<const char*>(found->object.object) - static_cast<const char*>(target->object.object));
        slot.readOnly = found->readOnly;
        slot.hidden = found->hidden;
        _slots[parent.slot].children.push_back(index);
        return HandleOf(index);
    }

    std::expected<const TypeInfo*, ScriptError> ScriptHost::TypeOf(ScriptHandle handle) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        return target->object.type;
    }

    std::expected<ScriptPropertyId, ScriptError> ScriptHost::ResolveProperty(const TypeInfo& type, StringView path) {
        if (const Optional<uint32_t> found = FindProperty(type, path)) {
            return ScriptPropertyId{*found};
        }
        if (_properties.size() >= kMaxCachedProperties) {
            return RefusePath(ScriptStatus::too_many_paths, path, "the host holds as many properties as it keeps, use the path");
        }
        auto compiled = CompilePath(type, path, _registry);
        if (!compiled) {
            return Refuse(std::move(compiled.error()));
        }
        return ScriptPropertyId{KeepProperty(type, path, std::move(*compiled))};
    }

    Optional<MathType> ScriptHost::MathTypeAt(const TypeInfo& type, StringView path) {
        CachedProperty local;
        const CachedProperty* property = Compiled(type, path, local);
        if (property == nullptr || !property->compiled.IsFixed()) {
            return std::nullopt;
        }
        return MathTypeOf(*property->compiled.type);
    }

    std::expected<ScriptValue, ScriptError> ScriptHost::Get(ScriptHandle handle, ScriptPropertyId property) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (property.index >= _properties.size()) {
            return Refuse(ScriptStatus::not_found, "there is no property of that id");
        }
        return GetValue(handle, *target, *_properties[property.index]);
    }

    std::expected<ScriptValue, ScriptError> ScriptHost::Get(ScriptHandle handle, StringView path) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        CachedProperty local;
        if (CachedProperty* property = Compiled(*target->object.type, path, local)) {
            return GetValue(handle, *target, *property);
        }
        // No fixed part: a bad path, or a member of a math value, which the read by name reaches
        return FromRead(target->object, path, GetProperty(target->object, path));
    }

    std::expected<void, ScriptError> ScriptHost::Set(ScriptHandle handle, ScriptPropertyId property, const ScriptValue& value) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (property.index >= _properties.size()) {
            return Refuse(ScriptStatus::not_found, "there is no property of that id");
        }
        return SetValue(*target, *_properties[property.index], value);
    }

    std::expected<void, ScriptError> ScriptHost::Set(ScriptHandle handle, StringView path, const ScriptValue& value) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        CachedProperty local;
        if (CachedProperty* property = Compiled(*target->object.type, path, local)) {
            return SetValue(*target, *property, value);
        }

        // The attributes under the handle's object are the visitor's to check, those on the way to it are the handle's
        if (target->object.isConst) {
            return RefusePath(ScriptStatus::read_only, path, "the object is const");
        }
        if (target->hidden) {
            return RefusePath(ScriptStatus::hidden, path, "a hidden field cannot be written");
        }
        if (target->readOnly) {
            return RefusePath(ScriptStatus::read_only, path, "the field is read-only");
        }
        if (std::holds_alternative<ScriptColor>(value)) {
            return WriteColorAt(*target, target->object, path, value);
        }
        if (MathTypeOfValue(value)) {
            return RefuseMath(target->object, path);
        }
        const Optional<PropertyValue> converted = ToPropertyValue(value);
        if (!converted) {
            return RefuseValue(path);
        }
        if (auto written = SetProperty(target->object, path, *converted, SetOptions{target->allowInterning, &_internBudget}); !written) {
            // A leaf write is refused so at a struct, and a UI colour is one that is written whole
            if (written.error().code == PropertyErrorCode::not_a_value) {
                return WriteColorAt(*target, target->object, path, value);
            }
            return RefuseWrite(std::move(written.error()), _internBudget);
        }
        NotifyWritten(*target, path);
        return {};
    }

    std::expected<ScriptValue, ScriptError> ScriptHost::Call(ScriptHandle handle, StringView method, Span<const ScriptValue> arguments, IScriptValues* values, ISerializer* result) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        const MethodRef found = _registry.FindMethod(*target->object.type, method);
        if (!found) {
            return Refuse(ScriptStatus::unknown_method, Format("type '{}' has no method '{}'", target->object.type->Name(), ShownName(method)));
        }
        const MethodDesc& desc = *found.method;
        if (!desc.callable || desc.invoke == nullptr) {
            return Refuse(ScriptStatus::not_callable, Format("method '{}' cannot be called by name", desc.name));
        }
        // Before the call: the method must not run and lose what it gives
        const MethodFacts facts = FactsOf(desc);
        if (!facts.shape.carried) {
            return Refuse(ScriptStatus::unsupported_type, Format("method '{}' takes or gives a value that a script does not carry", desc.name));
        }
        if (facts.shape.takesTables && values == nullptr) {
            return Refuse(ScriptStatus::unsupported_type, Format("method '{}' takes a struct or a list, and this call gives no tables", desc.name));
        }
        if (facts.shape.givesTable && result == nullptr) {
            return Refuse(ScriptStatus::unsupported_type, Format("method '{}' gives a struct or a list, and this call takes none", desc.name));
        }
        if (facts.shape.needsLinks && _links == nullptr) {
            return Refuse(ScriptStatus::unsupported_type, Format("method '{}' takes or gives a node or a component, and this host has none", desc.name));
        }
        if (!desc.isConst && target->hidden) {
            return Refuse(ScriptStatus::hidden, Format("method '{}' changes the object, and the object is hidden", desc.name));
        }
        if (!desc.isConst && target->readOnly) {
            return Refuse(ScriptStatus::read_only, Format("method '{}' changes the object, and the object is read-only", desc.name));
        }
        if (!target->allowInterning && facts.interns) {
            return Refuse(ScriptStatus::interning, Format("method '{}' takes a PoolString: it interns the text and the pool never frees", desc.name));
        }

        // Both are of this call alone: the method may call back into the host
        ScriptArgumentReader reader(*this, desc, arguments, values);
        ScriptResultWriter writer(*desc.result, _scratch, _links);
        ISerializer& sink = facts.shape.givesTable ? *result : static_cast<ISerializer&>(writer);
        if (const auto ran = CallMethod(target->object, method, reader, sink, _registry); !ran) {
            const ScriptStatus code = std::exchange(_internBudget.refused, false) ? ScriptStatus::limit_exceeded : ScriptStatusOf(ran.error().status);
            return Refuse(code, ran.error().message);
        }
        return writer.Value();
    }

    ScriptHost::MethodFacts ScriptHost::FactsOf(const MethodDesc& method) {
        const auto found = _methods.find(&method);
        if (found != _methods.end()) {
            return found->second;
        }
        const MethodFacts facts{ScriptShapeOf(method, _registry), MethodInterns(method, _registry)};
        _methods.emplace(&method, facts);
        return facts;
    }

    std::expected<IComponent*, ScriptError> ScriptHost::ComponentOf(ScriptHandle handle, bool writes) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        const TypeInfo* component = _registry.Find(IComponent::GetStaticTypeMeta().typeHash);
        const TypedRef base = component != nullptr ? target->object.Base(*component, _registry) : TypedRef{};
        if (!base) {
            return Refuse(ScriptStatus::type_mismatch, "the object is no component");
        }
        if (writes && (target->object.isConst || target->readOnly || target->hidden)) {
            return Refuse(ScriptStatus::read_only, "the component is read-only or hidden, and the method may change it");
        }
        return static_cast<IComponent*>(base.object);
    }

    std::expected<ScriptValue, ScriptError> ScriptHost::GetValue(ScriptHandle handle, const Target& target, CachedProperty& property) {
        const CompiledPath& compiled = property.compiled;
        const TypedRef base = CompiledBaseOf(compiled, target.object, _registry);
        if (!base) {
            return RefuseType(target.object, compiled, property.path);
        }

        if (compiled.IsFixed()) {
            const TypeDesc& type = *compiled.type;
            const char* address = static_cast<const char*>(base.ConstAddress()) + compiled.offset;
            if (IsUIColor(type)) {
                return ReadColor(*reinterpret_cast<const UIColor*>(address));
            }
            if (const Optional<MathType> math = MathTypeOf(type)) {
                return ReadMath(*math, address);
            }
            switch (type.kind) {
                case TypeKind::String:
                    if (type.interns) {
                        return ScriptValue(reinterpret_cast<const PoolString*>(address)->ToStringView());
                    }
                    if (type.isEngineString) {
                        const String& text = *reinterpret_cast<const String*>(address);
                        return ScriptValue(StringView(text.data(), text.size()));
                    }
                    break;
                case TypeKind::Object:
                    if (_registry.Find(type.ObjectHash()) != nullptr) {
                        const auto child = Child(handle, property.path);
                        if (!child) {
                            return std::unexpected(child.error());
                        }
                        return ScriptValue(*child);
                    }
                    break;
                case TypeKind::List:
                case TypeKind::Map:
                case TypeKind::Pointer:
                case TypeKind::Node:
                case TypeKind::Component:
                    return RefusePath(ScriptStatus::not_a_value, property.path, "a list, a map or a pointer is not a value: name one of its members");
                default:
                    break;
            }
        }

        if (property.endsAtColor) {
            ScriptValue color;
            const auto take = [&color](void* value) { color = ReadColor(*static_cast<const UIColor*>(value)); };
            if (AccessCompiled(compiled, base, FieldTypeId::Of<UIColor>(), false, take, _registry)) {
                return color;
            }
            // A list of several classes may hold another kind at the same path
            property.endsAtColor = false;
        }
        auto read = FromRead(base, property.path, ReadCompiled(compiled, base, _registry));
        if (read && std::holds_alternative<ScriptColor>(*read)) {
            property.endsAtColor = true;
        }
        return read;
    }

    std::expected<void, ScriptError> ScriptHost::SetValue(const Target& target, CachedProperty& property, const ScriptValue& value) {
        const CompiledPath& compiled = property.compiled;
        const TypedRef base = CompiledBaseOf(compiled, target.object, _registry);
        if (!base) {
            return RefuseType(target.object, compiled, property.path);
        }

        // Before any way of writing: what a write continues with sees only the attributes under the object it is given
        if (base.isConst) {
            return RefusePath(ScriptStatus::read_only, property.path, "the object is const");
        }
        if (target.hidden || compiled.hidden) {
            return RefusePath(ScriptStatus::hidden, property.path, "a hidden field cannot be written");
        }
        if (target.readOnly || compiled.readOnly) {
            return RefusePath(ScriptStatus::read_only, property.path, "the field is read-only");
        }

        if (compiled.IsFixed() && IsUIColor(*compiled.type)) {
            UIColor& color = *reinterpret_cast<UIColor*>(static_cast<char*>(base.object) + compiled.offset);
            auto written = WriteColor(target.allowInterning, property.path, color, value);
            if (written) {
                NotifyWritten(target, property.path);
            }
            return written;
        }
        // A math value is refused by what stands at the path, which the ordinary way says
        if (property.endsAtColor && !MathTypeOfValue(value)) {
            std::expected<void, ScriptError> written;
            const auto write = [&](void* color) { written = WriteColor(target.allowInterning, property.path, *static_cast<UIColor*>(color), value); };
            const auto reached = AccessCompiled(compiled, base, FieldTypeId::Of<UIColor>(), true, write, _registry);
            if (reached) {
                if (written) {
                    NotifyWritten(target, property.path);
                }
                return written;
            }
            // A protected colour is still a colour; the ordinary way words its refusal
            const PropertyErrorCode code = reached.error().code;
            property.endsAtColor = code == PropertyErrorCode::read_only || code == PropertyErrorCode::hidden;
        }
        const auto writeColor = [&]() {
            auto written = WriteColorAt(target, base, property.path, value);
            if (written) {
                property.endsAtColor = true;
            }
            return written;
        };
        if (std::holds_alternative<ScriptColor>(value)) {
            return writeColor();
        }

        if (compiled.IsFixed() && MathTypeOf(*compiled.type) == MathType::Quat) {
            const auto turn = ReadScriptTurn(value);
            if (!turn) {
                return RefusePath(ScriptStatus::out_of_range, property.path, turn.error().reason);
            }
            if (*turn) {
                return SetValue(target, property, ScriptValue(**turn));
            }
        }

        const Optional<MathType> math = MathTypeOfValue(value);
        if (math) {
            const Optional<MathType> field = compiled.IsFixed() ? MathTypeOf(*compiled.type) : std::nullopt;
            if (!field) {
                return RefuseMath(base, property.path);
            }
            if (*field != *math) {
                return RefusePath(ScriptStatus::type_mismatch, property.path, "the field is a math value of another type");
            }
            char* address = static_cast<char*>(base.object) + compiled.offset;
            Optional<LeafRefusal> refusal;
            VisitMathValue(value, [&](const auto& given) {
                ComponentCheck check(compiled.leaf);
                given.Serialize(check);
                refusal = check.Refusal();
                if (!refusal) {
                    *reinterpret_cast<std::remove_cvref_t<decltype(given)>*>(address) = given;
                }
            });
            if (refusal) {
                return RefusePath(ScriptStatusOf(refusal->code), property.path, refusal->reason);
            }
            NotifyWritten(target, property.path);
            return {};
        }

        const Optional<PropertyValue> converted = ToPropertyValue(value);
        if (!converted) {
            return RefuseValue(property.path);
        }
        if (auto written = WriteCompiled(compiled, base, *converted, SetOptions{target.allowInterning, &_internBudget}, _registry); !written) {
            if (written.error().code == PropertyErrorCode::not_a_value) {
                return writeColor();
            }
            return RefuseWrite(std::move(written.error()), _internBudget);
        }
        NotifyWritten(target, property.path);
        return {};
    }

    std::expected<void, ScriptError> ScriptHost::WriteColor(bool allowInterning, StringView path, UIColor& color, const ScriptValue& value) {
        Optional<ScriptError> refusal;
        // The pool never frees: a name it does not hold yet goes in only where interning is allowed, under the budget
        const auto tokenName = [this, allowInterning, path, &refusal](StringView name) -> Optional<PoolString> {
            if (!allowInterning && !PoolString::Find(name)) {
                refusal = RefusePath(ScriptStatus::interning, path, "a new token name would be interned, and the pool never frees").error();
                return std::nullopt;
            }
            auto made = InternName(name);
            if (!made) {
                refusal = std::move(made.error());
                return std::nullopt;
            }
            return *made;
        };

        UIColor written;
        if (const StringView* text = std::get_if<StringView>(&value)) {
            const auto parsed = UIText::ParseColorRef(*text, tokenName);
            if (!parsed) {
                if (refusal) {
                    return std::unexpected(std::move(*refusal));
                }
                return RefusePath(ScriptStatus::out_of_range, path, Format("'{}' is no colour: write \"#RRGGBB[AA]\", \"r,g,b,a\" or \"@token\"", ShownName(*text)));
            }
            written = parsed->token.Empty() ? UIColor(parsed->color) : UIColor::FromToken(parsed->token);
        } else if (const ScriptColor* whole = std::get_if<ScriptColor>(&value)) {
            if (whole->token.empty()) {
                written = UIColor(whole->color);
            } else {
                if (!UIThemes::IsValidToken(whole->token)) {
                    return RefusePath(ScriptStatus::out_of_range, path, Format("'{}' is no token name", ShownName(whole->token)));
                }
                const Optional<PoolString> name = tokenName(whole->token);
                if (!name) {
                    return std::unexpected(std::move(*refusal));
                }
                written = UIColor::FromToken(*name);
            }
        } else if (std::holds_alternative<std::monostate>(value) || std::holds_alternative<ScriptHandle>(value)) {
            return RefuseValue(path);
        } else {
            return RefusePath(ScriptStatus::type_mismatch, path, "a colour takes a text or a table of channels or of a token");
        }

        // At once: an element that has resolved at the current theme would keep the transparent channels of a new token
        CoreManager::GetUIThemes().Resolve(written);
        color = written;
        return {};
    }

    std::expected<void, ScriptError> ScriptHost::WriteColorAt(const Target& target, TypedRef object, StringView path, const ScriptValue& value) {
        std::expected<void, ScriptError> written;
        const auto write = [&](void* color) { written = WriteColor(target.allowInterning, path, *static_cast<UIColor*>(color), value); };
        if (auto reached = AccessValue(object, path, FieldTypeId::Of<UIColor>(), true, write); !reached) {
            return Refuse(std::move(reached.error()));
        }
        // After the walk: the owner that is told may change what the walk went through
        if (written) {
            NotifyWritten(target, path);
        }
        return written;
    }

    void ScriptHost::NotifyWritten(const Target& target, StringView path) {
        if (!target.followed) {
            return;
        }
        const StringView name = target.followedField.empty() ? FirstSegment(path) : target.followedField;
        // A copy: the owner may call back into the host, which moves the slots a child's way is kept in
        const FixedString<kFieldNameCapacity, true> field(name.data(), name.size());
        target.followed->OnWritten(StringView(field.data(), field.size()));
    }

    std::expected<ScriptValue, ScriptError> ScriptHost::FromRead(TypedRef object, StringView path, std::expected<PropertyValue, PropertyError> read) {
        if (!read) {
            if (read.error().code == PropertyErrorCode::not_a_value) {
                ScriptValue color;
                const auto take = [&color](void* value) { color = ReadColor(*static_cast<const UIColor*>(value)); };
                if (AccessValue(object, path, FieldTypeId::Of<UIColor>(), false, take)) {
                    return color;
                }
            }
            return Refuse(std::move(read.error()));
        }
        return std::visit(
            [this](auto& value) -> ScriptValue {
                using T = std::remove_cvref_t<decltype(value)>;
                if constexpr (std::is_same_v<T, String>) {
                    _scratch = std::move(value);
                    return ScriptValue(std::in_place_type<StringView>, _scratch.data(), _scratch.size());
                } else {
                    return ScriptValue(std::in_place_type<T>, value);
                }
            },
            *read);
    }

    bool ScriptHost::IsAlive(ScriptHandle handle) const {
        return handle.slot < _slots.size() && _slots[handle.slot].kind != ScriptSlotKind::Free && _slots[handle.slot].generation == handle.generation;
    }

    ScriptHandle ScriptHost::HandleOf(uint32_t index) const {
        return ScriptHandle{index, _slots[index].generation};
    }

    uint32_t ScriptHost::AllocateSlot() {
        if (!_freeSlots.empty()) {
            const uint32_t index = _freeSlots.back();
            _freeSlots.pop_back();
            return index;
        }
        _slots.emplace_back();
        return static_cast<uint32_t>(_slots.size() - 1);
    }

    void ScriptHost::Release(uint32_t index) {
        // Moved out: a child released below finds nothing to take itself out of
        const Vector<uint32_t> children = std::move(_slots[index].children);
        for (const uint32_t child : children) {
            Release(child);
        }

        Slot& slot = _slots[index];
        // Dropped on return: the object's destructor runs once the slot is free again
        const IntrusivePtr<IScriptObject> followed = std::move(slot.followed);
        if (slot.kind == ScriptSlotKind::Root) {
            _rootSlots.erase(slot.name);
        } else if (slot.kind == ScriptSlotKind::Child) {
            Vector<uint32_t>& siblings = _slots[slot.parent].children;
            for (size_t i = 0; i < siblings.size(); ++i) {
                if (siblings[i] == index) {
                    siblings.erase(siblings.begin() + i);
                    break;
                }
            }
        }
        const uint32_t next = slot.generation + 1;
        slot = Slot{};
        // 0 is the generation of no handle
        slot.generation = next != 0 ? next : 1;
        _freeSlots.push_back(index);
    }

    std::expected<ScriptHost::Target, ScriptError> ScriptHost::Resolve(ScriptHandle handle) {
        if (!IsAlive(handle)) {
            return Refuse(ScriptStatus::stale_handle, "the handle is of no live object");
        }
        const Slot& slot = _slots[handle.slot];
        switch (slot.kind) {
            case ScriptSlotKind::Root: {
                const ControlRoot* root = _roots.Find(slot.name);
                if (root == nullptr) {
                    return Refuse(ScriptStatus::unknown_root, Format("there is no root '{}'", ShownName(slot.name)));
                }
                const bool allowInterning = root->allowInterning;
                const TypedRef object = root->resolve ? root->resolve() : TypedRef{};
                if (!object) {
                    return Refuse(ScriptStatus::no_object, "the root has no object now");
                }
                return Target{object, false, false, allowInterning};
            }
            case ScriptSlotKind::Attached:
                return Target{slot.object, false, false, slot.allowInterning};
            case ScriptSlotKind::Followed: {
                Target target{{}, false, false, slot.allowInterning, slot.followed};
                target.object = target.followed->Resolve();
                if (!target.object) {
                    return Refuse(ScriptStatus::stale_handle, "the object of the handle is gone");
                }
                return target;
            }
            case ScriptSlotKind::Child:
                return ResolveChildSlot(handle.slot);
            case ScriptSlotKind::Free:
                break;
        }
        return Refuse(ScriptStatus::stale_handle, "the handle is of no live object");
    }

    std::expected<ScriptHost::Target, ScriptError> ScriptHost::ResolveChildSlot(uint32_t index) {
        auto target = Resolve(HandleOf(_slots[index].parent));
        if (!target) {
            return target;
        }
        Slot& slot = _slots[index];
        if (slot.parentType != target->object.type) {
            auto found = ResolveObject(target->object, slot.name, _registry);
            if (!found) {
                return Refuse(std::move(found.error()));
            }
            slot.parentType = target->object.type;
            slot.type = found->object.type;
            slot.offset = static_cast<size_t>(static_cast<const char*>(found->object.object) - static_cast<const char*>(target->object.object));
            slot.readOnly = found->readOnly;
            slot.hidden = found->hidden;
        }
        target->object = TypedRef{static_cast<char*>(target->object.object) + slot.offset, slot.type, target->object.isConst};
        target->readOnly = target->readOnly || slot.readOnly;
        target->hidden = target->hidden || slot.hidden;
        if (target->followed && target->followedField.empty()) {
            target->followedField = FirstSegment(slot.name);
        }
        return target;
    }

    Optional<uint32_t> ScriptHost::FindProperty(const TypeInfo& type, StringView path) const {
        const auto paths = _propertyIds.find(&type);
        if (paths == _propertyIds.end()) {
            return std::nullopt;
        }
        const auto found = paths->second.find(path);
        if (found == paths->second.end()) {
            return std::nullopt;
        }
        return found->second;
    }

    uint32_t ScriptHost::KeepProperty(const TypeInfo& type, StringView path, CompiledPath compiled) {
        const auto index = static_cast<uint32_t>(_properties.size());
        auto property = MakeUnique<CachedProperty>();
        property->path.assign(path.data(), path.size());
        property->compiled = std::move(compiled);
        _propertyIds[&type].emplace(property->path, index);
        _properties.push_back(std::move(property));
        return index;
    }

    ScriptHost::CachedProperty* ScriptHost::Compiled(const TypeInfo& type, StringView path, CachedProperty& local) {
        if (const Optional<uint32_t> found = FindProperty(type, path)) {
            return _properties[*found].get();
        }
        auto compiled = CompilePath(type, path, _registry);
        if (!compiled) {
            return nullptr;
        }
        if (_properties.size() < kMaxCachedProperties) {
            return _properties[KeepProperty(type, path, std::move(*compiled))].get();
        }
        local.path.assign(path.data(), path.size());
        local.compiled = std::move(*compiled);
        return &local;
    }

    std::expected<void, ScriptError> ScriptHost::Subscribe(ScriptHandle handle, StringView event, EventSubscriptions& subscriptions, EventSubscriptions::Handler handler) {
        const auto target = Resolve(handle);
        if (!target) {
            return std::unexpected(target.error());
        }
        if (target->hidden) {
            return Refuse(ScriptStatus::hidden, Format("event '{}': the object is hidden", ShownName(event)));
        }
        TypedRef object = target->object;
        object.isConst = object.isConst || target->readOnly;
        if (auto subscribed = subscriptions.Subscribe(object, event, std::move(handler), _registry); !subscribed) {
            return Refuse(ScriptStatusOf(subscribed.error().status), std::move(subscribed.error().message));
        }
        return {};
    }

    std::expected<PoolString, ScriptError> ScriptHost::InternName(StringView text) {
        if (!_internBudget.Take(text)) {
            _internBudget.refused = false;
            return Refuse(ScriptStatus::limit_exceeded, Format("the new names and texts of the scripts are spent: '{}' is not made", ShownName(text)));
        }
        return PoolString::Intern(text);
    }

}  // namespace BECore
