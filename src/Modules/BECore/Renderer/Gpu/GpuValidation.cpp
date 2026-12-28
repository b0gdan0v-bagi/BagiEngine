#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <BECore/Renderer/Render3D/ShaderInterface.h>
#include <cmath>

namespace BECore {

    namespace {

        // Far below what 32 bits count, so a device may add the sets of a frame and double its buffers without overflow
        constexpr size_t kMaxFrameGeometryBytes = size_t{1} << 30;
        // What the components of an instance or a storage element, and a bind offset, ask for
        constexpr uint32_t kElementStrideAlignment = 4;
        // Metal ends the process on a vertex stride or offset that is no multiple of it, and WebGPU refuses one
        constexpr uint32_t kVertexAlignment = 4;
        // WebGL's limit
        constexpr uint32_t kMaxVertexStride = 255;
        // The smallest largest range of a storage buffer a Vulkan device may offer
        constexpr size_t kMaxFrameStorageBytes = size_t{1} << 27;

        GpuValidation ValidateConstantsSize(const char* what, ConstantsSlot slot, uint32_t size) {
            if (size > MaxConstantsBytes(slot)) {
                return std::unexpected(Format("{} constants are {} bytes, at most {} are allowed", what, size, MaxConstantsBytes(slot)));
            }
            if (size % kConstantsAlignment != 0) {
                return std::unexpected(Format("{} constants are {} bytes, not a multiple of {}", what, size, kConstantsAlignment));
            }
            return {};
        }

        GpuValidation ValidateVertexLayout(const char* what, const VertexLayout& layout) {
            if (layout.attributeCount > kMaxVertexAttributes) {
                return std::unexpected(Format("the {} layout has {} attributes, at most {} are allowed", what, layout.attributeCount, kMaxVertexAttributes));
            }
            for (uint32_t i = 0; i < layout.attributeCount; ++i) {
                const VertexAttribute& attribute = layout.attributes[i];
                // The offset is compared against the room left, so a huge offset cannot wrap the sum
                const uint32_t size = VertexFormatSize(attribute.format);
                if (size > layout.stride || attribute.offset > layout.stride - size) {
                    return std::unexpected(Format("the {} attribute at location {} does not fit the stride of {} bytes", what, attribute.location, layout.stride));
                }
                if (layout.FindAttribute(attribute.location) != &attribute) {
                    return std::unexpected(Format("the {} layout uses location {} twice", what, attribute.location));
                }
            }
            bool aligned = layout.stride % kVertexAlignment == 0;
            for (uint32_t i = 0; i < layout.attributeCount; ++i) {
                aligned = aligned && layout.attributes[i].offset % kVertexAlignment == 0;
            }
            if (!aligned) {
                return std::unexpected(Format("the stride and the offsets of the {} layout must be multiples of {}", what, kVertexAlignment));
            }
            if (layout.stride > kMaxVertexStride) {
                return std::unexpected(Format("the stride of the {} layout is {} bytes, at most {} are allowed", what, layout.stride, kMaxVertexStride));
            }
            return {};
        }

        GpuValidation ValidateFrameElements(const char* what, size_t byteCount, uint32_t stride, size_t maxBytes) {
            if (stride == 0 || stride % kElementStrideAlignment != 0) {
                return std::unexpected(Format("the {} stride of {} bytes is not a multiple of {}", what, stride, kElementStrideAlignment));
            }
            if (byteCount == 0 || byteCount % stride != 0) {
                return std::unexpected(Format("{} bytes of {} data are not a whole number of strides of {} bytes", byteCount, what, stride));
            }
            if (byteCount > maxBytes) {
                return std::unexpected(Format("the {} data of {} bytes is over {} bytes", what, byteCount, maxBytes));
            }
            return {};
        }

    }  // namespace

