#include "SDL3ApplicationFabric.h"

#include <CoreSDL/SDLApplication.h>

// The generated code names the deprecated class
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
#pragma warning(disable : 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
#include <Generated/SDL3ApplicationFabric.gen.hpp>
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

namespace BECore {

    bool SDL3ApplicationFabric::Create(const ApplicationConfig& config, const ApplicationOptions& options) {
        return CreateSdlApplication(config, options);
    }

}  // namespace BECore
