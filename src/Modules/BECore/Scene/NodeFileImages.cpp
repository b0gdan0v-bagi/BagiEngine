#include "NodeFileImages.h"

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlFieldDiff.h>

namespace BECore {

    NodeFileImages::NodeFileImages(const FileSystem& fileSystem) : _fileSystem(fileSystem), _files(MakeFileSystemNodeLoader(fileSystem)) {}

    bool NodeFileImages::Load(StringView ref, pugi::xml_document& out, String& error) {
        if (const auto found = _images.find(ref); found != _images.end()) {
            out.reset(*found->second.document);
            return true;
        }
        if (!_files(ref, out, error)) {
            return false;
        }
        Image& image = _images[String(ref)];
        image.document = MakeUnique<pugi::xml_document>();
        image.document->reset(out);
        ++_version;
        return true;
    }

    NodeFileLoader NodeFileImages::MakeLoader() {
        return [this](StringView ref, pugi::xml_document& out, String& error) { return Load(ref, out, error); };
    }

    void NodeFileImages::CollectChanges(Vector<Change>& out) {
        for (auto& [ref, image] : _images) {
            auto document = MakeUnique<pugi::xml_document>();
            String error;
            if (!_files(ref, *document, error)) {
                if (!image.unreadable) {
                    LOG_WARNING("Node file '{}' no longer loads, so the scenes keep what they have of it: {}", ref, error);
                    image.unreadable = true;
                }
                continue;
            }
            image.unreadable = false;
            if (XmlFieldDiff::CompactText(document->document_element()) != XmlFieldDiff::CompactText(image.document->document_element())) {
                out.push_back({ref, eastl::move(document)});
            }
        }
    }

    void NodeFileImages::Take(Vector<Change>&& changes) {
        for (Change& change : changes) {
            _images[change.ref].document = eastl::move(change.document);
            ++_version;
        }
        changes.clear();
    }

    Optional<NodeFileImages::Change> NodeFileImages::CopyImage(StringView ref) const {
        const auto found = _images.find(ref);
        if (found == _images.end()) {
            return {};
        }
        auto document = MakeUnique<pugi::xml_document>();
        document->reset(*found->second.document);
        return Change{String(ref), eastl::move(document)};
    }

    bool LoadFromNodeFileImages(StringView ref, pugi::xml_document& out, String& error) {
        return CoreManager::GetNodeFileImages().Load(ref, out, error);
    }

}  // namespace BECore