    GpuValidation ValidatePipelineDesc(const PipelineDesc& desc) {
        if (desc.shader.Empty()) {
            return std::unexpected(String("the pipeline has no shader"));
        }
        if (auto frame = ValidateConstantsSize("frame", ConstantsSlot::Frame, desc.frameConstantsSize); !frame) {
            return frame;
        }
        if (auto draw = ValidateConstantsSize("draw", ConstantsSlot::Draw, desc.drawConstantsSize); !draw) {
            return draw;
        }
        if (auto layout = ValidateVertexLayout("vertex", desc.vertexLayout); !layout) {
            return layout;
        }
        if (auto layout = ValidateVertexLayout("instance", desc.instanceLayout); !layout) {
            return layout;
        }
        for (uint32_t i = 0; i < desc.instanceLayout.attributeCount; ++i) {
            const uint32_t location = desc.instanceLayout.attributes[i].location;
            if (desc.vertexLayout.FindAttribute(location) != nullptr) {
                return std::unexpected(Format("location {} is in both the vertex and the instance layout", location));
            }
        }
        if ((desc.depthTest || desc.depthWrite) && desc.depthFormat == DepthFormat::None) {
            return std::unexpected(String("the pipeline tests or writes depth but has no depth format"));
        }
        if (!desc.colorAttachment && desc.depthFormat == DepthFormat::None) {
            return std::unexpected(String("the pipeline has neither a color attachment nor a depth format"));
        }
        if (desc.storageStride % kElementStrideAlignment != 0) {
            return std::unexpected(Format("the storage stride of {} bytes is not a multiple of {}", desc.storageStride, kElementStrideAlignment));
        }
        // The backends number the storage block behind the Frame block
        if (desc.storageStride != 0 && desc.frameConstantsSize == 0) {
            return std::unexpected(String("the pipeline reads storage and has no frame constants"));
        }
        return {};
    }

    String PipelineRefusal(StringView backend, const PipelineDesc& desc, StringView reason) {
        return Format("{}: pipeline '{}' of the shader '{}': {}", backend, desc.debugName.ToStringView(), desc.shader.ToStringView(), reason);
    }

    GpuValidation ValidatePipelineShader(const PipelineDesc& desc, const ShaderInterface& declared) {
        if (desc.colorAttachment && !declared.fragmentStage) {
            return std::unexpected(String("the shader has no fragment stage, the description has a colour attachment"));
        }
        if (desc.frameConstantsSize != declared.frameConstantsSize || desc.drawConstantsSize != declared.drawConstantsSize) {
            return std::unexpected(Format("the shader declares {} bytes of frame and {} of draw constants, the description {} and {}", declared.frameConstantsSize, declared.drawConstantsSize,
                                          desc.frameConstantsSize, desc.drawConstantsSize));
        }
        if (desc.storageStride != declared.storageStride) {
            return std::unexpected(Format("the shader reads storage elements of {} bytes, the description says {}", declared.storageStride, desc.storageStride));
        }
        for (const uint32_t location : declared.vertexLocations) {
            if (desc.vertexLayout.FindAttribute(location) == nullptr && desc.instanceLayout.FindAttribute(location) == nullptr) {
                return std::unexpected(Format("the shader reads location {}, which neither the vertex nor the instance layout has", location));
            }
        }
        return {};
    }

    GpuValidation ValidateTexturePixels(const void* pixels, uint32_t width, uint32_t height, uint32_t maxSide) {
        if (!pixels || width == 0 || height == 0 || width > maxSide || height > maxSide) {
            return std::unexpected(Format("no texture of {} x {} can be made from these pixels (a side is 1 to {})", width, height, maxSide));
        }
        return {};
    }

    GpuValidation ValidatePipelineInPass(const PipelineDesc& desc, bool passHasColor, bool passHasDepth, ColorFormat passFormat) {
        if (passHasDepth != (desc.depthFormat != DepthFormat::None)) {
            return std::unexpected(String("the pipeline and the pass disagree about the depth attachment"));
        }
        if (passHasColor != desc.colorAttachment) {
            return std::unexpected(String("the pipeline and the pass disagree about the color attachment"));
        }
        if (passHasColor && desc.colorFormat != passFormat) {
            return std::unexpected(
                Format("the pipeline has the color format {} and the pass target {}", EnumUtils<ColorFormat>::ToString(desc.colorFormat), EnumUtils<ColorFormat>::ToString(passFormat)));
        }
        return {};
    }

