#include "ContentRoot.h"

#include <BECore/FileSystem/MountPoints.h>

namespace BECore {

    namespace {

        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr char kSeparator = '/';
        constexpr char kHiddenPrefix = '.';

        /// Whether any name of @p path (`/` separated) starts with a dot
        bool HasHiddenName(StringView path) {
            size_t begin = 0;
            while (begin < path.size()) {
                if (path[begin] == kHiddenPrefix) {
                    return true;
                }
                const size_t end = path.find(kSeparator, begin);
                if (end == StringView::npos) {
                    break;
                }
                begin = end + 1;
            }
            return false;
        }

        /// The rule @p root breaks, or null; the texts are literals for the message of an `ASSERT`
        const char* RefusalOf(const ContentRoot& root, const Vector<ContentRoot>& registered) {
            if (root.name.empty() || root.mount.empty() || root.folder.empty()) {
                return "a content root needs a name, a mount point and a folder";
            }
            if (root.mount == MountPoints::config.View()) {
                return "the mount point config belongs to the config cook";
            }
            if (root.part == AssetPurpose::Common) {
                return "the part of a content root is sim, visual or editor";
            }
            if (BinarySuffixOf(root.suffix).empty()) {
                return "the suffix of a content root ends in .xml after a name";
            }
            for (const ContentRoot& other : registered) {
                if (other.name == root.name) {
                    return "a content root name is registered once";
                }
            }
            for (size_t i = 0; i < root.types.size(); ++i) {
                const StringView folder = root.types[i].folder;
                if (folder.empty() || folder.find(kSeparator) != StringView::npos || folder.front() == kHiddenPrefix) {
                    return "a type folder is one folder name, not empty and not hidden";
                }
                for (size_t j = 0; j < i; ++j) {
                    if (root.types[j].folder == folder) {
                        return "a type folder of a content root is registered once";
                    }
                }
            }
            return nullptr;
        }

    }  // namespace

    String BinarySuffixOf(StringView suffix) {
        if (suffix.size() <= kXmlExtension.size() || !suffix.ends_with(kXmlExtension)) {
            return {};
        }
        String binary(suffix.substr(0, suffix.size() - kXmlExtension.size()));
        binary.append(kBinaryExtension.data(), kBinaryExtension.size());
        return binary;
    }

    ContentPathClass ClassifyContentPath(const ContentRoot& root, StringView pathBelowFolder) {
        ContentPathClass result;
        if (HasHiddenName(pathBelowFolder)) {
            result.reason = "a hidden file is no content";
            return result;
        }
        const String binarySuffix = BinarySuffixOf(root.suffix);
        const bool isXml = pathBelowFolder.ends_with(root.suffix);
        const bool isBinary = !binarySuffix.empty() && pathBelowFolder.ends_with(StringView(binarySuffix));
        if (!isXml && !isBinary) {
            return result;
        }
        const StringView suffix = isXml ? root.suffix : StringView(binarySuffix);

        const size_t slash = pathBelowFolder.find(kSeparator);
        if (slash == StringView::npos) {
            result.kind = ContentPathKind::Misplaced;
            result.reason = Format("a document lies in the folder of its type, not directly in '{}'", root.folder);
            return result;
        }
        const StringView typeFolder = pathBelowFolder.substr(0, slash);
        for (size_t i = 0; i < root.types.size(); ++i) {
            if (root.types[i].folder == typeFolder) {
                const StringView below = pathBelowFolder.substr(slash + 1);
                result.kind = isXml ? ContentPathKind::Xml : ContentPathKind::Binary;
                result.typeIndex = i;
                result.name = String(below.substr(0, below.size() - suffix.size()));
                return result;
            }
        }
        result.kind = ContentPathKind::Misplaced;
        result.reason = Format("no type is registered for the folder '{}' of the content root", typeFolder);
        return result;
    }

    ContentRootRegistry& ContentRootRegistry::GetInstance() {
        static ContentRootRegistry instance;
        return instance;
    }

    void ContentRootRegistry::Register(const ContentRoot& root) {
        const char* refusal = RefusalOf(root, _roots);
        ASSERT(refusal == nullptr, refusal);
        if (refusal != nullptr) {
            return;
        }
        _roots.push_back(root);
    }

    const ContentRoot* ContentRootRegistry::Find(StringView name) const {
        for (const ContentRoot& root : _roots) {
            if (root.name == name) {
                return &root;
            }
        }
        return nullptr;
    }

    Optional<ContentDocumentRef> ContentRootRegistry::FindDocument(StringView configName) const {
        for (const ContentRoot& root : _roots) {
            // A root name may hold a `/`, so each root is tried with its whole name
            if (configName.size() <= root.name.size() + 1 || configName.substr(0, root.name.size()) != root.name || configName[root.name.size()] != kSeparator) {
                continue;
            }
            const StringView rest = configName.substr(root.name.size() + 1);
            const size_t folderEnd = rest.find(kSeparator);
            if (folderEnd == StringView::npos || folderEnd + 1 >= rest.size()) {
                continue;
            }
            for (size_t i = 0; i < root.types.size(); ++i) {
                if (root.types[i].folder == rest.substr(0, folderEnd)) {
                    return ContentDocumentRef{&root, i, rest.substr(folderEnd + 1)};
                }
            }
        }
        return std::nullopt;
    }

}  // namespace BECore
