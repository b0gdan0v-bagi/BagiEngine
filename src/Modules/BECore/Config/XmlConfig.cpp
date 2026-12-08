#include "XmlConfig.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>

namespace BECore {

    XmlConfig XmlConfig::Create() {
        auto doc = BECore::New<XmlDocument>();
        return XmlConfig(std::move(doc));
    }

    bool XmlConfig::LoadFromVirtualPath(StringView virtualPath) {
        return LoadDocumentFromVirtualPath(virtualPath);
    }

    bool XmlConfig::LoadFromVirtualPath(StringView virtualPath) const {
        return LoadDocumentFromVirtualPath(virtualPath);
    }

    bool XmlConfig::LoadDocumentFromVirtualPath(StringView virtualPath) const {
        const Path resolvedPath = CoreManager::GetFileSystem().ResolvePath(virtualPath);
        if (resolvedPath.Empty()) {
            return false;
        }
        return _doc->LoadFromFile(resolvedPath);
    }

    bool XmlConfig::LoadFromFile(const Path& filepath) {
        return _doc->LoadFromFile(filepath);
    }

    bool XmlConfig::LoadFromFile(const Path& filepath) const {
        return _doc->LoadFromFile(filepath);
    }

    bool XmlConfig::LoadFromString(StringView xmlContent) {
        return _doc->LoadFromString(xmlContent);
    }

    bool XmlConfig::LoadFromString(StringView xmlContent) const {
        return _doc->LoadFromString(xmlContent);
    }

    bool XmlConfig::SaveToFile(const Path& filepath) const {
        return _doc->SaveToFile(filepath);
    }

    XmlNode XmlConfig::GetRoot() const {
        return _doc->GetRoot();
    }

    void XmlConfig::Clear() {
        _doc->Clear();
    }

    bool XmlConfig::IsLoaded() const {
        return _doc->IsLoaded();
    }

}  // namespace BECore
