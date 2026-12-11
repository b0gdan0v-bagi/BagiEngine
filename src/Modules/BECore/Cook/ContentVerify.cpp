#include "ContentVerify.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr StringView kLayerFolderPrefix = "layer";
        constexpr StringView kConfigFolder = "config";
        constexpr StringView kEndOfText = "<end of text>";
        constexpr StringView kEllipsis = "...";

        void Fail(CookReport& report, size_t layer, StringView path, String message) {
            CookRow& row = report.rows.emplace_back();
            row.layer = layer;
            row.path = String(path);
            row.outcome = CookOutcome::Failed;
            row.messages.push_back(eastl::move(message));
        }

        void FailRoot(CookReport& report, size_t layer, const ContentRoot& root, StringView path, String message) {
            Fail(report, layer, path, eastl::move(message));
            report.rows.back().mount = String(root.mount);
        }

        bool IsDirectory(const Path& path) {
            const Optional<FileInfo> info = GetFileInfo(path);
            return info.has_value() && info->kind == FileKind::Directory;
        }

        Vector<StringView> SplitLines(StringView text) {
            Vector<StringView> lines;
            size_t begin = 0;
            while (begin <= text.size()) {
                const size_t end = text.find('\n', begin);
                if (end == StringView::npos) {
                    if (begin < text.size()) {
                        lines.push_back(text.substr(begin));
                    }
                    break;
                }
                lines.push_back(text.substr(begin, end - begin));
                begin = end + 1;
            }
            return lines;
        }

        /// The line @p index of @p lines in quotes and cut to the limit, or the end-of-text marker past the last line
        String QuoteLine(const Vector<StringView>& lines, size_t index) {
            if (index >= lines.size()) {
                return String(kEndOfText);
            }
            const StringView line = lines[index];
            if (line.size() <= kMaxQuotedLineLength) {
                return Format("'{}'", line);
            }
            return Format("'{}{}'", line.substr(0, kMaxQuotedLineLength), kEllipsis);
        }

        /// Appends the reason when the file @p copy does not have the bytes of @p source
        void CompareCopy(const Path& source, const Path& copy, Vector<String>& messages) {
            const Optional<String> sourceBytes = XmlDocument::ReadFileBytes(source);
            const Optional<String> copyBytes = XmlDocument::ReadFileBytes(copy);
            if (!sourceBytes || !copyBytes) {
                messages.push_back(Format("the {} file cannot be read", sourceBytes ? "cooked" : "source"));
            } else if (*sourceBytes != *copyBytes) {
                messages.push_back(Format("the copy differs from its source ({} bytes against {})", copyBytes->size(), sourceBytes->size()));
            }
        }

        Path CookedLayerFolder(const Path& cookedDir, size_t layer) {
            return cookedDir / Format("{}{}", kLayerFolderPrefix, layer) / kConfigFolder;
        }

        /// The reason a `.bin` is refused: the checks `ConfigManager` makes of a file it loads, with the message of the first that fails
        String RefusalReason(const Path& path) {
            Vector<uint8_t> bytes;
            if (const std::expected<void, StringView> read = ReadBinaryDocumentFile(path, bytes); !read.has_value()) {
                return String(read.error());
            }
            BinaryDeserializer reader;
            if (!reader.LoadFromView(bytes.data(), bytes.size())) {
                const auto& errors = reader.GetErrors();
                return errors.empty() ? String("the file is not a binary document") : errors.front().errorMessage;
            }
            if (const auto stamp = CheckContentStamp(reader, path.View()); !stamp) {
                return stamp.error();
            }
            return "ConfigManager did not load the file";
        }

        /// What `ConfigManager` makes of the cooked layer: a file system of its own over that one folder, so a file is read the way the game reads a layer
        struct CookedLayerView {
            explicit CookedLayerView(const Path& folder) {
                _fileSystem.Mount(MountPoints::config, folder);
                _configs.Initialize();
            }

            FileSystem& Files() {
                return _fileSystem;
            }

            ConfigManager& Configs() {
                return _configs;
            }

        private:
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
        };

        String SerializedText(const SceneManager& manager) {
            XmlSerializer text;
            manager.Serialize(text);
            return text.SaveToString();
        }

        /// The node of the `<node>` element @p element, read and printed
        String NodeText(pugi::xml_node element, StringView ref) {
            const IntrusivePtr<SceneNode> node = DeserializeNode(element, ref);
            XmlSerializer text;
            node->Serialize(text);
            return text.SaveToString();
        }

        /// The files of one source layer and of its cooked layer, and the reading of both
        class LayerVerifier {
        public:
            LayerVerifier(const FileSystem& sourceFs, size_t layerIndex, const Path& sourceLayer, const Path& cookedLayer, const ContentCookRegistry& registry, CookReport& report)
                : _sourceFs(sourceFs), _layerIndex(layerIndex), _sourceLayer(sourceLayer), _cookedLayer(cookedLayer), _registry(registry), _report(report) {
                _sourceOnly.Mount(MountPoints::config, sourceLayer);
            }

            void Run() {
                String error;
                const Vector<Path> sourceFiles = ListContentFiles(_sourceLayer, error);
                const Vector<Path> cookedFiles = error.empty() ? ListContentFiles(_cookedLayer, error) : Vector<Path>{};
                if (!error.empty()) {
                    Fail(_report, _layerIndex, "", eastl::move(error));
                    return;
                }
                HashMap<String, bool> cookedMatched;
                bool anyBinary = false;
                for (const Path& file : cookedFiles) {
                    cookedMatched[String(file.View())] = false;
                    anyBinary = anyBinary || PathExtension(file.View()) == kBinaryExtension;
                }
                if (anyBinary) {
                    _cooked = MakeUnique<CookedLayerView>(_cookedLayer);
                }

                for (const Path& relative : sourceFiles) {
                    CookRow row;
                    row.layer = _layerIndex;
                    row.path = String(relative.View());
                    const bool isXml = PathExtension(relative.View()) == kXmlExtension;
                    const bool isShader = ShaderContent::IsShaderFile(relative.View(), ShaderContent::kDescriptorExtension);
                    Path cookedForm = relative;
                    if (isXml) {
                        cookedForm = relative.ReplaceExtension(kBinaryExtension);
                    } else if (isShader) {
                        cookedForm = relative.ReplaceExtension(ShaderContent::kBinaryExtension);
                    }
                    const auto asBinary = cookedMatched.find(String(cookedForm.View()));
                    const auto asCopy = cookedMatched.find(String(relative.View()));
                    if (IsSkippedByCook(relative)) {
                        if (asCopy != cookedMatched.end()) {
                            asCopy->second = true;
                            row.messages.push_back("the cook skips this file, so a release must not ship it: remove it from the cooked layer");
                        }
                        row.outcome = row.messages.empty() ? CookOutcome::Skipped : CookOutcome::Failed;
                    } else if ((isXml || isShader) && asBinary != cookedMatched.end()) {
                        asBinary->second = true;
                        if (asCopy != cookedMatched.end()) {
                            asCopy->second = true;
                            row.messages.push_back(isShader ? "the cooked layer has both the .shader and the .shaderbin of this file: the cook writes only the .shaderbin"
                                                            : "the cooked layer has both the .xml and the .bin of this file: ConfigManager refuses both");
                        } else if (isShader) {
                            VerifyCookedShader(relative, row.messages);
                        } else {
                            VerifyCookedFile(relative, row.messages);
                        }
                        row.outcome = row.messages.empty() ? CookOutcome::Cooked : CookOutcome::Failed;
                    } else if (asCopy != cookedMatched.end()) {
                        asCopy->second = true;
                        if (isShader) {
                            row.messages.push_back("a .shader is compiled into a .shaderbin, never copied: the cooked layer has the descriptor itself");
                        } else if (ShaderContent::IsShaderFile(relative.View(), ShaderContent::kBinaryExtension)) {
                            row.messages.push_back("a .shaderbin is written from a .shader, never copied: the cooked layer has the file itself");
                        } else {
                            VerifyCopy(relative, row.messages);
                        }
                        row.outcome = row.messages.empty() ? CookOutcome::Copied : CookOutcome::Failed;
                    } else {
                        row.messages.push_back("the file is not in the cooked layer");
                        row.outcome = CookOutcome::Failed;
                    }
                    _report.rows.push_back(eastl::move(row));
                }
                for (const Path& file : cookedFiles) {
                    if (!cookedMatched[String(file.View())]) {
                        Fail(_report, _layerIndex, file.View(), "the cooked layer has this file but the source layer has nothing it is made from: the cook did not write it");
                    }
                }
            }

        private:
            void VerifyCopy(const Path& relative, Vector<String>& messages) const {
                CompareCopy(_sourceLayer / relative, _cookedLayer / relative, messages);
            }

            /// Reads the `.shaderbin` the cook made of the descriptor @p relative and checks it holds what the cook makes: the shader of that name, every form, and the
            /// stages the descriptor names. It runs no tool, so a verify needs none
            void VerifyCookedShader(const Path& relative, Vector<String>& messages) const {
                const Path cookedFile = _cookedLayer / relative.ReplaceExtension(ShaderContent::kBinaryExtension);
                const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(cookedFile.View(), kMaxShaderBinaryBytes);
                if (!bytes) {
                    messages.push_back(Format("the cooked file cannot be read: {}", bytes.error()));
                    return;
                }
                const std::expected<CompiledShader, String> shader = ReadShaderBinary(Span<const uint8_t>(bytes->data(), bytes->size()));
                if (!shader) {
                    messages.push_back(Format("the cooked file is refused: {}", shader.error()));
                    return;
                }
                const StringView stem = PathStem(relative.View());
                if (shader->name != stem) {
                    messages.push_back(Format("the cooked file holds the shader '{}', not '{}'", shader->name, stem));
                }
                for (const ShaderForm form : kAllShaderForms) {
                    if (!shader->blobs.Has(form, ShaderStage::Vertex)) {
                        messages.push_back(Format("the cooked file has no {} form", EnumUtils<ShaderForm>::ToString(form)));
                    }
                }
                const std::expected<String, String> text = ReadTextFile((_sourceLayer / relative).View(), ShaderContent::kMaxDescriptorBytes);
                if (!text) {
                    messages.push_back(Format("the source descriptor cannot be read: {}", text.error()));
                    return;
                }
                const auto descriptor = ReadShaderDescriptor(*text);
                if (!descriptor) {
                    messages.push_back(Format("the source descriptor does not read: {}", descriptor.error().front()));
                } else if (descriptor->HasFragmentStage() != shader->reflection.fragmentStage) {
                    messages.push_back("the cooked file and the descriptor disagree on whether the shader has a fragment stage");
                }
            }

            /// Compares the cooked form of the `.xml` @p relative with what it reads as; every difference is one message
            void VerifyCookedFile(const Path& relative, Vector<String>& messages) {
                const String stem(PathStem(relative.View()));
                XmlDocument document;
                if (!document.LoadFromFile(_sourceLayer / relative)) {
                    messages.push_back("the source file does not parse");
                    return;
                }
                const XmlNode root = document.GetRoot();
                const StringView rootName = root.Name();
                String sourceText;
                String cookedText;
                if (rootName == kNodeFileRootName) {
                    if (!NodesText(relative, sourceText, cookedText, messages)) {
                        return;
                    }
                } else {
                    const Path cookedFile = _cookedLayer / relative.ReplaceExtension(kBinaryExtension);
                    if (!CookedIsLoaded(stem, cookedFile, messages)) {
                        return;
                    }
                    if (rootName == kSceneConfigRootName) {
                        ScenesText(stem, root, sourceText, cookedText, messages);
                    } else if (!ConfigsText(stem, root, sourceText, cookedText, messages)) {
                        return;
                    }
                }
                if (const String difference = DescribeDifference(sourceText, cookedText); !difference.empty()) {
                    messages.push_back(Format("'{}' reads differently from the cooked file: {}", stem, difference));
                }
            }

            /// True when `ConfigManager` loaded @p cookedFile as the config @p stem; else the reason is in @p messages
            bool CookedIsLoaded(StringView stem, const Path& cookedFile, Vector<String>& messages) {
                ConfigManager& configs = _cooked->Configs();
                if (!configs.HasConfig(stem)) {
                    messages.push_back(Format("ConfigManager refuses the cooked file: {}", RefusalReason(cookedFile)));
                    return false;
                }
                if (!configs.IsBinaryConfig(stem) || !IsSameFile(configs.GetConfigFilePath(PoolString::Intern(stem)).View(), cookedFile.View()).value_or(false)) {
                    messages.push_back(Format("the stem '{}' is read from {}: another file of the cooked layer has the same stem and ConfigManager keeps that one", stem,
                                              configs.GetConfigFilePath(PoolString::Intern(stem)).View()));
                    return false;
                }
                return true;
            }

            bool NodesText(const Path& relative, String& sourceText, String& cookedText, Vector<String>& messages) const {
                const String ref(relative.ReplaceExtension("").View());
                if (!IsValidNodeRef(ref)) {
                    messages.push_back(Format("'{}' is not a valid node reference, so no scene can load this file", ref));
                    return false;
                }
                String error;
                pugi::xml_document source;
                const NodeFileLoader sourceLoader = MakeFileSystemNodeLoader(_sourceOnly);
                if (!sourceLoader(ref, source, error)) {
                    messages.push_back(Format("the source node file: {}", error));
                    return false;
                }
                // The file is the one of the layer under check; what it nests comes through every layer, as the cook reads it
                const NodeFileLoader layered = MakeFileSystemNodeLoader(_sourceFs);
                const Array<StringView, 1> chain{ref};
                const NodeExpansion nested = ExpandChildReferences(source.document_element(), layered, NodeFileChain{chain.data(), chain.size()}, true);
                for (const Vector<String>* list : {&nested.errors, &nested.warnings}) {
                    for (const String& message : *list) {
                        messages.push_back(Format("the source node file: {}", message));
                    }
                }
                if (!nested.errors.empty() || !nested.warnings.empty()) {
                    return false;
                }
                // A cooked file holds no reference
                pugi::xml_document cooked;
                const NodeFileLoader cookedLoader = MakeFileSystemNodeLoader(_cooked->Files());
                if (!cookedLoader(ref, cooked, error)) {
                    messages.push_back(Format("the cooked node file: {}", error));
                    return false;
                }
                sourceText = NodeText(source.document_element(), ref);
                cookedText = NodeText(cooked.document_element(), ref);
                return true;
            }

            void ScenesText(StringView stem, const XmlNode& root, String& sourceText, String& cookedText, Vector<String>& messages) {
                const NodeFileLoader loader = MakeFileSystemNodeLoader(_sourceFs);
                const IntrusivePtr<SceneManager> fromXml = LoadSceneManager(root, loader, stem);
                sourceText = SerializedText(*fromXml);

                const UniquePtr<IDeserializer> reader = _cooked->Configs().CreateDeserializer(stem);
                SceneLoadFindings cookedFindings;
                const IntrusivePtr<SceneManager> fromBinary = LoadSceneManagerFromBinary(*reader, stem, &cookedFindings);
                cookedText = SerializedText(*fromBinary);
                AppendFindings(cookedFindings.errors, messages);
            }

            bool ConfigsText(StringView stem, const XmlNode& root, String& sourceText, String& cookedText, Vector<String>& messages) {
                const ContentCooker* cooker = _registry.Find(stem);
                if (cooker == nullptr) {
                    messages.push_back(Format("no cooker claims the stem '{}', so the cook would not have written this file", stem));
                    return false;
                }
                XmlDeserializer xmlReader;
                if (!xmlReader.LoadFromXmlNode(root)) {
                    messages.push_back("the source document cannot be read");
                    return false;
                }
                xmlReader.SetStrictValues(cooker->strictValues);
                sourceText = cooker->describe(*cooker, xmlReader);

                const UniquePtr<IDeserializer> reader = _cooked->Configs().CreateDeserializer(stem);
                cookedText = cooker->describe(*cooker, *reader);
                return true;
            }

            const FileSystem& _sourceFs;
            size_t _layerIndex;
            Path _sourceLayer;
            Path _cookedLayer;
            const ContentCookRegistry& _registry;
            CookReport& _report;
            FileSystem _sourceOnly;
            UniquePtr<CookedLayerView> _cooked;
        };

        /// Reads the source document @p sourceFile and the cooked one @p cookedFile of @p file and appends what differs or what either refuses
        void VerifyDocument(const ContentRoot& root, const ContentRootFile& file, const Path& sourceFile, const Path& cookedFile, Vector<String>& messages) {
            const ContentRootFolder& folder = root.types[file.kind.typeIndex];
            auto cooked = OpenContentRootDocument(root, {{}, cookedFile, 0, file.kind.typeIndex, file.kind.name, true});
            if (!cooked) {
                messages.push_back(Format("the cooked file is refused: {}", cooked.error()));
                return;
            }
            auto source = OpenContentRootDocument(root, {{}, sourceFile, 0, file.kind.typeIndex, file.kind.name, false});
            if (!source) {
                messages.push_back(Format("the source document is refused: {}", source.error()));
                return;
            }
            const String sourceText = folder.cooker.describe(folder.cooker, source->Reader());
            const String cookedText = folder.cooker.describe(folder.cooker, cooked->Reader());
            Vector<String> sourceFindings;
            Vector<String> cookedFindings;
            source->Finish(sourceFindings);
            cooked->Finish(cookedFindings);
            for (const String& finding : sourceFindings) {
                messages.push_back(Format("the source document: {}", finding));
            }
            for (const String& finding : cookedFindings) {
                messages.push_back(Format("the cooked file: {}", finding));
            }
            if (!messages.empty()) {
                return;
            }
            if (const String difference = DescribeDifference(sourceText, cookedText); !difference.empty()) {
                messages.push_back(Format("'{}' reads differently from the cooked file: {}", file.kind.name, difference));
            }
        }

        /// One layer of one content root against its cooked folder, with the rows `LayerVerifier` gives a config layer
        void VerifyRootLayer(const ContentRoot& root, size_t layerIndex, const Path& sourceLayer, const Path& cookedDir, CookReport& report) {
            const Path folder = sourceLayer / root.folder;
            const Path cookedFolder = CookedContentRootFolder(cookedDir, layerIndex, root);
            const bool sourceThere = IsDirectory(folder);
            const bool cookedThere = IsDirectory(cookedFolder);
            if (!sourceThere && !cookedThere) {
                return;
            }
            if (!cookedThere) {
                FailRoot(report, layerIndex, root, root.folder, Format("the cooked folder '{}' does not exist: run the cook first", cookedFolder.View()));
                return;
            }
            String error;
            const Vector<ContentRootFile> sourceFiles = sourceThere ? ListContentRootFiles(root, folder, error) : Vector<ContentRootFile>{};
            const Vector<Path> cookedFiles = error.empty() ? ListContentFiles(cookedFolder, error) : Vector<Path>{};
            if (!error.empty()) {
                FailRoot(report, layerIndex, root, root.folder, eastl::move(error));
                return;
            }
            HashMap<String, bool> cookedMatched;
            for (const Path& file : cookedFiles) {
                cookedMatched[String(file.View())] = false;
            }
            const auto rowPath = [&root](const Path& relative) { return Format("{}/{}", root.folder, relative.View()); };

            for (const ContentRootFile& file : sourceFiles) {
                CookRow row;
                row.layer = layerIndex;
                row.mount = String(root.mount);
                row.path = rowPath(file.relative);
                const auto asCopy = cookedMatched.find(String(file.relative.View()));
                const bool isDocument = file.kind.kind == ContentPathKind::Xml && !file.bothForms;
                if (IsSkippedByCook(file.relative)) {
                    if (asCopy != cookedMatched.end()) {
                        asCopy->second = true;
                        row.messages.push_back("the cook skips this file, so a release must not ship it: remove it from the cooked layer");
                    }
                    row.outcome = row.messages.empty() ? CookOutcome::Skipped : CookOutcome::Failed;
                } else if (file.kind.kind == ContentPathKind::Misplaced) {
                    row.messages.push_back(file.kind.reason);
                } else if (file.bothForms) {
                    row.messages.push_back("a source document and a cooked one of this name are in one layer: the loader refuses both");
                } else if (isDocument) {
                    const auto asBinary = cookedMatched.find(String(file.cookedForm.View()));
                    if (asBinary == cookedMatched.end()) {
                        row.messages.push_back("the file is not in the cooked layer");
                    } else {
                        asBinary->second = true;
                        if (asCopy != cookedMatched.end()) {
                            asCopy->second = true;
                            row.messages.push_back("the cooked layer has both the source and the cooked form of this document: the loader refuses both");
                        } else {
                            VerifyDocument(root, file, folder / file.relative, cookedFolder / file.cookedForm, row.messages);
                        }
                    }
                    row.outcome = CookOutcome::Cooked;
                } else if (asCopy != cookedMatched.end()) {
                    asCopy->second = true;
                    CompareCopy(folder / file.relative, cookedFolder / file.relative, row.messages);
                    row.outcome = CookOutcome::Copied;
                } else {
                    row.messages.push_back("the file is not in the cooked layer");
                }
                if (!row.messages.empty()) {
                    row.outcome = CookOutcome::Failed;
                }
                report.rows.push_back(eastl::move(row));
            }
            for (const Path& file : cookedFiles) {
                if (!cookedMatched[String(file.View())]) {
                    FailRoot(report, layerIndex, root, rowPath(file), "the cooked layer has this file but the source layer has nothing it is made from: the cook did not write it");
                }
            }
        }

    }  // namespace

    String DescribeDifference(StringView source, StringView cooked) {
        const Vector<StringView> a = SplitLines(source);
        const Vector<StringView> b = SplitLines(cooked);
        const size_t lines = a.size() > b.size() ? a.size() : b.size();
        size_t first = lines;
        size_t count = 0;
        for (size_t i = 0; i < lines; ++i) {
            if (i >= a.size() || i >= b.size() || a[i] != b[i]) {
                first = first == lines ? i : first;
                ++count;
            }
        }
        if (count == 0) {
            return {};
        }
        return Format("line {}: source {}, cooked {} ({} {} differ)", first + 1, QuoteLine(a, first), QuoteLine(b, first), count, count == 1 ? "line" : "lines");
    }

    CookReport VerifyCooked(const FileSystem& sourceFs, const Path& cookedDir, const ContentCookRegistry& registry, const ContentRootRegistry& roots) {
        CookReport report;
        const Vector<Path> layers = sourceFs.GetMountLayers(MountPoints::config);
        if (layers.empty()) {
            Fail(report, 0, "", "the file system has no 'config' layer");
            return report;
        }
        for (size_t layerIndex = 0; layerIndex < layers.size(); ++layerIndex) {
            const Path cookedLayer = CookedLayerFolder(cookedDir, layerIndex);
            if (!IsDirectory(cookedLayer)) {
                Fail(report, layerIndex, "", Format("the cooked layer '{}' does not exist: run the cook first", cookedLayer.View()));
                continue;
            }
            LayerVerifier(sourceFs, layerIndex, layers[layerIndex], cookedLayer, registry, report).Run();
        }
        if (const Path extra = CookedLayerFolder(cookedDir, layers.size()); IsDirectory(extra)) {
            Fail(report, layers.size(), "", Format("'{}' is a cooked layer that has no source layer: the cook was made of other content", extra.View()));
        }
        for (const ContentRoot& root : roots.All()) {
            const Vector<Path> rootLayers = sourceFs.GetMountLayers(PoolString::Intern(root.mount));
            if (rootLayers.empty()) {
                FailRoot(report, 0, root, "", Format("the file system has no '{}' layer for the content root '{}'", root.mount, root.name));
                continue;
            }
            for (size_t layerIndex = 0; layerIndex < rootLayers.size(); ++layerIndex) {
                VerifyRootLayer(root, layerIndex, rootLayers[layerIndex], cookedDir, report);
            }
            if (const Path extra = CookedContentRootFolder(cookedDir, rootLayers.size(), root); IsDirectory(extra)) {
                FailRoot(report, rootLayers.size(), root, "", Format("'{}' is a cooked layer that has no source layer: the cook was made of other content", extra.View()));
            }
        }
        return report;
    }

}  // namespace BECore
