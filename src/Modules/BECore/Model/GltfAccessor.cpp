#include "GltfAccessor.h"

#include <BECore/Model/GltfJson.h>
#include <cmath>

namespace BECore {

    namespace {

        /// The widest stride glTF allows
        constexpr uint32_t kMaxByteStride = 252;

        uint32_t ComponentSize(GltfComponentType type) {
            switch (type) {
                case GltfComponentType::Int8:
                case GltfComponentType::Uint8:
                    return sizeof(uint8_t);
                case GltfComponentType::Int16:
                case GltfComponentType::Uint16:
                    return sizeof(uint16_t);
                case GltfComponentType::Uint32:
                case GltfComponentType::Float32:
                    return sizeof(uint32_t);
            }
            return sizeof(uint32_t);
        }

        /// The component type of the number the file writes (the OpenGL constant)
        Optional<GltfComponentType> ComponentTypeOfCode(uint32_t code) {
            switch (code) {
                case 5120:
                    return GltfComponentType::Int8;
                case 5121:
                    return GltfComponentType::Uint8;
                case 5122:
                    return GltfComponentType::Int16;
                case 5123:
                    return GltfComponentType::Uint16;
                case 5125:
                    return GltfComponentType::Uint32;
                case 5126:
                    return GltfComponentType::Float32;
                default:
                    return std::nullopt;
            }
        }

        Optional<GltfElementType> ElementTypeOfName(JsonView name) {
            struct Row {
                StringView name;
                GltfElementType type;
            };
            static constexpr Row kRows[] = {
                {"SCALAR", GltfElementType::Scalar}, {"VEC2", GltfElementType::Vec2}, {"VEC3", GltfElementType::Vec3}, {"VEC4", GltfElementType::Vec4}, {"MAT4", GltfElementType::Mat4},
            };
            for (const Row& row : kRows) {
                if (name.TextEquals(row.name)) {
                    return row.type;
                }
            }
            return std::nullopt;
        }

        template <typename T>
        T Load(const uint8_t* source) {
            T value;
            std::memcpy(&value, source, sizeof(T));
            return value;
        }

        /// A normalized integer as glTF defines it; the most negative value of a signed type is -1 too
        template <typename T>
        float LoadNumber(const uint8_t* source, bool normalized) {
            const float value = static_cast<float>(Load<T>(source));
            return normalized ? std::max(value / static_cast<float>(std::numeric_limits<T>::max()), -1.0f) : value;
        }

        float LoadComponent(const uint8_t* source, GltfComponentType type, bool normalized) {
            switch (type) {
                case GltfComponentType::Int8:
                    return LoadNumber<int8_t>(source, normalized);
                case GltfComponentType::Uint8:
                    return LoadNumber<uint8_t>(source, normalized);
                case GltfComponentType::Int16:
                    return LoadNumber<int16_t>(source, normalized);
                case GltfComponentType::Uint16:
                    return LoadNumber<uint16_t>(source, normalized);
                case GltfComponentType::Uint32:
                    return static_cast<float>(Load<uint32_t>(source));
                case GltfComponentType::Float32:
                    return Load<float>(source);
            }
            return 0.0f;
        }

        std::expected<GltfAccessor, String> OpenAccessor(const GltfBuffers& buffers, JsonView accessor, Span<const JsonView> views) {
            if (accessor.Find("sparse")) {
                return std::unexpected(String("sparse accessors are not supported"));
            }

            const auto viewIndex = GltfJson::FindUint(accessor, "bufferView");
            const auto code = GltfJson::FindUint(accessor, "componentType");
            const auto count = GltfJson::FindUint(accessor, "count");
            const auto byteOffset = GltfJson::FindUint(accessor, "byteOffset");
            const auto normalized = GltfJson::ReadBool(accessor, "normalized", false);
            for (const auto* member : {&viewIndex, &code, &count, &byteOffset}) {
                if (!*member) {
                    return std::unexpected(member->error());
                }
            }
            if (!normalized) {
                return std::unexpected(normalized.error());
            }
            if (!*viewIndex) {
                return std::unexpected(String("an accessor without a bufferView is not supported"));
            }

            const Optional<GltfComponentType> componentType = *code ? ComponentTypeOfCode(**code) : Optional<GltfComponentType>{};
            if (!componentType) {
                return std::unexpected(String("no known componentType"));
            }
            const Optional<JsonView> typeName = accessor.Find("type");
            const Optional<GltfElementType> elementType = typeName ? ElementTypeOfName(*typeName) : Optional<GltfElementType>{};
            if (!elementType) {
                return std::unexpected(String("the type is not SCALAR, VEC2, VEC3, VEC4 or MAT4"));
            }
            if (!*count || **count == 0) {
                return std::unexpected(String("no elements"));
            }
            if (*normalized && (*componentType == GltfComponentType::Float32 || *componentType == GltfComponentType::Uint32)) {
                return std::unexpected(String("floats and 32-bit integers cannot be normalized"));
            }

            const auto view = buffers.View(**viewIndex);
            if (!view) {
                return std::unexpected(view.error());
            }

            GltfAccessor result;
            result.count = **count;
            result.componentType = *componentType;
            result.elementType = *elementType;
            result.normalized = *normalized;
            const uint32_t elementSize = result.ElementSize();

            // View() has checked the index
            const auto byteStride = GltfJson::FindUint(views[**viewIndex], "byteStride");
            if (!byteStride) {
                return std::unexpected(byteStride.error());
            }
            if (*byteStride && (**byteStride < elementSize || **byteStride > kMaxByteStride)) {
                return std::unexpected(Format("byteStride {} for elements of {} bytes", **byteStride, elementSize));
            }
            result.stride = byteStride->value_or(elementSize);

            // In 64 bits: a 32-bit count times a stride overflows 32
            const uint64_t offset = byteOffset->value_or(0);
            const uint64_t length = uint64_t{result.count - 1} * result.stride + elementSize;
            if (offset > view->size() || length > view->size() - offset) {
                return std::unexpected(Format("{} elements at offset {} do not fit the {} bytes of the bufferView", result.count, offset, view->size()));
            }
            result.data = view->data() + offset;
            return result;
        }

    }  // namespace