    GpuValidation ValidateTargetTexture(uint32_t slot, bool isOpenPassTarget, bool written) {
        if (slot >= kMaxTextureSlots) {
            return std::unexpected(Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
        }
        if (isOpenPassTarget) {
            return std::unexpected(String("SetTargetTexture got the target of the open pass"));
        }
        if (!written) {
            return std::unexpected(String("SetTargetTexture got a target no earlier pass has written"));
        }
        return {};
    }

    GpuValidation ValidateConstants(const PipelineDesc& desc, ConstantsSlot slot, size_t byteCount) {
        const uint32_t declared = desc.ConstantsSize(slot);
        if (byteCount > MaxConstantsBytes(slot)) {
            return std::unexpected(Format("a constants block of {} bytes is over the limit of {}", byteCount, MaxConstantsBytes(slot)));
        }
        if (byteCount != declared) {
            return std::unexpected(Format("the pipeline declares {} bytes for this constants slot, not {}", declared, byteCount));
        }
        return {};
    }

    GpuValidation ValidateConstantsSet(const PipelineDesc& desc, const Array<bool, kConstantsSlotCount>& set) {
        for (size_t slot = 0; slot < kConstantsSlotCount; ++slot) {
            if (desc.ConstantsSize(static_cast<ConstantsSlot>(slot)) != 0 && !set[slot]) {
                return std::unexpected(Format("DrawIndexed before the constants of slot {} were set", slot));
            }
        }
        return {};
    }

    GpuValidation ValidatePassDesc(const PassDesc& desc) {
        if (!desc.colorAttachment) {
            if (!desc.depth) {
                return std::unexpected(String("the pass has neither a color nor a depth attachment"));
            }
            if (desc.target != nullptr) {
                return std::unexpected(String("a pass without a color attachment takes no target"));
            }
        }
        if (desc.depth) {
            if (desc.depth->texture == nullptr) {
                return std::unexpected(String("the pass has a depth attachment without a texture"));
            }
            if (!(desc.depth->clearValue >= 0.0f && desc.depth->clearValue <= 1.0f)) {
                return std::unexpected(Format("the depth clear value {} is outside 0 to 1", desc.depth->clearValue));
            }
        }
        return {};
    }

    GpuValidation ValidateDepthSize(uint32_t depthWidth, uint32_t depthHeight, uint32_t targetWidth, uint32_t targetHeight) {
        if (depthWidth != targetWidth || depthHeight != targetHeight) {
            return std::unexpected(Format("the depth texture is {} x {}, the target of the pass {} x {}", depthWidth, depthHeight, targetWidth, targetHeight));
        }
        return {};
    }

    GpuValidation ValidateFrameGeometry(size_t vertexBytes, size_t indexCount) {
        if (vertexBytes == 0 || indexCount == 0) {
            return std::unexpected(Format("the frame geometry has {} bytes of vertices and {} indices, it needs both", vertexBytes, indexCount));
        }
        if (vertexBytes > kMaxFrameGeometryBytes || indexCount > kMaxFrameGeometryBytes / sizeof(uint32_t)) {
            return std::unexpected(Format("the frame geometry of {} bytes of vertices and {} indices is over {} bytes", vertexBytes, indexCount, kMaxFrameGeometryBytes));
        }
        return {};
    }

    GpuValidation ValidateFrameInstances(size_t byteCount, uint32_t stride) {
        return ValidateFrameElements("instance", byteCount, stride, kMaxFrameGeometryBytes);
    }

    GpuValidation ValidateFrameStorage(size_t byteCount, uint32_t stride) {
        return ValidateFrameElements("storage", byteCount, stride, kMaxFrameStorageBytes);
    }

    GpuValidation ValidateStorageDraw(const PipelineDesc& desc, const GpuFrameStorage& bound) {
        if (desc.storageStride == 0) {
            return {};
        }
        if (bound.Empty()) {
            return std::unexpected(String("a draw with a pipeline that reads storage and no storage set"));
        }
        if (bound.stride != desc.storageStride) {
            return std::unexpected(Format("the storage elements are {} bytes apart, the pipeline reads them {} apart", bound.stride, desc.storageStride));
        }
        return {};
    }

    GpuValidation ValidateFirstInstance(uint32_t firstInstance, uint32_t instanceCount) {
        if (firstInstance >= instanceCount) {
            return std::unexpected(Format("the first instance {} is past the {} instances of the block", firstInstance, instanceCount));
        }
        return {};
    }

    GpuValidation ValidateInstanceBuffer(const BufferDesc& desc, uint32_t stride, uint32_t firstInstance) {
        if (desc.usage != BufferUsage::Vertex) {
            return std::unexpected(String("SetInstanceBuffer got a buffer that is not a vertex buffer"));
        }
        if (stride == 0 || stride % kFloatBytes != 0) {
            return std::unexpected(Format("an instance stride of {} bytes is not a multiple of {} above 0", stride, kFloatBytes));
        }
        return ValidateFirstInstance(firstInstance, desc.size / stride);
    }

    GpuValidation ValidateInstancedDraw(const PipelineDesc& desc, const GpuFrameInstances& bound, uint32_t firstInstance, uint32_t instanceCount) {
        if (!desc.IsInstanced()) {
            if (instanceCount > 1) {
                return std::unexpected(Format("a draw of {} instances needs a pipeline with an instance layout", instanceCount));
            }
            return {};
        }
        if (bound.Empty()) {
            return std::unexpected(String("a draw with an instanced pipeline and no instances set"));
        }
        if (bound.stride != desc.instanceLayout.stride) {
            return std::unexpected(Format("the instances are {} bytes apart, the pipeline reads them {} apart", bound.stride, desc.instanceLayout.stride));
        }
        if (uint64_t{firstInstance} + instanceCount > bound.count) {
            return std::unexpected(Format("the draw reads {} instances from {}, the block holds {}", instanceCount, firstInstance, bound.count));
        }
        return {};
    }

    GpuValidation ValidateIndexRange(uint32_t indexCount, uint32_t firstIndex, uint32_t capacity) {
        if (static_cast<uint64_t>(firstIndex) + indexCount > capacity) {
            return std::unexpected(Format("DrawIndexed reads {} indices from {}, the index buffer holds {}", indexCount, firstIndex, capacity));
        }
        return {};
    }

    Optional<GpuPixelRect> ScissorInTarget(const Rect& rect, uint32_t width, uint32_t height) {
        // fmax and fmin answer the other argument for a NaN, so the casts below get a number
        const auto cut = [](float value, uint32_t limit) { return static_cast<uint32_t>(std::fmin(std::fmax(value, 0.0f), static_cast<float>(limit))); };
        const uint32_t left = cut(std::floor(rect.x), width);
        const uint32_t top = cut(std::floor(rect.y), height);
        const uint32_t right = cut(std::ceil(rect.x + rect.w), width);
        const uint32_t bottom = cut(std::ceil(rect.y + rect.h), height);
        if (right <= left || bottom <= top) {
            return {};
        }
        return GpuPixelRect{left, top, right - left, bottom - top};
    }

    Optional<Rect> ViewportInTarget(const Rect& rect, uint32_t width, uint32_t height) {
        const auto widthLimit = static_cast<float>(width);
        const auto heightLimit = static_cast<float>(height);
        // fmax and fmin answer the other argument for a NaN
        const float left = std::fmin(std::fmax(rect.x, 0.0f), widthLimit);
        const float top = std::fmin(std::fmax(rect.y, 0.0f), heightLimit);
        const float right = std::fmin(std::fmax(rect.x + rect.w, 0.0f), widthLimit);
        const float bottom = std::fmin(std::fmax(rect.y + rect.h, 0.0f), heightLimit);
        if (right <= left || bottom <= top) {
            return {};
        }
        return Rect{left, top, right - left, bottom - top};
    }

}  // namespace BECore
