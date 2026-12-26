#include "ExportStreamed.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <Widgets/Export/ExportProject.h>

namespace BECore {

    namespace {

        constexpr StringView kConfigFolder = "config";
        constexpr StringView kContentFolders[] = {"assets", "config"};
        constexpr StringView kStreamedFolderName = "streamed";
        constexpr StringView kStreamedRefPrefix = "streamed/";
        constexpr StringView kStreamedConfigPrefix = "config/streamed/";
        constexpr StringView kStreamedAssetPrefix = "assets/streamed/";
        // The virtual root of a project's pack, BE_WEB_PROJECT_ROOT of cmake/BagiWeb.cmake
        constexpr StringView kPackRoot = "/bagi/project";
        // A page compiles no shader, so the script publishes no source
        constexpr StringView kShaderSourceSuffixes[] = {".slang", ".slangh"};
        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr StringView kNodeTag = "node";
        constexpr const char* kRefAttribute = "ref";
        // What may stand before a path, and end it, inside a value
        constexpr StringView kBeforePath = "\"'>";
        constexpr StringView kEndsPath = "\"'<";
        constexpr StringView kSpaces = " \t\n\r\f\v";

        constexpr StringView kNamesAStreamedFile = "The page has no streamed file when the scene loads: move what the scene names out of "
                                                   "streamed/, or leave it to a piece of a WorldStreamingComponent";

        /// What a document names that a page may not have
        struct ContentNames {
            /// Of the `<node ref>` elements, in document order
            Vector<String> references;
            /// The paths below assets/streamed/ that a value or a text starts
            Vector<String> assets;
        };

        void AddStreamedAssets(StringView value, Vector<String>& assets) {
            size_t start = 0;
            while (true) {
                const size_t at = value.find_first_not_of(kSpaces.data(), start, kSpaces.size());
                if (at == StringView::npos) {
                    return;
                }
                if (value.substr(at).starts_with(kStreamedAssetPrefix)) {
                    const size_t end = value.find_first_of(kEndsPath.data(), at, kEndsPath.size());
                    const StringView path = value.substr(at, end == StringView::npos ? StringView::npos : end - at);
                    assets.emplace_back(path.data(), path.size());
                }
                const size_t before = value.find_first_of(kBeforePath.data(), at, kBeforePath.size());
                if (before == StringView::npos) {
                    return;
                }
                start = before + 1;
            }
        }

        class NameCollector final : public pugi::xml_tree_walker {
        public:
            explicit NameCollector(ContentNames& names) : _names(names) {}

            bool for_each(pugi::xml_node& node) override {
                if (node.type() == pugi::node_element) {
                    if (StringView(node.name()) == kNodeTag) {
                        if (const pugi::xml_attribute ref = node.attribute(kRefAttribute)) {
                            _names.references.emplace_back(ref.value());
                        }
                    }
                    for (const pugi::xml_attribute attribute : node.attributes()) {
                        AddStreamedAssets(attribute.value(), _names.assets);
                    }
                } else if (node.type() == pugi::node_pcdata) {
                    AddStreamedAssets(node.value(), _names.assets);
                }
                return true;
            }

        private:
            ContentNames& _names;
        };

        /// Comments and CDATA are not read; nothing for a file that does not parse
        Optional<ContentNames> ReadContentNames(const Path& file) {
            XmlDocument document;
            if (!document.LoadFromFile(file)) {
                return {};
            }
            ContentNames names;
            NameCollector collector(names);
            // The document and not its root element: the script reads all the text of the file
            document.GetRoot().GetPugiNode().parent().traverse(collector);
            return names;
        }

        /// A file of config/ that a `<node ref>` can name
        struct NodeFile {
            String ref;
            /// Below the project, with the extension of the file
            String path;
            bool isXml = false;
            /// The references the file nests, read once
            Optional<Vector<String>> nested;
            bool visited = false;
        };

