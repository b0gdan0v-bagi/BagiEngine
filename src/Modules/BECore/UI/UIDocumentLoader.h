#pragma once

#include <BECore/Resource/BackgroundResourceLoader.h>

namespace BECore {

    /**
     * @brief Loads `.ui.xml` files into UIDocument resources.
     *
     * Parses the XML only (no element is created and no GPU is touched), so it may run on a pool thread. ResourceManager picks it for "x.ui.xml" before
     * XmlResourceLoader, which takes the plain ".xml".
     */
    class UIDocumentLoader : public BackgroundResourceLoader {
        BE_CLASS(UIDocumentLoader)
    public:
        UIDocumentLoader();
        ~UIDocumentLoader() override = default;

        bool CanLoad(StringView extension) const override;

    private:
        IntrusivePtr<IResource> Load(PoolString path) override;
    };

}  // namespace BECore
