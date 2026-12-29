#pragma once

#include <BECore/Application/ApplicationMainAccess.h>
#include <BECore/Application/ApplicationOptions.h>
#include <BECore/MainWindow/MainWindowAccessor.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/ReflectionMarkers.h>

namespace BECore {

    struct ApplicationConfig;

    class [[deprecated("use CreateSdlApplication")]] IApplicationFabric : public RefCounted, public ApplicationMainAccess, public MainWindowAccessor {
        BE_CLASS(IApplicationFabric, FACTORY_BASE)
    public:
        IApplicationFabric() = default;
        ~IApplicationFabric() override = default;

        BE_FUNCTION virtual bool Create(const ApplicationConfig& config, const ApplicationOptions& options) = 0;
    };

}  // namespace BECore
