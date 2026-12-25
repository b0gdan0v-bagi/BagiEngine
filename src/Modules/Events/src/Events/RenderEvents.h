#pragma once

#include <BECore/PoolString/PoolString.h>
#include <Events/EventBase.h>

namespace BECore {
    namespace RenderEvents {

        struct NewFrameEvent : public EventBase<NewFrameEvent> {};
        struct RenderPresentEvent : public EventBase<RenderPresentEvent> {};

        /// Phase 1 of a device reset, sent by the renderer backend before it destroys its own handles: the GPU lost what it held (every
        /// texture, or with @c targetsOnly only the pictures of the render targets). Drop every handle of IRenderer::CreateTexture() you
        /// keep, make none and draw nothing; the order among listeners does not matter.
        /// Where the backend has an IGpuDevice, a whole-device reset also takes the device and everything made on it (buffers, pipelines,
        /// depth textures, an app's own Renderer3D): a holder calls Reset() or lets go of them here
        struct DeviceResetEvent : public EventBase<DeviceResetEvent> {
            bool targetsOnly = false;

            explicit DeviceResetEvent(bool targets) : targetsOnly(targets) {}
        };

        /// Phase 2, after the backend made its own textures again (also for @c targetsOnly): the renderer is whole, make again what you
        /// dropped on DeviceResetEvent
        struct DeviceRestoredEvent : public EventBase<DeviceRestoredEvent> {
            bool targetsOnly = false;

            explicit DeviceRestoredEvent(bool targets) : targetsOnly(targets) {}
        };

        /// `ShaderLibrary::Replace` put a newer build of the shader @c shader (its `ShaderId`) in place; what was made from the old one is stale
        struct ShaderReplacedEvent : public EventBase<ShaderReplacedEvent> {
            PoolString shader;

            explicit ShaderReplacedEvent(PoolString replaced) : shader(replaced) {}
        };

        // Emitted by ImGuiWidget, handled by every renderer backend.
        struct ImGuiInitEvent : public EventBase<ImGuiInitEvent> {};
        struct ImGuiShutdownEvent : public EventBase<ImGuiShutdownEvent> {};
        struct ImGuiNewFrameEvent : public EventBase<ImGuiNewFrameEvent> {};
        struct ImGuiRenderEvent : public EventBase<ImGuiRenderEvent> {};

    }  // namespace RenderEvents
}  // namespace BECore