        /// Sorted by reference; a reference with both files is read from the `.xml`
        std::expected<Vector<NodeFile>, String> ReadNodeFiles(const Path& project) {
            Vector<NodeFile> nodes;
            const auto walked = WalkExportContent(project / kConfigFolder, [&nodes](const Path& relative, FileKind kind) -> std::expected<void, String> {
                const StringView name = relative.View();
                const StringView extension = PathExtension(name);
                if (kind != FileKind::File || (extension != kXmlExtension && extension != kBinaryExtension)) {
                    return {};
                }
                const StringView ref = name.substr(0, name.size() - extension.size());
                if (IsValidNodeRef(ref)) {
                    nodes.push_back(NodeFile{String(ref.data(), ref.size()), Format("{}/{}", kConfigFolder, name), extension == kXmlExtension, {}, false});
                }
                return {};
            });
            if (!walked) {
                return std::unexpected(walked.error());
            }
            eastl::sort(nodes.begin(), nodes.end(), [](const NodeFile& left, const NodeFile& right) { return left.ref != right.ref ? left.ref < right.ref : left.isXml > right.isXml; });
            nodes.erase(eastl::unique(nodes.begin(), nodes.end(), [](const NodeFile& left, const NodeFile& right) { return left.ref == right.ref; }), nodes.end());
            return nodes;
        }

        NodeFile* FindNodeFile(Vector<NodeFile>& nodes, const String& ref) {
            const auto found = eastl::lower_bound(nodes.begin(), nodes.end(), ref, [](const NodeFile& node, const String& value) { return node.ref < value; });
            return found != nodes.end() && found->ref == ref ? &*found : nullptr;
        }

        /// Adds the streamed node files that @p ref needs: its own and what it nests, at any depth
        void AddNeededFiles(const Path& project, Vector<NodeFile>& nodes, const String& ref, Vector<String>& needed) {
            NodeFile* node = FindNodeFile(nodes, ref);
            if (node == nullptr || node->visited) {
                return;
            }
            node->visited = true;
            if (StringView(node->path.data(), node->path.size()).starts_with(kStreamedConfigPrefix)) {
                needed.push_back(node->path);
            }
            if (!node->isXml) {
                return;
            }
            if (!node->nested) {
                // A file that does not parse nests nothing: only a scene that loads it is refused
                Optional<ContentNames> names = ReadContentNames(project / node->path);
                node->nested = names ? eastl::move(names->references) : Vector<String>{};
            }
            for (const String& nested : *node->nested) {
                AddNeededFiles(project, nodes, nested, needed);
            }
        }

        std::expected<void, String> CheckScene(const Path& project, Vector<NodeFile>& nodes) {
            const Path scene = project / kConfigFolder / Format("{}.xml", kSceneConfigName);
            if (!GetFileInfo(scene)) {
                return {};
            }
            Vector<String> problems;
            Vector<Path> pending{scene};
            // Grows while it is walked: a node file that the scene brings is read in turn
            for (size_t at = 0; at < pending.size(); ++at) {
                const Path file = pending[at];
                const Optional<ContentNames> names = ReadContentNames(file);
                if (!names) {
                    return std::unexpected(Format("'{}' cannot be read as XML", file.View()));
                }
                for (const String& asset : names->assets) {
                    problems.push_back(Format("{} names \"{}\"", file.View(), asset));
                }
                for (const String& ref : names->references) {
                    if (StringView(ref.data(), ref.size()).starts_with(kStreamedRefPrefix)) {
                        problems.push_back(Format("{} names <node ref=\"{}\">", file.View(), ref));
                        continue;
                    }
                    NodeFile* node = FindNodeFile(nodes, ref);
                    if (node == nullptr || node->visited) {
                        continue;
                    }
                    node->visited = true;
                    if (node->isXml) {
                        pending.push_back(project / node->path);
                    }
                }
            }
            if (problems.empty()) {
                return {};
            }
            String sentence;
            for (const String& problem : problems) {
                sentence += problem;
                sentence.push_back('\n');
            }
            sentence.append(kNamesAStreamedFile.data(), kNamesAStreamedFile.size());
            return std::unexpected(eastl::move(sentence));
        }

        std::expected<void, String> AddStreamedFiles(const Path& project, StringView contentFolder, Vector<ExportStreamedFile>& files) {
            const Path folder = project / contentFolder / kStreamedFolderName;
            const Optional<FileInfo> info = GetFileInfo(folder);
            if (!info || info->kind != FileKind::Directory) {
                return {};
            }
            return WalkExportContent(folder, [&](const Path& relative, FileKind kind) -> std::expected<void, String> {
                const StringView extension = PathExtension(relative.View());
                if (kind != FileKind::File || eastl::find(eastl::begin(kShaderSourceSuffixes), eastl::end(kShaderSourceSuffixes), extension) != eastl::end(kShaderSourceSuffixes)) {
                    return {};
                }
                const Optional<FileInfo> file = GetFileInfo(folder / relative);
                if (!file) {
                    return std::unexpected(Format("'{}' cannot be read", (folder / relative).View()));
                }
                files.push_back(ExportStreamedFile{Format("{}/{}/{}", contentFolder, kStreamedFolderName, relative.View()), file->size});
                return {};
            });
        }

