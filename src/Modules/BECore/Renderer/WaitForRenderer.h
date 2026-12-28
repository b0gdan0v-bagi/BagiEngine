#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief `WaitIdle` of the current renderer if it is the one of @p rendererId, before what a frame in flight may still use is let go
     *
     * Another renderer has no frame that names the objects of the one before it.
     */
    inline void WaitForRenderer(uint64_t rendererId) {
        const IntrusivePtr<IRenderer>& renderer = CoreManager::GetRenderer();
        if (renderer && renderer->GetId() == rendererId) {
            renderer->WaitIdle();
        }
    }

}  // namespace BECore
