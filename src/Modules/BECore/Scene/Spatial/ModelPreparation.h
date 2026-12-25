#pragma once

#include <BECore/Model/ModelImageDecode.h>
#include <BECore/Model/ModelResource.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Utils/PassKey.h>

namespace BECore {

    class SceneSpatialSystem;

    /**
     * @brief A model on its way to the renderer (SceneSpatialSystem::PrepareModel())
     *
     * Whoever waits for the model holds it until the components that draw it are attached; once nobody does, what was made for it goes.
     */
    class ModelPreparation final : public RefCounted {
    public:
        ModelPreparation(PassKey<SceneSpatialSystem>, IntrusivePtr<ModelResource> resource) : _resource(std::move(resource)) {}

    private:
        friend class SceneSpatialSystem;

        const IntrusivePtr<ModelResource> _resource;
        IntrusivePtr<ModelImageDecode> _decode;  // while its images are on the way or wait for the upload
    };

}  // namespace BECore
