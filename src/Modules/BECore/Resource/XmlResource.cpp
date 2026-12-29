#include <BECore/Resource/XmlResource.h>
#include <Generated/XmlResource.gen.hpp>

namespace BECore {

    IntrusivePtr<XmlResource> XmlResource::Create() {
        return New<XmlResource>();
    }

    uint64_t XmlResource::GetMemoryUsage() const {
        // The size of the XML document itself is not counted.
        return sizeof(*this) + GetPath().ToStringView().size();
    }

    PoolString XmlResource::GetTypeName() const {
        return "XmlResource"_intern;
    }

    XmlNode XmlResource::GetRoot() const {
        return _config.GetRoot();
    }

    const XmlConfig& XmlResource::GetConfig() const {
        return _config;
    }

    void XmlResource::SetLoaded(PoolString path, XmlConfig config) {
        _config = std::move(config);
        MarkLoaded(path);
    }

    void XmlResource::SetFailed(PoolString path) {
        MarkFailed(path);
    }

}  // namespace BECore
