#include "UIDocumentLoader.h"

#include <BECore/UI/UIDocument.h>
#include <Generated/UIDocumentLoader.gen.hpp>

namespace BECore {

    UIDocumentLoader::UIDocumentLoader() : BackgroundResourceLoader(BE_TASK_LABEL("Load UI document")) {}

    bool UIDocumentLoader::CanLoad(StringView extension) const {
        return extension == ".ui.xml";
    }

    IntrusivePtr<IResource> UIDocumentLoader::Load(PoolString path) {
        auto document = UIDocument::Create();

        auto config = XmlConfig::Create();
        if (!config.LoadFromVirtualPath(path.ToStringView())) {
            LOG_ERROR("UIDocumentLoader: cannot load '{}'", path.ToStringView());
            document->SetFailed(path);
            return document;
        }

        document->SetLoaded(path, std::move(config));
        LOG_INFO("UIDocumentLoader: loaded '{}'", path.ToStringView());
        return document;
    }

}  // namespace BECore
