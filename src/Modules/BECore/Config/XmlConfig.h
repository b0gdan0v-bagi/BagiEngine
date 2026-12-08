#pragma once

#include <BECore/Assert/AssertMacros.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/File/Path.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <utility>

namespace BECore {

    class XmlConfig {

    public:
        ~XmlConfig() = default;

        static XmlConfig Create();

        [[nodiscard]] bool LoadFromVirtualPath(StringView virtualPath);
        [[nodiscard]] bool LoadFromFile(const Path& filepath);
        [[nodiscard]] bool LoadFromString(StringView xmlContent);

        // For code that still loads into a `const XmlConfig`
        [[nodiscard]] [[deprecated("load into a non-const XmlConfig")]] bool LoadFromVirtualPath(StringView virtualPath) const;
        [[nodiscard]] [[deprecated("load into a non-const XmlConfig")]] bool LoadFromFile(const Path& filepath) const;
        [[nodiscard]] [[deprecated("load into a non-const XmlConfig")]] bool LoadFromString(StringView xmlContent) const;

        [[nodiscard]] bool SaveToFile(const Path& filepath) const;
        [[nodiscard]] bool IsLoaded() const;

        [[nodiscard]] XmlNode GetRoot() const;

        void Clear();

    private:
        explicit XmlConfig(IntrusivePtr<XmlDocument> doc) : _doc(std::move(doc)) {
            ASSERT(_doc);
        }

        bool LoadDocumentFromVirtualPath(StringView virtualPath) const;

        IntrusivePtr<XmlDocument> _doc;
    };

}  // namespace BECore
