#pragma once

#include <Events/EventBase.h>

namespace BECore {
    namespace RenderEvents {

        struct NewFrameEvent : public EventBase<NewFrameEvent> {};
        struct RenderPresentEvent : public EventBase<RenderPresentEvent> {};

        /// The GPU lost what it held: SDL_EVENT_RENDER_DEVICE_RESET (every texture is gone, a phone that made a new GL context), or with
        /// @c targetsOnly SDL_EVENT_RENDER_TARGETS_RESET (only the pictures of the render targets). The renderer backend makes its textures
        /// again in the handler; whoever keeps a texture from IRenderer::CreateTexture() makes it again after this
        struct DeviceResetEvent : public EventBase<DeviceResetEvent> {
            bool targetsOnly = false;

            explicit DeviceResetEvent(bool targets) : targetsOnly(targets) {}
        };

        // Emitted by ImGuiWidget, handled by every renderer backend.
        struct ImGuiInitEvent : public EventBase<ImGuiInitEvent> {};
        struct ImGuiShutdownEvent : public EventBase<ImGuiShutdownEvent> {};
        struct ImGuiNewFrameEvent : public EventBase<ImGuiNewFrameEvent> {};
        struct ImGuiRenderEvent : public EventBase<ImGuiRenderEvent> {};

    }  // namespace RenderEvents
}  // namespace BECore