        /// As Python's `html.escape`
        String HtmlEscaped(StringView text) {
            String escaped;
            for (const char byte : text) {
                switch (byte) {
                    case '&':
                        escaped += "&amp;";
                        break;
                    case '<':
                        escaped += "&lt;";
                        break;
                    case '>':
                        escaped += "&gt;";
                        break;
                    case '"':
                        escaped += "&quot;";
                        break;
                    case '\'':
                        escaped += "&#x27;";
                        break;
                    default:
                        escaped.push_back(byte);
                        break;
                }
            }
            return escaped;
        }

        /// As Python's `urllib.parse.quote`: a path, so `/` stays
        String QuotedUrlPath(StringView path) {
            constexpr StringView kHexDigits = "0123456789ABCDEF";
            constexpr StringView kPlainMarks = "_.-~/";
            constexpr unsigned kNibbleBits = 4;
            constexpr unsigned kNibbleMask = 0xF;
            String quoted;
            for (const char symbol : path) {
                const bool plain = (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') || (symbol >= '0' && symbol <= '9') || kPlainMarks.find(symbol) != StringView::npos;
                if (plain) {
                    quoted.push_back(symbol);
                    continue;
                }
                const unsigned byte = static_cast<uint8_t>(symbol);
                quoted.push_back('%');
                quoted.push_back(kHexDigits[byte >> kNibbleBits]);
                quoted.push_back(kHexDigits[byte & kNibbleMask]);
            }
            return quoted;
        }

        String IndexText(const Path& project, const Vector<ExportStreamedFile>& files, Vector<NodeFile>& nodes) {
            String text = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<streamed>\n";
            for (const ExportStreamedFile& file : files) {
                const String url = Format("{}/{}", kExportStreamedFolder, QuotedUrlPath(StringView(file.path.data(), file.path.size())));
                text += Format("  <file path=\"{}\" root=\"{}\" url=\"{}\" size=\"{}\"/>\n", HtmlEscaped(StringView(file.path.data(), file.path.size())), kPackRoot,
                               HtmlEscaped(StringView(url.data(), url.size())), file.size);
            }
            Vector<String> needed;
            for (size_t at = 0; at < nodes.size(); ++at) {
                for (NodeFile& node : nodes) {
                    node.visited = false;
                }
                needed.clear();
                const String& ref = nodes[at].ref;
                AddNeededFiles(project, nodes, ref, needed);
                if (needed.empty()) {
                    continue;
                }
                eastl::sort(needed.begin(), needed.end());
                text += Format("  <node ref=\"{}\">\n", HtmlEscaped(StringView(ref.data(), ref.size())));
                for (const String& path : needed) {
                    text += Format("    <file path=\"{}\"/>\n", HtmlEscaped(StringView(path.data(), path.size())));
                }
                text += "  </node>\n";
            }
            text += "</streamed>\n";
            return text;
        }

    }  // namespace

    std::expected<ExportStreamed, String> ReadExportStreamed(const Path& project) {
        auto nodes = ReadNodeFiles(project);
        if (!nodes) {
            return std::unexpected(nodes.error());
        }
        // With no streamed file too: a scene can name one that is not there
        if (auto checked = CheckScene(project, *nodes); !checked) {
            return std::unexpected(checked.error());
        }
        ExportStreamed result;
        for (const StringView folder : kContentFolders) {
            if (auto added = AddStreamedFiles(project, folder, result.files); !added) {
                return std::unexpected(added.error());
            }
        }
        if (result.files.empty()) {
            return result;
        }
        eastl::sort(result.files.begin(), result.files.end(), [](const ExportStreamedFile& left, const ExportStreamedFile& right) { return left.path < right.path; });
        result.index = IndexText(project, result.files, *nodes);
        return result;
    }

}  // namespace BECore
