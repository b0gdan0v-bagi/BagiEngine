#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/RendererManager.h>

namespace BECore::Tests {

    /// The backend as the active renderer while it lives, which is what the texture loaders ask for
    class ScopedActiveRenderer {
    public:
        explicit ScopedActiveRenderer(IRenderer& renderer) {
            CoreManager::GetRendererManager().SetRenderer(IntrusivePtr<IRenderer>(&renderer));
        }
        ~ScopedActiveRenderer() {
            CoreManager::GetRendererManager().SetRenderer({});
        }
        ScopedActiveRenderer(const ScopedActiveRenderer&) = delete;
        ScopedActiveRenderer& operator=(const ScopedActiveRenderer&) = delete;
    };

}  // namespace BECore::Tests
