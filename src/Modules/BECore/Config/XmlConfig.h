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

        [[nodiscard]] bool SaveToFile(const Path& filepath) const;
        [[nodiscard]] bool IsLoaded() const;

        [[nodiscard]] XmlNode GetRoot() const;

        void Clear();

    private:
        explicit XmlConfig(IntrusivePtr<XmlDocument> doc) : _doc(std::move(doc)) {
            ASSERT(_doc);
        }

        IntrusivePtr<XmlDocument> _doc;
    };

}  // namespace BECore
