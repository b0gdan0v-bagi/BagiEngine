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

    ResourceState UIDocument::GetState() const {
        return _state;
    }

    PoolString UIDocument::GetPath() const {
        return _path;
    }

    uint64_t UIDocument::GetMemoryUsage() const {
        return sizeof(*this) + _path.ToStringView().size();
    }

    PoolString UIDocument::GetTypeName() const {
        return "UIDocument"_intern;
    }

    bool UIDocument::Instantiate(UIScreenContent& content) const {
        content = UIScreenContent{};
        if (_state != ResourceState::Loaded) {
            return false;
        }

        XmlDeserializer deserializer;
        if (!deserializer.LoadFromXmlNode(_config.GetRoot())) {
            LOG_ERROR("UIDocument: '{}' has no root element", _path.ToStringView());
            return false;
        }
        content.Deserialize(deserializer);

        for (const auto& error : deserializer.GetErrors()) {
            LOG_ERROR("UIDocument: '{}' line {}: {} ({})", _path.ToStringView(), error.line, error.errorMessage, error.path);
        }
        return !deserializer.HasErrors();
    }

    bool UIDocument::Links(StringView path) const {
        return eastl::any_of(_links.begin(), _links.end(), [path](const String& link) { return PathIsUnder(link, path); });
    }

    bool UIDocument::HasSameContent(const UIDocument& other) const {
        return _state == ResourceState::Loaded && other._state == ResourceState::Loaded && GetContentText() == other.GetContentText();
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
        _path = path;
        _config = std::move(config);
        _state = ResourceState::Loaded;
    }

    void UIDocument::SetFailed(PoolString path) {
        _path = path;
        _state = ResourceState::Failed;
    }

}  // namespace BECore
