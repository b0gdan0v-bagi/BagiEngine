#include "WebGlDevice.h"

#include <BECore/Logger/LogEvent.h>
#include <BECore/Renderer/Gpu/GpuValidation.h>
#include <CoreWebGl/WebGlRendererBackend.h>
#include <CoreWebGl/WebGlShaderTable.h>
#include <CoreWebGl/WebGlStorage.h>
#include <GLES3/gl3.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kIndicesPerTriangle = 3;

        struct GlAttributeFormat {
            GLint components = 0;
            GLenum type = GL_FLOAT;
            GLboolean normalized = GL_FALSE;
            bool integer = false;  // read by the shader as integers, which needs the other pointer call
        };

        GlAttributeFormat ToGlAttributeFormat(VertexFormat format) {
            switch (format) {
                case VertexFormat::Float2:
                    return {2, GL_FLOAT};
                case VertexFormat::Float3:
                    return {3, GL_FLOAT};
                case VertexFormat::Float4:
                    return {4, GL_FLOAT};
                case VertexFormat::Unorm8x4:
                    return {4, GL_UNSIGNED_BYTE, GL_TRUE};
                case VertexFormat::Uint8x4:
                    return {4, GL_UNSIGNED_BYTE, GL_FALSE, true};
            }
            return {};
        }

        GLenum ToGlCompare(DepthCompare compare) {
            switch (compare) {
                case DepthCompare::Never:
                    return GL_NEVER;
                case DepthCompare::Less:
                    return GL_LESS;
                case DepthCompare::Equal:
                    return GL_EQUAL;
                case DepthCompare::LessEqual:
                    return GL_LEQUAL;
                case DepthCompare::Greater:
                    return GL_GREATER;
                case DepthCompare::NotEqual:
                    return GL_NOTEQUAL;
                case DepthCompare::GreaterEqual:
                    return GL_GEQUAL;
                case DepthCompare::Always:
                    return GL_ALWAYS;
            }
            return GL_ALWAYS;
        }

        // The factors of the other GPU backends
        void ApplyBlend(BlendMode blend) {
            glEnable(GL_BLEND);
            glBlendEquation(GL_FUNC_ADD);
            switch (blend) {
                case BlendMode::Alpha:
                    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                    break;
                case BlendMode::Add:
                    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
                    break;
                case BlendMode::Multiply:
                    glBlendFuncSeparate(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
                    break;
            }
        }

        // The front face is the context's (clockwise on the target, since the shaders turn Y over)
        void ApplyState(const PipelineDesc& desc) {
            if (desc.colorAttachment) {
                ApplyBlend(desc.blend);
            }
            if (desc.cullMode == CullMode::None) {
                glDisable(GL_CULL_FACE);
            } else {
                glEnable(GL_CULL_FACE);
                glCullFace(desc.cullMode == CullMode::Back ? GL_BACK : GL_FRONT);
            }
            // GL writes depth only with the test on, so a pipeline that writes without testing tests with Always
            if (desc.depthTest || desc.depthWrite) {
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(desc.depthTest ? ToGlCompare(desc.depthCompare) : GL_ALWAYS);
                glDepthMask(desc.depthWrite ? GL_TRUE : GL_FALSE);
            } else {
                glDisable(GL_DEPTH_TEST);
            }
        }

        // Offsets into a bound buffer travel as pointers
        const void* AsOffset(int64_t bytes) {
            return reinterpret_cast<const void*>(static_cast<uintptr_t>(bytes));
        }

        // Points the attributes into the buffer bound to GL_ARRAY_BUFFER, the first element at @p start; a divisor of 1 takes an element per
        // instance. A bit per location pointed
        uint32_t PointAttributes(const WebGlPipeline::Attributes& attributes, uint32_t stride, int64_t start, GLuint divisor) {
            uint32_t locations = 0;
            for (uint32_t i = 0; i < attributes.count; ++i) {
                const VertexAttribute& attribute = attributes.list[i];
                const GlAttributeFormat format = ToGlAttributeFormat(attribute.format);
                const void* offset = AsOffset(start + attribute.offset);
                if (format.integer) {
                    glVertexAttribIPointer(attribute.location, format.components, format.type, static_cast<GLsizei>(stride), offset);
                } else {
                    glVertexAttribPointer(attribute.location, format.components, format.type, format.normalized, static_cast<GLsizei>(stride), offset);
                }
                glVertexAttribDivisor(attribute.location, divisor);
                locations |= 1u << attribute.location;
            }
            return locations;
        }

    }  // namespace

    void WebGlDevice::Initialize(WebGlRendererBackend& backend, WebGlObjects& objects, uint32_t maxTextureSide, uint32_t maxAnisotropy) {
        glGenVertexArrays(1, &_vertexArray);
        glGenBuffers(static_cast<GLsizei>(_constants.size()), _constants.data());
        glGenFramebuffers(1, &_depthFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, _depthFramebuffer);
        const GLenum noColor = GL_NONE;
        glDrawBuffers(1, &noColor);
        glReadBuffer(GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        _backend = &backend;
        _objects = &objects;
        _maxTextureSide = maxTextureSide;
        _maxAnisotropy = maxAnisotropy;
    }

    void WebGlDevice::Destroy() {
        if (_backend == nullptr) {
            return;
        }
        _pass = WebGlPassState::Closed;
        // While the context is there: this may release the last reference to a resource
        _bound = {};
        _passDepth = {};
        _passTarget = {};
        _instanceBlocks.clear();
        _storageBlocks.clear();
        _frameGeometry.Destroy();
        _frameStorage.Destroy();
        glDeleteSamplers(static_cast<GLsizei>(_samplers.size()), _samplers.data());  // GL ignores the name 0
        glDeleteFramebuffers(1, &_depthFramebuffer);
        glDeleteBuffers(static_cast<GLsizei>(_constants.size()), _constants.data());
        glDeleteVertexArrays(1, &_vertexArray);
        _constants = {};
        _vertexArray = 0;
        _depthFramebuffer = 0;
        _sampledUnits = 0;
        _samplers = {};
        _samplerUnits = 0;
        _enabledAttributes = 0;
        _backend = nullptr;
        _objects = nullptr;
    }

    void WebGlDevice::BeginFrame() {
        _pass = WebGlPassState::Closed;
        _bound = {};
        _instanceBlocks.clear();
        _storageBlocks.clear();
        _frameGeometry.BeginFrame();
        _frameStorage.BeginFrame();
        ++_frame;
    }

    void WebGlDevice::ClosePassAtPresent() {
        if (_pass == WebGlPassState::Recording) {
            Report(WebGlFault::PassOrder, "Present() found a pass still open (BeginPass() without EndPass()), it is ended");
            EndPass();
        }
        _pass = WebGlPassState::Closed;
    }

    void WebGlDevice::RecordInto2DPass(PassKey<WebGlRendererBackend>, const WebGlColorTarget& target, bool newPass, FunctionRef<void()> record) {
        ASSERT(_backend != nullptr && _pass == WebGlPassState::Closed);
        _pass = WebGlPassState::In2DPass;
        _passHasColor = true;
        _passDepth = {};
        _passTarget = {};
        if (newPass) {
            StartTarget(target.framebuffer, target.width, target.height);
            _bound = {};
        }
        record();
        _pass = WebGlPassState::Closed;
    }

    IntrusivePtr<IGpuBuffer> WebGlDevice::CreateBuffer(const BufferDesc& desc, Span<const std::byte> initial) {
        if (_backend == nullptr) {
            return {};
        }
        return WebGlBuffer::Create(*_objects, desc, initial);
    }

    std::expected<IntrusivePtr<IGpuPipeline>, String> WebGlDevice::CreatePipeline(const PipelineDesc& desc) {
        if (_backend == nullptr) {
            return std::unexpected(String("WebGL: the backend of the device is destroyed"));
        }
        if (desc.colorAttachment && !SupportsColorFormat(desc.colorFormat)) {
            return std::unexpected(
                Format("WebGL: pipeline '{}' has the color format {}, which this context does not draw into", desc.debugName.ToStringView(), EnumUtils<ColorFormat>::ToString(desc.colorFormat)));
        }
        std::expected<IntrusivePtr<WebGlPipeline>, String> pipeline = WebGlPipeline::Create(*_objects, desc);
        if (!pipeline) {
            return std::unexpected(std::move(pipeline.error()));
        }
        return IntrusivePtr<IGpuPipeline>(std::move(*pipeline));
    }

    IntrusivePtr<IGpuDepthTexture> WebGlDevice::CreateDepthTexture(uint32_t width, uint32_t height) {
        if (_backend == nullptr) {
            return {};
        }
        return WebGlDepthTexture::Create(*_objects, _maxTextureSide, width, height);
    }

    void WebGlDevice::Report(WebGlFault fault, StringView reason) {
        const uint32_t bit = 1u << +fault;
        if ((_reportedFaults & bit) == 0) {
            _reportedFaults |= bit;
            LOG_ERROR("WebGlDevice: {}; the call is dropped (said once for this kind of fault)", reason);
        }
    }

    bool WebGlDevice::RequirePass(StringView call) {
        if (_backend != nullptr && _pass == WebGlPassState::Closed) {
            Report(WebGlFault::PassOrder, Format("{} outside a pass", call));
        }
        return _pass == WebGlPassState::Recording || _pass == WebGlPassState::In2DPass;
    }

    bool WebGlDevice::SupportsColorFormat(ColorFormat format) const {
        return format == ColorFormat::Output || (_backend != nullptr && _backend->SupportsFloatTargets({}));
    }

    void WebGlDevice::BeginPass(const PassDesc& desc) {
        BE_PROFILE_SCOPE("WebGlDevice::BeginPass");
        if (_backend == nullptr) {
            return;
        }
        if (_pass != WebGlPassState::Closed) {
            if (_pass == WebGlPassState::Recording) {
                Report(WebGlFault::PassOrder, "BeginPass inside a pass");
            }
            return;
        }
        _backend->Flush();  // the 2D quads gathered before the pass are drawn before it
        _backend->EndDrawPass({});
        if (!_backend->IsInFrame({})) {
            _pass = WebGlPassState::Skipped;
            return;
        }
        if (const GpuValidation valid = ValidatePassDesc(desc); !valid) {
            Report(WebGlFault::Pass, valid.error());
            return;
        }
        // A depth-only pass draws into the framebuffer without a colour attachment, in the size of its depth texture
        WebGlColorTarget target;
        target.framebuffer = _depthFramebuffer;
        if (desc.colorAttachment) {
            const std::expected<WebGlColorTarget, StringView> found = _backend->FindGpuColorTarget({}, desc);
            if (!found) {
                Report(WebGlFault::Pass, found.error());
                return;
            }
            target = *found;
        }
        WebGlDepthTexture* depth = nullptr;
        if (desc.depth) {
            depth = dynamic_cast<WebGlDepthTexture*>(desc.depth->texture);
            if (depth == nullptr || !depth->IsOwnedBy(*_objects)) {
                Report(WebGlFault::Pass, "the depth texture of the pass is not one of this device");
                return;
            }
            if (!desc.colorAttachment) {
                target.width = depth->GetWidth();
                target.height = depth->GetHeight();
            } else if (const GpuValidation fits = ValidateDepthSize(depth->GetWidth(), depth->GetHeight(), target.width, target.height); !fits) {
                Report(WebGlFault::Pass, fits.error());
                return;
            }
        }

        glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
        if (desc.colorAttachment && target.loadOp == PassLoadOp::Clear) {
            ClearWebGlColor(target.framebuffer, target.clearColor);
        }
        if (depth != nullptr) {
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth->GetGlTexture(), 0);
            // A texture nothing has written has no content to load
            if (desc.depth->loadOp == PassLoadOp::Clear || (desc.depth->loadOp == PassLoadOp::Load && !depth->IsWritten())) {
                glDisable(GL_SCISSOR_TEST);
                glDepthMask(GL_TRUE);
                glClearDepthf(desc.depth->clearValue);
                glClear(GL_DEPTH_BUFFER_BIT);
            }
            depth->MarkWritten();
        }
        if (desc.colorAttachment) {
            _backend->MarkColorWritten({}, target.renderTarget);
        }
        _pass = WebGlPassState::Recording;
        _passHasColor = desc.colorAttachment;
        _passDepth = IntrusivePtr<WebGlDepthTexture>(depth);
        _passTarget = IntrusivePtr<WebGlRenderTarget>(target.renderTarget);
        StartTarget(target.framebuffer, target.width, target.height);
        _bound = {};
    }

    void WebGlDevice::StartTarget(uint32_t framebuffer, uint32_t width, uint32_t height) {
        _framebuffer = framebuffer;
        _targetWidth = width;
        _targetHeight = height;
        _viewportEmpty = false;
        _scissorEmpty = false;
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glViewport(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height));
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, static_cast<GLsizei>(width), static_cast<GLsizei>(height));
    }

    void WebGlDevice::EndPass() {
        if (_pass == WebGlPassState::Skipped) {
            _pass = WebGlPassState::Closed;
            return;
        }
        if (!RequirePass("EndPass")) {
            return;
        }
        if (_passDepth) {
            // The framebuffer is the output's, which the 2D draws and later passes use without this texture
            glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
            _passDepth = {};
        }
        _passTarget = {};
        // A depth texture or a target left in a unit would make a later pass into it a feedback loop
        for (uint32_t slot = 0; _sampledUnits != 0; ++slot, _sampledUnits >>= 1) {
            if ((_sampledUnits & 1u) != 0) {
                glActiveTexture(GL_TEXTURE0 + slot);
                glBindTexture(GL_TEXTURE_2D, 0);
            }
        }
        glActiveTexture(GL_TEXTURE0);
        for (uint32_t unit = 0; _samplerUnits != 0; ++unit) {
            BindSampler(unit, 0);
        }
        _pass = WebGlPassState::Closed;
        _bound = {};
    }

    void WebGlDevice::SetPipeline(IGpuPipeline& pipeline) {
        if (!RequirePass("SetPipeline")) {
            return;
        }
        auto* webGlPipeline = dynamic_cast<WebGlPipeline*>(&pipeline);
        if (webGlPipeline == nullptr || !webGlPipeline->IsOwnedBy(*_objects)) {
            Report(WebGlFault::Pipeline, "the pipeline is not one of this device");
            return;
        }
        if (const GpuValidation fits =
                ValidatePipelineInPass(webGlPipeline->GetDesc(), _passHasColor, static_cast<bool>(_passDepth), _passTarget ? _passTarget->GetColorFormat() : ColorFormat::Output);
            !fits) {
            Report(WebGlFault::Pipeline, fits.error());
            return;
        }
        ApplyState(webGlPipeline->GetDesc());
        _bound.pipeline = IntrusivePtr<WebGlPipeline>(webGlPipeline);
        _bound.constantsSet = {};
    }

    WebGlBuffer* WebGlDevice::FindBuffer(IGpuBuffer& buffer, BufferUsage usage) {
        auto* webGlBuffer = dynamic_cast<WebGlBuffer*>(&buffer);
        if (webGlBuffer == nullptr || !webGlBuffer->IsOwnedBy(*_objects) || buffer.GetDesc().usage != usage) {
            Report(WebGlFault::Buffer, usage == BufferUsage::Vertex ? "SetVertexBuffer got no vertex buffer of this device" : "SetIndexBuffer got no index buffer of this device");
            return nullptr;
        }
        return webGlBuffer;
    }

    void WebGlDevice::SetVertexBuffer(IGpuBuffer& buffer) {
        if (!RequirePass("SetVertexBuffer")) {
            return;
        }
        if (WebGlBuffer* found = FindBuffer(buffer, BufferUsage::Vertex)) {
            _bound.vertexBuffer = found->GetGlBuffer();
            _bound.vertexOffset = 0;
            _bound.heldVertices = IntrusivePtr<WebGlBuffer>(found);
        }
    }

    void WebGlDevice::SetIndexBuffer(IGpuBuffer& buffer, IndexType type) {
        if (!RequirePass("SetIndexBuffer")) {
            return;
        }
        if (WebGlBuffer* found = FindBuffer(buffer, BufferUsage::Index)) {
            _bound.indexBuffer = found->GetGlBuffer();
            _bound.indexOffset = 0;
            _bound.indexType = type;
            _bound.indexCapacity = buffer.GetDesc().size / IndexTypeSize(type);
            _bound.heldIndices = IntrusivePtr<WebGlBuffer>(found);
        }
    }

    void WebGlDevice::SetFrameGeometry(Span<const std::byte> vertices, Span<const uint32_t> indices) {
        if (!RequirePass("SetFrameGeometry")) {
            return;
        }
        if (const GpuValidation valid = ValidateFrameGeometry(vertices.size(), indices.size()); !valid) {
            Report(WebGlFault::Buffer, valid.error());
            return;
        }
        const Span<const std::byte> indexBytes{reinterpret_cast<const std::byte*>(indices.data()), indices.size_bytes()};
        const Optional<WebGlFrameGeometry::Range> range = _frameGeometry.Add(vertices, indexBytes);
        _bound.heldVertices = {};
        _bound.heldIndices = {};
        if (!range) {
            // Logged. A draw that follows is dropped, not made of the geometry bound before
            _bound.vertexBuffer = 0;
            _bound.indexCapacity = 0;
            return;
        }
        _bound.vertexBuffer = range->vertices;
        _bound.vertexOffset = range->vertexOffset;
        _bound.indexBuffer = range->indices;
        _bound.indexOffset = range->indexOffset;
        _bound.indexType = IndexType::Uint32;
        _bound.indexCapacity = static_cast<uint32_t>(indices.size());
        _backend->CountGpuUpload({}, vertices.size() + indexBytes.size());
    }

    GpuFrameInstances WebGlDevice::AddFrameInstances(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsInFrame({})) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameInstances(bytes.size(), stride); !valid) {
            Report(WebGlFault::Buffer, valid.error());
            return {};
        }
        const Optional<WebGlFrameGeometry::InstanceRange> range = _frameGeometry.AddInstances(bytes);
        if (!range) {
            return {};  // logged
        }
        const GpuFrameInstances handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_instanceBlocks.size()), _frame};
        _instanceBlocks.push_back({handle, *range});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    GpuFrameStorage WebGlDevice::AddFrameStorage(Span<const std::byte> bytes, uint32_t stride) {
        if (_backend == nullptr || !_backend->IsInFrame({})) {
            return {};
        }
        if (const GpuValidation valid = ValidateFrameStorage(bytes.size(), stride); !valid) {
            Report(WebGlFault::Buffer, valid.error());
            return {};
        }
        const uint32_t texture = _frameStorage.Add(bytes, _maxTextureSide);
        if (texture == 0) {
            return {};  // logged
        }
        const GpuFrameStorage handle{static_cast<uint32_t>(bytes.size() / stride), stride, static_cast<uint32_t>(_storageBlocks.size()), _frame};
        _storageBlocks.push_back({handle, texture});
        _backend->CountGpuUpload({}, bytes.size());
        return handle;
    }

    void WebGlDevice::SetFrameInstances(const GpuFrameInstances& instances, uint32_t firstInstance) {
        if (!RequirePass("SetFrameInstances")) {
            return;
        }
        if (instances.Empty()) {
            _bound.instances = {};
            return;
        }
        if (instances.index >= _instanceBlocks.size() || _instanceBlocks[instances.index].handle != instances) {
            Report(WebGlFault::Buffer, "SetFrameInstances got a block this frame did not add");
            return;
        }
        if (const GpuValidation inside = ValidateFirstInstance(firstInstance, instances.count); !inside) {
            Report(WebGlFault::Buffer, inside.error());
            return;
        }
        const WebGlFrameGeometry::InstanceRange& range = _instanceBlocks[instances.index].range;
        _bound.instances = instances;
        _bound.firstInstance = firstInstance;
        _bound.instanceBuffer = range.buffer;
        // GL ES 3.0 has no base instance: the attributes start at the first one
        _bound.instanceOffset = range.offset + firstInstance * instances.stride;
        _bound.heldInstances = {};
    }

    void WebGlDevice::SetInstanceBuffer(IGpuBuffer& buffer, uint32_t stride, uint32_t firstInstance) {
        if (!RequirePass("SetInstanceBuffer")) {
            return;
        }
        auto* webGlBuffer = dynamic_cast<WebGlBuffer*>(&buffer);
        if (webGlBuffer == nullptr || !webGlBuffer->IsOwnedBy(*_objects)) {
            Report(WebGlFault::Buffer, "SetInstanceBuffer got no vertex buffer of this device");
            return;
        }
        if (const GpuValidation valid = ValidateInstanceBuffer(buffer.GetDesc(), stride, firstInstance); !valid) {
            Report(WebGlFault::Buffer, valid.error());
            return;
        }
        _bound.instances = {buffer.GetDesc().size / stride, stride};
        _bound.firstInstance = firstInstance;
        _bound.instanceBuffer = webGlBuffer->GetGlBuffer();
        _bound.instanceOffset = firstInstance * stride;
        _bound.heldInstances = IntrusivePtr<WebGlBuffer>(webGlBuffer);
    }

    void WebGlDevice::SetFrameStorage(const GpuFrameStorage& storage) {
        if (!RequirePass("SetFrameStorage")) {
            return;
        }
        if (!storage.Empty() && (storage.index >= _storageBlocks.size() || _storageBlocks[storage.index].handle != storage)) {
            Report(WebGlFault::Buffer, "SetFrameStorage got a block this frame did not add");
            return;
        }
        _bound.storage = storage;
        _bound.storageTexture = storage.Empty() ? 0 : _storageBlocks[storage.index].texture;
    }

    bool WebGlDevice::CheckSlot(uint32_t slot) {
        if (slot >= kMaxTextureSlots) {
            Report(WebGlFault::Texture, Format("texture slot {} is past the {} slots", slot, kMaxTextureSlots));
            return false;
        }
        return true;
    }

    void WebGlDevice::SetTexture(uint32_t slot, ITexture& texture, const TextureSampling& sampling) {
        if (!RequirePass("SetTexture") || !CheckSlot(slot)) {
            return;
        }
        auto* webGlTexture = dynamic_cast<WebGlTexture*>(&texture);
        if (webGlTexture == nullptr || !webGlTexture->IsOwnedBy(*_objects)) {
            Report(WebGlFault::Texture, "SetTexture got no loaded texture of this backend");
            return;
        }
        _bound.textures[slot] = IntrusivePtr<WebGlTexture>(webGlTexture);
        _bound.samplings[slot] = {sampling.wrap, ClampAnisotropy(sampling.anisotropy, _maxAnisotropy)};
        _bound.depthTextures[slot] = {};
        _bound.targetTextures[slot] = {};
    }

    void WebGlDevice::SetDepthTexture(uint32_t slot, IGpuDepthTexture& texture) {
        if (!RequirePass("SetDepthTexture") || !CheckSlot(slot)) {
            return;
        }
        auto* depth = dynamic_cast<WebGlDepthTexture*>(&texture);
        if (depth == nullptr || !depth->IsOwnedBy(*_objects)) {
            Report(WebGlFault::Texture, "SetDepthTexture got no depth texture of this device");
            return;
        }
        if (_passDepth.Get() == depth) {
            Report(WebGlFault::Texture, "SetDepthTexture got the depth attachment of the open pass");
            return;
        }
        if (!depth->IsWritten()) {
            Report(WebGlFault::Texture, "SetDepthTexture got a depth texture no earlier pass has written");
            return;
        }
        _bound.depthTextures[slot] = IntrusivePtr<WebGlDepthTexture>(depth);
        _bound.textures[slot] = {};
        _bound.targetTextures[slot] = {};
    }

    void WebGlDevice::SetTargetTexture(uint32_t slot, IRenderTarget& target) {
        if (!RequirePass("SetTargetTexture")) {
            return;
        }
        auto* webGlTarget = dynamic_cast<WebGlRenderTarget*>(&target);
        if (webGlTarget == nullptr || !webGlTarget->IsOwnedBy(*_objects) || webGlTarget->GetGlTexture() == 0) {
            Report(WebGlFault::Texture, "SetTargetTexture got no render target of this device");
            return;
        }
        if (const GpuValidation valid = ValidateTargetTexture(slot, _passTarget.Get() == webGlTarget, webGlTarget->IsWritten()); !valid) {
            Report(WebGlFault::Texture, valid.error());
            return;
        }
        _bound.targetTextures[slot] = IntrusivePtr<WebGlRenderTarget>(webGlTarget);
        _bound.textures[slot] = {};
        _bound.depthTextures[slot] = {};
    }

    void WebGlDevice::SetConstants(ConstantsSlot slot, Span<const std::byte> bytes) {
        if (!RequirePass("SetConstants")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(WebGlFault::Constants, "SetConstants without a pipeline");
            return;
        }
        if (const GpuValidation valid = ValidateConstants(_bound.pipeline->GetDesc(), slot, bytes.size()); !valid) {
            Report(WebGlFault::Constants, valid.error());
            return;
        }
        if (bytes.empty()) {
            return;  // the pipeline declares no such block
        }
        // New storage at every set: the draws made so far keep the old one
        glBindBuffer(GL_UNIFORM_BUFFER, _constants[+slot]);
        glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(bytes.size()), bytes.data(), GL_STREAM_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, +slot, _constants[+slot]);
        _bound.constantsSet[+slot] = true;
    }

    void WebGlDevice::SetViewport(const Rect& rect) {
        if (!RequirePass("SetViewport")) {
            return;
        }
        const Optional<Rect> inside = ViewportInTarget(rect, _targetWidth, _targetHeight);
        _viewportEmpty = !inside;
        if (!inside) {
            return;
        }
        // GL takes whole pixels: the edges are rounded, so that neighbours still meet. Row 0 is the top, as the caller counts
        const auto left = static_cast<GLint>(std::lround(inside->x));
        const auto top = static_cast<GLint>(std::lround(inside->y));
        const auto right = static_cast<GLint>(std::lround(inside->x + inside->w));
        const auto bottom = static_cast<GLint>(std::lround(inside->y + inside->h));
        glViewport(left, top, right - left, bottom - top);
    }

    void WebGlDevice::SetScissor(const Rect& rect) {
        if (!RequirePass("SetScissor")) {
            return;
        }
        const Optional<GpuPixelRect> inside = ScissorInTarget(rect, _targetWidth, _targetHeight);
        _scissorEmpty = !inside;
        if (!inside) {
            return;
        }
        glScissor(static_cast<GLint>(inside->x), static_cast<GLint>(inside->y), static_cast<GLsizei>(inside->width), static_cast<GLsizei>(inside->height));
    }

    bool WebGlDevice::HasAllInputs() {
        if (const GpuValidation set = ValidateConstantsSet(_bound.pipeline->GetDesc(), _bound.constantsSet); !set) {
            Report(WebGlFault::Draw, set.error());
            return false;
        }
        if (const GpuValidation storage = ValidateStorageDraw(_bound.pipeline->GetDesc(), _bound.storage); !storage) {
            Report(WebGlFault::Draw, storage.error());
            return false;
        }
        for (uint32_t slot = 0; slot < _bound.pipeline->GetTextureSlotCount(); ++slot) {
            if (!_bound.textures[slot] && !_bound.depthTextures[slot] && !_bound.targetTextures[slot]) {
                Report(WebGlFault::Draw, Format("DrawIndexed without a texture in slot {}, which the shader reads", slot));
                return false;
            }
        }
        return true;
    }

    void WebGlDevice::BindForDraw(int64_t vertexStart) {
        const WebGlPipeline& pipeline = *_bound.pipeline;
        glBindFramebuffer(GL_FRAMEBUFFER, _framebuffer);
        glUseProgram(pipeline.GetGlProgram());
        glBindVertexArray(_vertexArray);
        glBindBuffer(GL_ARRAY_BUFFER, _bound.vertexBuffer);
        uint32_t used = PointAttributes(pipeline.GetVertexAttributes(), pipeline.GetDesc().vertexLayout.stride, vertexStart, 0);
        if (pipeline.GetDesc().IsInstanced()) {
            glBindBuffer(GL_ARRAY_BUFFER, _bound.instanceBuffer);
            used |= PointAttributes(pipeline.GetInstanceAttributes(), pipeline.GetDesc().instanceLayout.stride, _bound.instanceOffset, 1);
        }
        // An array left enabled by another pipeline would be checked against its own buffer, which may be gone
        for (uint32_t changed = used ^ _enabledAttributes, location = 0; changed != 0; changed >>= 1, ++location) {
            if ((changed & 1u) == 0) {
                continue;
            }
            if ((used & (1u << location)) != 0) {
                glEnableVertexAttribArray(location);
            } else {
                glDisableVertexAttribArray(location);
            }
        }
        _enabledAttributes = used;
        // Part of the vertex array, so after the array is bound
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, _bound.indexBuffer);
        for (uint32_t slot = 0; slot < pipeline.GetTextureSlotCount(); ++slot) {
            glActiveTexture(GL_TEXTURE0 + slot);
            uint32_t sampler = 0;  // a depth texture and a target are read by their own parameters
            if (_bound.textures[slot]) {
                glBindTexture(GL_TEXTURE_2D, _bound.textures[slot]->GetGlTexture());
                if (_bound.samplings[slot] != TextureSampling{}) {
                    sampler = FindSampler(_bound.samplings[slot]);
                }
            } else if (_bound.depthTextures[slot]) {
                glBindTexture(GL_TEXTURE_2D, _bound.depthTextures[slot]->GetGlTexture());
                _sampledUnits |= 1u << slot;
            } else {
                glBindTexture(GL_TEXTURE_2D, _bound.targetTextures[slot]->GetGlTexture());
                _sampledUnits |= 1u << slot;
            }
            BindSampler(slot, sampler);
        }
        if (pipeline.GetDesc().storageStride != 0) {
            glActiveTexture(GL_TEXTURE0 + kWebGlStorageUnit);
            glBindTexture(GL_TEXTURE_2D, _bound.storageTexture);
        }
        glActiveTexture(GL_TEXTURE0);
    }

    void WebGlDevice::BindSampler(uint32_t unit, uint32_t sampler) {
        const uint32_t bit = 1u << unit;
        if (sampler == 0 && (_samplerUnits & bit) == 0) {
            return;
        }
        glBindSampler(unit, sampler);
        _samplerUnits = sampler != 0 ? _samplerUnits | bit : _samplerUnits & ~bit;
    }

    uint32_t WebGlDevice::FindSampler(const TextureSampling& sampling) {
        uint32_t& sampler = _samplers[TextureSamplingIndex(sampling)];
        if (sampler == 0) {
            sampler = CreateWebGlSampler(sampling);
        }
        return sampler;
    }

    void WebGlDevice::DrawIndexedInstanced(uint32_t indexCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t instanceCount) {
        if (!RequirePass("DrawIndexed")) {
            return;
        }
        if (!_bound.pipeline) {
            Report(WebGlFault::Draw, "DrawIndexed without a pipeline");
            return;
        }
        if (_bound.vertexBuffer == 0 || _bound.indexCapacity == 0) {
            Report(WebGlFault::Draw, "DrawIndexed without a vertex buffer and an index buffer");
            return;
        }
        if (!HasAllInputs()) {
            return;
        }
        if (const GpuValidation inside = ValidateIndexRange(indexCount, firstIndex, _bound.indexCapacity); !inside) {
            Report(WebGlFault::Draw, inside.error());
            return;
        }
        if (const GpuValidation fits = ValidateInstancedDraw(_bound.pipeline->GetDesc(), _bound.instances, _bound.firstInstance, instanceCount); !fits) {
            Report(WebGlFault::Draw, fits.error());
            return;
        }
        // GL ES 3.0 adds no vertex offset at a draw: the attributes start that many vertices further instead, and never before their buffer
        const int64_t vertexStart = int64_t{_bound.vertexOffset} + int64_t{vertexOffset} * _bound.pipeline->GetDesc().vertexLayout.stride;
        if (vertexStart < 0) {
            Report(WebGlFault::Draw, "WebGL takes no vertex offset that starts before the vertices");
            return;
        }
        if (indexCount == 0 || instanceCount == 0 || _viewportEmpty || _scissorEmpty) {
            return;
        }
        BindForDraw(vertexStart);
        const GLenum indexType = _bound.indexType == IndexType::Uint16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
        glDrawElementsInstanced(GL_TRIANGLES, static_cast<GLsizei>(indexCount), indexType, AsOffset(int64_t{_bound.indexOffset} + int64_t{firstIndex} * IndexTypeSize(_bound.indexType)),
                                static_cast<GLsizei>(instanceCount));
        if (_pass == WebGlPassState::Recording) {
            const ITexture* texture = _bound.pipeline->GetTextureSlotCount() > 0 ? _bound.textures[0].Get() : nullptr;
            _backend->CountGpuDraw({}, texture, indexCount / kIndicesPerTriangle, instanceCount);
        }
    }

}  // namespace BECore