    uint32_t GltfAccessor::ComponentCount() const {
        switch (elementType) {
            case GltfElementType::Scalar:
                return 1;
            case GltfElementType::Vec2:
                return 2;
            case GltfElementType::Vec3:
                return 3;
            case GltfElementType::Vec4:
                return 4;
            case GltfElementType::Mat4:
                return 16;
        }
        return 1;
    }

    uint32_t GltfAccessor::ElementSize() const {
        return ComponentCount() * ComponentSize(componentType);
    }

    std::expected<void, String> GltfAccessor::ReadFloats(Vector<float>& out) const {
        const uint32_t components = ComponentCount();
        const uint32_t componentSize = ComponentSize(componentType);
        out.resize(size_t{count} * components);
        float* target = out.data();
        for (uint32_t element = 0; element < count; ++element) {
            const uint8_t* source = data + size_t{element} * stride;
            for (uint32_t component = 0; component < components; ++component, source += componentSize) {
                const float value = LoadComponent(source, componentType, normalized);
                if (!std::isfinite(value)) {
                    return std::unexpected(Format("element {} holds a float that is not finite", element));
                }
                *target++ = value;
            }
        }
        return {};
    }

    std::expected<void, String> GltfAccessor::ReadUints(Vector<uint32_t>& out) const {
        const bool isUnsigned = componentType == GltfComponentType::Uint8 || componentType == GltfComponentType::Uint16 || componentType == GltfComponentType::Uint32;
        if (!isUnsigned || normalized) {
            return std::unexpected(Format("unsigned integers expected, not {}{}", normalized ? "normalized " : "", componentType));
        }
        const uint32_t components = ComponentCount();
        const uint32_t componentSize = ComponentSize(componentType);
        out.resize(size_t{count} * components);
        uint32_t* target = out.data();
        for (uint32_t element = 0; element < count; ++element) {
            const uint8_t* source = data + size_t{element} * stride;
            for (uint32_t component = 0; component < components; ++component, source += componentSize) {
                if (componentType == GltfComponentType::Uint8) {
                    *target++ = *source;
                } else if (componentType == GltfComponentType::Uint16) {
                    *target++ = Load<uint16_t>(source);
                } else {
                    *target++ = Load<uint32_t>(source);
                }
            }
        }
        return {};
    }

    std::expected<GltfBuffers, String> GltfBuffers::Create(JsonView document, Span<const uint8_t> binary) {
        auto buffers = GltfJson::ReadObjects(document, "buffers");
        auto views = GltfJson::ReadObjects(document, "bufferViews");
        auto accessors = GltfJson::ReadObjects(document, "accessors");
        for (const auto* list : {&buffers, &views, &accessors}) {
            if (!*list) {
                return std::unexpected(list->error());
            }
        }

        GltfBuffers result;
        if (buffers->size() > 1) {
            return std::unexpected(String("more than one buffer: only the binary chunk of the file is read"));
        }
        if (!buffers->empty()) {
            const JsonView buffer = buffers->front();
            if (buffer.Find("uri")) {
                return std::unexpected(String("the buffer has a uri: only the binary chunk of the file is read"));
            }
            const auto length = GltfJson::FindUint(buffer, "byteLength");
            if (!length) {
                return std::unexpected(length.error());
            }
            if (!*length || **length > binary.size()) {
                return std::unexpected(Format("the buffer has no byteLength within the {} bytes of the binary chunk", binary.size()));
            }
            result._buffer = Span<const uint8_t>(binary.data(), **length);
            result._hasBuffer = true;
        }
        result._views = std::move(*views);
        result._accessors = std::move(*accessors);
        return result;
    }

    std::expected<Span<const uint8_t>, String> GltfBuffers::View(uint32_t index) const {
        if (index >= _views.size()) {
            return std::unexpected(Format("bufferView {} of {}", index, _views.size()));
        }
        const JsonView view = _views[index];
        const auto buffer = GltfJson::FindIndex(view, "buffer", _hasBuffer ? 1 : 0);
        const auto offset = GltfJson::FindUint(view, "byteOffset");
        const auto length = GltfJson::FindUint(view, "byteLength");
        for (const auto* member : {&buffer, &offset, &length}) {
            if (!*member) {
                return std::unexpected(Format("bufferView {}: {}", index, member->error()));
            }
        }
        if (!*buffer || !*length) {
            return std::unexpected(Format("bufferView {}: no buffer or no byteLength", index));
        }
        const size_t begin = offset->value_or(0);
        if (begin > _buffer.size() || **length > _buffer.size() - begin) {
            return std::unexpected(Format("bufferView {} runs past the {} bytes of the buffer", index, _buffer.size()));
        }
        return Span<const uint8_t>(_buffer.data() + begin, **length);
    }

    std::expected<GltfAccessor, String> GltfBuffers::Open(uint32_t index) const {
        if (index >= _accessors.size()) {
            return std::unexpected(Format("accessor {} of {}", index, _accessors.size()));
        }
        std::expected<GltfAccessor, String> accessor = OpenAccessor(*this, _accessors[index], Span<const JsonView>(_views.data(), _views.size()));
        if (!accessor) {
            return std::unexpected(Format("accessor {}: {}", index, accessor.error()));
        }
        return accessor;
    }

}  // namespace BECore
