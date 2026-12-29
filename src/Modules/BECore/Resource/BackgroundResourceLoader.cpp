#include "BackgroundResourceLoader.h"

#include <Generated/BackgroundResourceLoader.gen.hpp>
#include <TaskSystem/Awaitables.h>

namespace BECore {

    Task<IntrusivePtr<IResource>> BackgroundResourceLoader::LoadAsync(PoolString path) {
        co_await SwitchToBackground(TaskPriority::Normal, _label);
        co_return Load(path);
    }

    IntrusivePtr<IResource> BackgroundResourceLoader::LoadSync(PoolString path) {
        return Load(path);
    }

}  // namespace BECore
