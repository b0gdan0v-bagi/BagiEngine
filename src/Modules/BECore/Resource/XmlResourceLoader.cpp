#include <BECore/Resource/XmlResourceLoader.h>
#include <Generated/XmlResourceLoader.gen.hpp>

namespace BECore {

    XmlResourceLoader::XmlResourceLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load XML resource")) {}

    bool XmlResourceLoader::CanLoad(StringView extension) const {
        return extension == ".xml";
    }

    IntrusivePtr<IResource> XmlResourceLoader::Load(PoolString path) {
        auto resource = XmlResource::Create();

        auto config = XmlConfig::Create();
        if (!config.LoadFromVirtualPath(path.ToStringView())) {
            LOG_ERROR("Failed to load XML resource: {}", path.ToStringView());
            resource->SetFailed(path);
            return resource;
        }

        resource->SetLoaded(path, std::move(config));
        LOG_INFO("Loaded XML resource: {}", path.ToStringView());

        return resource;
    }

}  // namespace BECore
