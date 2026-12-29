#include "ScriptResultWriter.h"

namespace BECore {

    namespace {

        /// Puts one component into a math value that reads itself
        template <typename T>
        class ComponentPut {
        public:
            ComponentPut(StringView name, T component) : _name(name), _component(component) {}

            template <typename TTarget>
            void ReadAttribute(StringView name, TTarget& out) const {
                if (name == _name) {
                    out = static_cast<TTarget>(_component);
                }
            }

        private:
            StringView _name;
            T _component;
        };

    }  // namespace

    void ScriptResultWriter::WriteAttribute(StringView /*name*/, StringView value) {
        _scratch.assign(value.data(), value.size());
        _value.emplace<StringView>(_scratch.data(), _scratch.size());
    }

    void ScriptResultWriter::WriteAttribute(StringView /*name*/, const PoolString& value) {
        _value.emplace<StringView>(value.ToStringView());
    }

    void ScriptResultWriter::WriteNodeLink(StringView /*name*/, const SceneNode* node) {
        if (node == nullptr || _links == nullptr) {
            return;
        }
        // A result with a `const` pointee is refused before the call (`ScriptShapeOf`), so what is written here was not `const`
        if (const Optional<NodeId> id = _links->HandOutNode(const_cast<SceneNode&>(*node))) {
            _value = *id;
        }
    }

    void ScriptResultWriter::WriteComponentLink(StringView /*name*/, const IComponent* component) {
        if (component == nullptr || _links == nullptr) {
            return;
        }
        if (const Optional<ScriptHandle> handle = _links->HandOutComponent(const_cast<IComponent&>(*component))) {
            _value = *handle;
        }
    }

    bool ScriptResultWriter::BeginObject(StringView /*name*/) {
        const TypeDesc& type = _type.kind == TypeKind::Optional ? *_type.element : _type;
        const Optional<MathType> math = MathTypeOf(type);
        if (!math || _inObject) {
            return false;
        }
        switch (*math) {
            case MathType::Vec2:
                _value.emplace<Vec2>();
                break;
            case MathType::Vec3:
                _value.emplace<Vec3>();
                break;
            case MathType::Vec4:
                _value.emplace<Vec4>();
                break;
            case MathType::IVec2:
                _value.emplace<IVec2>();
                break;
            case MathType::Quat:
                _value.emplace<Quat>();
                break;
            case MathType::Rect:
                _value.emplace<Rect>();
                break;
            case MathType::Color:
                _value.emplace<Color>();
                break;
            case MathType::Vec2d:
                _value.emplace<Vec2d>();
                break;
            case MathType::Vec3d:
                _value.emplace<Vec3d>();
                break;
            case MathType::Vec4d:
                _value.emplace<Vec4d>();
                break;
            case MathType::Quatd:
                _value.emplace<Quatd>();
                break;
        }
        _inObject = true;
        return true;
    }

    template <typename T>
    void ScriptResultWriter::Store(StringView name, T value) {
        if (_inObject) {
            ComponentPut<T> put(name, value);
            VisitMathValue(_value, [&put](auto& math) { math.Deserialize(put); });
        } else if constexpr (std::is_same_v<T, bool>) {
            _value.emplace<bool>(value);
        } else if constexpr (std::is_floating_point_v<T>) {
            _value.emplace<double>(static_cast<double>(value));
        } else if constexpr (std::is_signed_v<T>) {
            _value.emplace<int64_t>(static_cast<int64_t>(value));
        } else if (const TypeDesc& type = _type.kind == TypeKind::Optional ? *_type.element : _type; type.nodeId) {
            if (value != 0) {
                _value.emplace<NodeId>(NodeId{static_cast<uint64_t>(value)});
            }
        } else {
            _value.emplace<uint64_t>(static_cast<uint64_t>(value));
        }
    }

    // The inline overrides of the header call Store in every unit that emits the vtable (MSVC: each one that constructs the writer),
    // so each type is instantiated here once; the implicit instantiation of this unit is not exported
    template void ScriptResultWriter::Store(StringView, bool);
    template void ScriptResultWriter::Store(StringView, int8_t);
    template void ScriptResultWriter::Store(StringView, uint8_t);
    template void ScriptResultWriter::Store(StringView, int16_t);
    template void ScriptResultWriter::Store(StringView, uint16_t);
    template void ScriptResultWriter::Store(StringView, int32_t);
    template void ScriptResultWriter::Store(StringView, uint32_t);
    template void ScriptResultWriter::Store(StringView, int64_t);
    template void ScriptResultWriter::Store(StringView, uint64_t);
    template void ScriptResultWriter::Store(StringView, float);
    template void ScriptResultWriter::Store(StringView, double);

}  // namespace BECore
