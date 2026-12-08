#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Gpu/IGpuPipeline.h>
#include <BECore/Types/Types.h>
#include <CoreWebGl/WebGlObjects.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// A linked program and the state of its description, which the device puts into the context. The constant blocks of the program are
    /// bound to the uniform bindings of their ConstantsSlot numbers, its textures to the units of their slots
    class WebGlPipeline final : public IGpuPipeline {
    public:
        /// The attributes the shader reads of one of the two layouts
        struct Attributes {
            Array<VertexAttribute, kMaxVertexAttributes> list{};
            uint32_t count = 0;
        };

        WebGlPipeline(const PipelineDesc& desc, uint32_t textureSlots, const Attributes& vertexAttributes, const Attributes& instanceAttributes, WebGlObjects& objects, const WebGlHandles& handles)
            : _desc(desc), _textureSlots(textureSlots), _vertexAttributes(vertexAttributes), _instanceAttributes(instanceAttributes), _handles(objects, handles) {}

        /// As IGpuDevice::CreatePipeline(), for the backend whose resources @p objects owns. It changes the current program. Beside the
        /// shared rules it refuses a layout whose stride or offsets WebGL does not take
        [[nodiscard]] static std::expected<IntrusivePtr<WebGlPipeline>, String> Create(WebGlObjects& objects, const PipelineDesc& desc);

        const PipelineDesc& GetDesc() const override {
            return _desc;
        }
        [[nodiscard]] uint32_t GetTextureSlotCount() const {
            return _textureSlots;
        }
        [[nodiscard]] const Attributes& GetVertexAttributes() const {
            return _vertexAttributes;
        }
        [[nodiscard]] const Attributes& GetInstanceAttributes() const {
            return _instanceAttributes;
        }
        /// 0 once the owner is destroyed
        [[nodiscard]] uint32_t GetGlProgram() const {
            return _handles.Get().program;
        }
        [[nodiscard]] bool IsOwnedBy(const WebGlObjects& objects) const {
            return _handles.IsOwnedBy(objects);
        }

    private:
        PipelineDesc _desc;
        uint32_t _textureSlots = 0;
        Attributes _vertexAttributes;
        Attributes _instanceAttributes;
        WebGlOwnedHandles _handles;
    };

}  // namespace BECore
