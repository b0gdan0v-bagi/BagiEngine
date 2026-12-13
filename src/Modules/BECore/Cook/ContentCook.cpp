#include "ContentCook.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/Cook/DocumentCook.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";
        constexpr StringView kMarkdownExtension = ".md";
        constexpr StringView kShaderWorkFolder = ".shader-work";
        constexpr StringView kLayerFolderPrefix = "layer";
        constexpr StringView kConfigFolder = "config";
        /// The editor keeps its window layout in `config/` so that it survives a clean build; it is the developer's state, not content, and a cook must not ship it
        constexpr StringView kEditorLayoutFile = "imgui.ini";

        /// True when @p inner is @p outer or lies below it; both are compared as they exist on disk (symbolic links and `..` resolved).
        /// `Relative` is empty for equal paths and for a path outside, so the equal case is its own test; `a/bc` is not below `a/b`.
        bool IsInside(const Path& inner, const Path& outer) {
            const std::expected<String, String> innerText = WeaklyCanonicalPath(inner);
            if (!innerText) {
                return false;
            }
            const std::expected<String, String> outerText = WeaklyCanonicalPath(outer);
            if (!outerText) {
                return false;
            }
            const Path innerPath(*innerText);
            const Path outerPath(*outerText);
            return innerPath == outerPath || !innerPath.Relative(outerPath).Empty();
        }

        /// A name the cook owns in its output folder: `layer` and the digits of a layer's position
        bool IsLayerFolderName(StringView name) {
            if (name.size() <= kLayerFolderPrefix.size() || name.substr(0, kLayerFolderPrefix.size()) != kLayerFolderPrefix) {
                return false;
            }
            for (const char c : name.substr(kLayerFolderPrefix.size())) {
                if (c < '0' || c > '9') {
                    return false;
                }
            }
            return true;
        }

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

        bool IsBinaryOrXml(const Path& path) {
            const StringView extension = PathExtension(path.View());
            return extension == kXmlExtension || extension == kBinaryExtension;
        }

        /// Which of `<stem>.xml` and `<stem>.bin` a layer holds, over the whole layer as `ConfigManager` scans it
        struct StemFiles {
            bool xml = false;
            bool binary = false;
        };

        /// What `ScanStems` counts the file at @p relative by: the stem, with node files apart from the other configs as `ConfigManager` keeps them
        String StemKey(const Path& relative) {
            const StringView stem = PathStem(relative.View());
            return IsNodeFilePath(relative.View()) ? Format("/{}", stem) : String(stem);
        }

        HashMap<String, StemFiles> ScanStems(const Vector<Path>& files) {
            HashMap<String, StemFiles> stems;
            for (const Path& file : files) {
                if (IsBinaryOrXml(file)) {
                    StemFiles& entry = stems[StemKey(file)];
                    (PathExtension(file.View()) == kXmlExtension ? entry.xml : entry.binary) = true;
                }
            }
            return stems;
        }

        bool MakeParentFolder(const Path& file, String& error) {
            const Path folder = file.Parent();
            if (const std::expected<void, String> made = CreateDirectories(folder); !made) {
                error = Format("cannot make '{}': {}", folder.View(), made.error());
                return false;
            }
            return true;
        }

        /// Which of `<stem>.shader` and `<stem>.shaderbin` a layer holds in `shaders/`: the cook writes the second from the first
        struct ShaderStemFiles {
            bool descriptor = false;
            bool binary = false;
        };

        HashMap<String, ShaderStemFiles> ScanShaderStems(const Vector<Path>& files) {
            HashMap<String, ShaderStemFiles> stems;
            for (const Path& file : files) {
                if (ShaderContent::IsShaderFile(file.View(), ShaderContent::kDescriptorExtension)) {
                    stems[String(PathStem(file.View()))].descriptor = true;
                } else if (ShaderContent::IsShaderFile(file.View(), ShaderContent::kBinaryExtension)) {
                    stems[String(PathStem(file.View()))].binary = true;
                }
            }
            return stems;
        }

        /// The tools and the work folder of the shader compiles of one cook, found when the first descriptor needs them
        class ShaderCook {
        public:
            ShaderCook(const Path& outDir, ShaderToolLocator locate, ShaderCache* cache) : _workFolder(outDir / kShaderWorkFolder), _locate(locate), _cache(cache) {}

            ~ShaderCook() {
                if (_workMade) {
                    static_cast<void>(RemoveTree(_workFolder.View()));
                }
            }

            ShaderCook(const ShaderCook&) = delete;
            ShaderCook& operator=(const ShaderCook&) = delete;

            ShaderCache* Cache() const {
                return _cache;
            }

            /// What compiles a descriptor, or null with the reason in @p error
            const ShaderCompileEnvironment* Environment(String& error) {
                if (!_resolved) {
                    _resolved = true;
                    if (const Optional<ShaderToolPaths> tools = _locate()) {
                        _environment.tools = *tools;
                    }
                    _environment.workFolder = String(_workFolder.View());
                    _error = CheckShaderCompileEnvironment(_environment);
                    if (_error.empty()) {
                        if (const std::expected<void, String> made = CreateDirectories(_workFolder.View()); !made) {
                            _error = Format("cannot make '{}': {}", _workFolder.View(), made.error());
                        } else {
                            _workMade = true;
                        }
                    }
                }
                error = _error;
                return _error.empty() ? &_environment : nullptr;
            }

        private:
            Path _workFolder;
            ShaderToolLocator _locate;
            ShaderCache* _cache;
            bool _resolved = false;
            bool _workMade = false;
            String _error;
            ShaderCompileEnvironment _environment;
        };

        /// Compiles the descriptor @p source into every form and writes the container to @p target; the findings get what is wrong, and nothing is written then
        void CookShader(const FileSystem& fs, const Path& source, const Path& target, const ShaderCompileEnvironment& environment, ShaderCache* cache, Vector<String>& findings) {
            const std::expected<String, String> text = ReadTextFile(source.View(), ShaderContent::kMaxDescriptorBytes);
            if (!text) {
                findings.push_back(text.error());
                return;
            }
            const std::expected<ShaderCompileRequest, Vector<String>> request = MakeShaderCompileRequest(fs, {}, *text, environment);
            if (!request) {
                for (const String& finding : request.error()) {
                    findings.push_back(finding);
                }
                return;
            }
            const std::expected<CompiledShader, String> compiled = CompileShaderCached(cache, PathStem(source.View()), *text, *request);
            if (!compiled) {
                findings.push_back(compiled.error());
                return;
            }
            String error;
            if (!MakeParentFolder(target, error)) {
                findings.push_back(eastl::move(error));
                return;
            }
            const Vector<uint8_t> bytes = WriteShaderBinary(*compiled);
            if (const std::expected<void, String> written = WriteFileAtomically(target.View(), Span<const uint8_t>(bytes.data(), bytes.size()), WriteDurability::Flushed); !written) {
                findings.push_back(Format("cannot write '{}': {}", target.View(), written.error()));
            }
        }

        /// Writes the stream of @p writer to @p target, making the folder above it; the findings get the reason it could not
        void SaveCooked(const BinarySerializer& writer, const Path& target, Vector<String>& findings) {
            String error;
            if (!MakeParentFolder(target, error)) {
                findings.push_back(eastl::move(error));
            } else if (!writer.SaveToFile(target)) {
                findings.push_back(Format("cannot write '{}'", target.View()));
            }
        }

        /// Reads the root of @p document as the reflected type of @p cooker
        void CookWith(const ContentCooker& cooker, const XmlDocument& document, BinarySerializer& writer, Vector<String>& findings) {
            XmlDeserializer reader;
            reader.SetStrictLayout(ConfigManager::IsStrictLayout());
            if (!reader.LoadFromXmlNode(document.GetRoot(), &document.GetLines())) {
                findings.push_back("the document cannot be read");
                return;
            }
            reader.SetDiagnostics(DiagnosticsMode::Error);
            reader.SetStrictValues(cooker.strictValues);
            cooker.cook(cooker, reader, writer, findings);
        }

        /// The scene config as the game loads it: node references expanded (the loader sees every layer of @p fs), `sourceRef` set
        void CookScene(const FileSystem& fs, StringView stem, const XmlNode& root, BinarySerializer& writer, Vector<String>& findings) {
            if (const auto version = CheckContentVersion(root.GetPugiNode(), Format("Config '{}'", stem)); !version) {
                findings.push_back(version.error());
                return;
            }
            SceneLoadFindings loaded;
            const NodeFileLoader loader = MakeFileSystemNodeLoader(fs);
            const IntrusivePtr<SceneManager> manager = LoadSceneManager(root, loader, stem, &loaded);
            for (const String& error : loaded.expansionErrors) {
                findings.push_back(error);
            }
            for (const String& warning : loaded.expansionWarnings) {
                findings.push_back(warning);
            }
            AppendFindings(loaded.errors, findings);
            AppendFindings(loaded.warnings, findings);
            if (!findings.empty()) {
                return;
            }
            if (!WriteContentStamp(writer, kSceneManagerRootType)) {
                findings.push_back(Format("the type '{}' is not reflected in this program", kSceneManagerRootType));
                return;
            }
            manager->Serialize(writer);
        }

        /// Cooks the XML file @p source into @p target when its root element or its stem says how; false (nothing written, @p findings empty) when it is to be
        /// copied. @p ref is the reference that finds the file when it is a node file
        bool CookXml(const FileSystem& fs, const ContentCookRegistry& registry, const Path& source, StringView ref, const Path& target, Vector<String>& findings) {
            const String stem(PathStem(source.View()));
            const ContentCooker* cooker = registry.Find(stem);
            XmlDocument document;
            if (!document.LoadFromFile(source)) {
                if (cooker != nullptr) {
                    findings.push_back("the file does not parse");
                    return true;
                }
                return false;
            }
            const XmlNode root = document.GetRoot();
            const StringView rootName = root.Name();
            BinarySerializer writer;
            if (rootName == kSceneConfigRootName) {
                CookScene(fs, stem, root, writer, findings);
            } else if (rootName == kNodeFileRootName) {
                // What it nests is baked in, from whatever layer has it, as in a cooked scene
                const NodeFileLoader loader = MakeFileSystemNodeLoader(fs);
                CookNodeDocument(stem, root, ref, loader, writer, findings);
            } else if (cooker != nullptr) {
                CookWith(*cooker, document, writer, findings);
            } else {
                return false;
            }
            if (findings.empty()) {
                SaveCooked(writer, target, findings);
            }
            return true;
        }

        void CopyOne(const Path& source, const Path& target, Vector<String>& findings) {
            String error;
            if (!MakeParentFolder(target, error)) {
                findings.push_back(eastl::move(error));
                return;
            }
            if (const std::expected<void, String> copied = CopyFileTo(source, target, CopyMode::Overwrite); !copied) {
                findings.push_back(Format("cannot copy to '{}': {}", target.View(), copied.error()));
            }
        }

        /// Cooks the document @p file of @p root, read from @p source, into @p target; nothing is written when a finding is made
        void CookDocument(const ContentRoot& root, const ContentRootFile& file, const Path& source, const Path& target, Vector<String>& findings) {
            const ContentRootDocument document{{}, source, 0, file.kind.typeIndex, file.kind.name, false};
            auto opened = OpenContentRootDocument(root, document);
            if (!opened) {
                findings.push_back(eastl::move(opened.error()));
                return;
            }
            const ContentCooker& cooker = root.types[file.kind.typeIndex].cooker;
            BinarySerializer writer;
            cooker.cook(cooker, opened->Reader(), writer, findings);
            opened->Finish(findings);
            if (findings.empty()) {
                SaveCooked(writer, target, findings);
            }
        }

        /// The cook of the files below the folder of @p root in one layer of its mount
        void CookRootLayer(const ContentRoot& root, size_t layerIndex, const Path& layer, const Path& outDir, CookReport& report) {
            const Path folder = layer / root.folder;
            if (!IsDirectory(folder)) {
                return;
            }
            String listError;
            const Vector<ContentRootFile> files = ListContentRootFiles(root, folder, listError);
            if (!listError.empty()) {
                FailRoot(report, layerIndex, root, root.folder, eastl::move(listError));
                return;
            }
            const Path outFolder = CookedContentRootFolder(outDir, layerIndex, root);
            // A failure here shows again as the failure of the first file that needs the folder
            static_cast<void>(CreateDirectories(outFolder));

            for (const ContentRootFile& file : files) {
                CookRow row;
                row.layer = layerIndex;
                row.mount = String(root.mount);
                row.path = Format("{}/{}", root.folder, file.relative.View());

                bool cooked = false;
                if (IsSkippedByCook(file.relative)) {
                    row.outcome = CookOutcome::Skipped;
                    report.rows.push_back(eastl::move(row));
                    continue;
                }
                if (file.kind.kind == ContentPathKind::Misplaced) {
                    row.messages.push_back(file.kind.reason);
                } else if (file.bothForms) {
                    row.messages.push_back("a source document and a cooked one of this name are in one layer: the loader refuses both, keep one");
                } else if (file.kind.kind == ContentPathKind::Xml) {
                    CookDocument(root, file, folder / file.relative, outFolder / file.cookedForm, row.messages);
                    cooked = true;
                } else {
                    CopyOne(folder / file.relative, outFolder / file.relative, row.messages);
                }
                if (!row.messages.empty()) {
                    row.outcome = CookOutcome::Failed;
                } else {
                    row.outcome = cooked ? CookOutcome::Cooked : CookOutcome::Copied;
                }
                report.rows.push_back(eastl::move(row));
            }
        }

        void CookLayer(const FileSystem& fs, size_t layerIndex, const Path& layer, const Path& outDir, const ContentCookRegistry& registry, ShaderCook& shaders, CookReport& report) {
            String listError;
            const Vector<Path> files = ListContentFiles(layer, listError);
            if (!listError.empty()) {
                Fail(report, layerIndex, "", eastl::move(listError));
                return;
            }
            const HashMap<String, StemFiles> stems = ScanStems(files);
            const HashMap<String, ShaderStemFiles> shaderStems = ScanShaderStems(files);
            bool noShaderTools = false;
            const Path outLayer = outDir / Format("{}{}", kLayerFolderPrefix, layerIndex) / kConfigFolder;
            // A failure here shows again as the failure of the first file that needs the folder
            static_cast<void>(CreateDirectories(outLayer));

            for (const Path& relative : files) {
                CookRow row;
                row.layer = layerIndex;
                row.path = String(relative.View());
                const Path source = layer / relative;

                if (IsSkippedByCook(relative)) {
                    row.outcome = CookOutcome::Skipped;
                    report.rows.push_back(eastl::move(row));
                    continue;
                }
                if (IsBinaryOrXml(relative)) {
                    const StemFiles& entry = stems.find(StemKey(relative))->second;
                    if (entry.xml && entry.binary) {
                        row.outcome = CookOutcome::Failed;
                        row.messages.push_back("a .xml and a .bin of this stem are in one layer: ConfigManager refuses both, keep one");
                        report.rows.push_back(eastl::move(row));
                        continue;
                    }
                }

                const bool isDescriptor = ShaderContent::IsShaderFile(relative.View(), ShaderContent::kDescriptorExtension);
                if (isDescriptor || ShaderContent::IsShaderFile(relative.View(), ShaderContent::kBinaryExtension)) {
                    const ShaderStemFiles& entry = shaderStems.find(String(PathStem(relative.View())))->second;
                    if (entry.descriptor && entry.binary) {
                        row.outcome = CookOutcome::Failed;
                        row.messages.push_back("a .shader and a .shaderbin of this stem are in one layer: the cook writes the .shaderbin from the .shader, keep one");
                        report.rows.push_back(eastl::move(row));
                        continue;
                    }
                    if (!isDescriptor && !entry.descriptor) {
                        row.outcome = CookOutcome::Failed;
                        row.messages.push_back("a .shaderbin has no .shader in this layer: the cook writes the .shaderbin from the .shader, so this file would ship unread");
                        report.rows.push_back(eastl::move(row));
                        continue;
                    }
                }
                if (isDescriptor) {
                    String missing;
                    const ShaderCompileEnvironment* environment = shaders.Environment(missing);
                    if (environment == nullptr) {
                        // One row for the layer: every descriptor of it would say the same
                        if (!noShaderTools) {
                            noShaderTools = true;
                            Fail(report, layerIndex, "", Format("the layer has shaders to compile and cannot: {}", missing));
                        }
                        continue;
                    }
                    CookShader(fs, source, (outLayer / relative).ReplaceExtension(ShaderContent::kBinaryExtension), *environment, shaders.Cache(), row.messages);
                    row.outcome = row.messages.empty() ? CookOutcome::Cooked : CookOutcome::Failed;
                    report.rows.push_back(eastl::move(row));
                    continue;
                }

                bool cooked = false;
                if (PathExtension(relative.View()) == kXmlExtension) {
                    const Path target = (outLayer / relative).ReplaceExtension(kBinaryExtension);
                    const Path ref = relative.ReplaceExtension("");
                    cooked = CookXml(fs, registry, source, ref.View(), target, row.messages);
                }
                if (!cooked) {
                    CopyOne(source, outLayer / relative, row.messages);
                }
                if (!row.messages.empty()) {
                    row.outcome = CookOutcome::Failed;
                } else {
                    row.outcome = cooked ? CookOutcome::Cooked : CookOutcome::Copied;
                }
                report.rows.push_back(eastl::move(row));
            }
        }

        /// Removes what an earlier cook left in @p outDir (`layer<k>` folders) and makes the folder; the reason when it cannot
        String PrepareOutput(const Path& outDir) {
            if (const std::expected<void, String> made = CreateDirectories(outDir); !made) {
                return Format("cannot make '{}': {}", outDir.View(), made.error());
            }
            // The folder must not change while it is walked, so the names are removed after the walk. A link named `layer<k>` counts as the folder it points at and is removed as a link
            Vector<String> stale;
            const std::expected<void, String> walked = WalkDirectory(outDir, WalkMode::Folder, [&](StringView name, FileKind kind) {
                if (kind == FileKind::Directory && IsLayerFolderName(name)) {
                    stale.emplace_back(name);
                }
                return true;
            });
            if (!walked) {
                return Format("cannot clear '{}': {}", outDir.View(), walked.error());
            }
            for (const String& name : stale) {
                if (const std::expected<void, String> removed = RemoveTree(outDir / name); !removed) {
                    return Format("cannot clear '{}': {}", outDir.View(), removed.error());
                }
            }
            return {};
        }

    }  // namespace

    Vector<Path> ListContentFiles(const Path& layer, String& error) {
        Vector<Path> files;
        const std::expected<void, String> walked = WalkDirectory(layer, WalkMode::Tree, [&](StringView relative, FileKind kind) {
            if (kind == FileKind::File) {
                const StringView name = PathFilename(relative);
                if (!name.starts_with('.') && name != kEditorLayoutFile) {
                    files.emplace_back(relative);
                }
            }
            return true;
        });
        if (!walked) {
            error = Format("the layer '{}' cannot be listed: {}", layer.View(), walked.error());
        }
        eastl::sort(files.begin(), files.end(), [](const Path& a, const Path& b) { return a.View() < b.View(); });
        return files;
    }

    bool IsSkippedByCook(const Path& file) {
        const StringView extension = PathExtension(file.View());
        return extension == kMarkdownExtension || extension == ShaderContent::kSourceExtension || extension == ShaderContent::kIncludeExtension;
    }

    Vector<ContentRootFile> ListContentRootFiles(const ContentRoot& root, const Path& folder, String& error) {
        Vector<ContentRootFile> result;
        const String binarySuffix = BinarySuffixOf(root.suffix);
        // Which of the two forms each document has, so both files of a document can say so
        HashMap<String, uint8_t> forms;
        constexpr uint8_t kXmlForm = 1;
        constexpr uint8_t kBinaryForm = 2;
        for (const Path& relative : ListContentFiles(folder, error)) {
            ContentRootFile file;
            file.kind = ClassifyContentPath(root, relative.View());
            if (file.kind.kind == ContentPathKind::Other && !file.kind.reason.empty()) {
                continue;
            }
            if (file.kind.kind == ContentPathKind::Xml || file.kind.kind == ContentPathKind::Binary) {
                forms[Format("{}/{}", file.kind.typeIndex, file.kind.name)] |= file.kind.kind == ContentPathKind::Xml ? kXmlForm : kBinaryForm;
            }
            if (file.kind.kind == ContentPathKind::Xml) {
                String cooked(relative.View().substr(0, relative.View().size() - root.suffix.size()));
                cooked += binarySuffix;
                file.cookedForm = Path(cooked);
            }
            file.relative = relative;
            result.push_back(eastl::move(file));
        }
        for (ContentRootFile& file : result) {
            if (file.kind.kind == ContentPathKind::Xml || file.kind.kind == ContentPathKind::Binary) {
                file.bothForms = forms[Format("{}/{}", file.kind.typeIndex, file.kind.name)] == (kXmlForm | kBinaryForm);
            }
        }
        return result;
    }

    Path CookedContentRootFolder(const Path& cookedDir, size_t layer, const ContentRoot& root) {
        return cookedDir / Format("{}{}", kLayerFolderPrefix, layer) / root.mount / root.folder;
    }

    bool CookReport::Ok() const {
        return Count(CookOutcome::Failed) == 0;
    }

    size_t CookReport::Count(CookOutcome outcome) const {
        size_t count = 0;
        for (const CookRow& row : rows) {
            count += row.outcome == outcome ? 1 : 0;
        }
        return count;
    }

    String CookReport::ToText() const {
        String text;
        for (const CookRow& row : rows) {
            // A row with no path (an unusable folder) names its layer, and its mount unless that is `config`
            String where = Format("layer{}", row.layer);
            if (row.mount != kConfigFolder || !row.path.empty()) {
                where += Format("/{}", row.mount);
            }
            if (!row.path.empty()) {
                where += Format("/{}", row.path);
            }
            if (row.outcome != CookOutcome::Failed) {
                text += Format("{}: {}\n", EnumUtils<CookOutcome>::ToString(row.outcome), where);
                continue;
            }
            for (const String& message : row.messages) {
                text += Format("{}: {}: {}\n", EnumUtils<CookOutcome>::ToString(row.outcome), where, message);
            }
        }
        text += Format("{} cooked, {} copied, {} skipped, {} failed\n", Count(CookOutcome::Cooked), Count(CookOutcome::Copied), Count(CookOutcome::Skipped), Count(CookOutcome::Failed));
        return text;
    }

    CookReport CookContent(const FileSystem& fs, const Path& outDir, const ContentCookRegistry& registry, const ContentRootRegistry& roots, ShaderToolLocator locateShaderTools,
                           ShaderCache* shaderCache) {
        CookReport report;
        const Vector<Path> layers = fs.GetMountLayers(MountPoints::config);
        if (layers.empty()) {
            Fail(report, 0, "", "the file system has no 'config' layer");
            return report;
        }

        Vector<Path> guarded = layers;
        for (const Path& layer : fs.GetMountLayers(MountPoints::assets)) {
            guarded.push_back(layer);
        }
        for (const ContentRoot& root : roots.All()) {
            if (root.mount != MountPoints::assets.View()) {
                for (const Path& layer : fs.GetMountLayers(PoolString::Intern(root.mount))) {
                    guarded.push_back(layer);
                }
            }
        }
        for (const Path& layer : guarded) {
            if (IsInside(outDir, layer)) {
                Fail(report, 0, "", Format("the output folder '{}' is inside the content folder '{}': it would be scanned as content", outDir.View(), layer.View()));
                return report;
            }
            if (IsInside(layer, outDir)) {
                Fail(report, 0, "", Format("the content folder '{}' is inside the output folder '{}': the cook removes what it finds there", layer.View(), outDir.View()));
                return report;
            }
        }
        if (String error = PrepareOutput(outDir); !error.empty()) {
            Fail(report, 0, "", eastl::move(error));
            return report;
        }

        ShaderCook shaders(outDir, locateShaderTools, shaderCache);
        for (size_t layerIndex = 0; layerIndex < layers.size(); ++layerIndex) {
            CookLayer(fs, layerIndex, layers[layerIndex], outDir, registry, shaders, report);
        }
        for (const ContentRoot& root : roots.All()) {
            const Vector<Path> rootLayers = fs.GetMountLayers(PoolString::Intern(root.mount));
            if (rootLayers.empty()) {
                FailRoot(report, 0, root, "", Format("the file system has no '{}' layer for the content root '{}'", root.mount, root.name));
            }
            for (size_t layerIndex = 0; layerIndex < rootLayers.size(); ++layerIndex) {
                CookRootLayer(root, layerIndex, rootLayers[layerIndex], outDir, report);
            }
        }
        return report;
    }

}  // namespace BECore
