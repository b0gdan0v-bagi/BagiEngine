#include "UIDocument.h"

#include <BECore/Config/StringXmlWriter.h>
#include <BECore/File/Path.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <EASTL/algorithm.h>
#include <Generated/UIDocument.gen.hpp>

namespace BECore {

    IntrusivePtr<UIDocument> UIDocument::Create() {
        return New<UIDocument>();
    }

    uint64_t UIDocument::GetMemoryUsage() const {
        return sizeof(*this) + GetPath().ToStringView().size();
    }

    PoolString UIDocument::GetTypeName() const {
        return "UIDocument"_intern;
    }

    bool UIDocument::Instantiate(UIScreenContent& content) const {
        content = UIScreenContent{};
        if (GetState() != ResourceState::Loaded) {
            return false;
        }

        XmlDeserializer deserializer;
        if (!deserializer.LoadFromXmlNode(_config.GetRoot())) {
            LOG_ERROR("UIDocument: '{}' has no root element", GetPath().ToStringView());
            return false;
        }
        content.Deserialize(deserializer);

        for (const auto& error : deserializer.GetErrors()) {
            LOG_ERROR("UIDocument: '{}' line {}: {} ({})", GetPath().ToStringView(), error.line, error.errorMessage, error.path);
        }
        return !deserializer.HasErrors();
    }

    bool UIDocument::Links(StringView path) const {
        return eastl::any_of(_links.begin(), _links.end(), [path](const String& link) { return PathIsUnder(link, path); });
    }

    bool UIDocument::HasSameContent(const UIDocument& other) const {
        return GetState() == ResourceState::Loaded && other.GetState() == ResourceState::Loaded && GetContentText() == other.GetContentText();
    }

    String UIDocument::GetContentText() const {
        StringXmlWriter writer;
        _config.GetRoot().GetPugiNode().print(writer, "", pugi::format_raw);
        return std::move(writer.text);
    }

    void UIDocument::SetLinks(Vector<String> links) {
        _links = std::move(links);
    }

    void UIDocument::SetLoaded(PoolString path, XmlConfig config) {
        _config = std::move(config);
        MarkLoaded(path);
    }

    void UIDocument::SetFailed(PoolString path) {
        MarkFailed(path);
    }

}  // namespace BECore
