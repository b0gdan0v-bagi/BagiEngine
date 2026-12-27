#include "ShaderLibrary.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/Shader/BackendShaderIds.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <BECore/Renderer/Shader/ShaderToolRun.h>
#include <BECore/Utils/ToolProcess.h>
#include <Events/RenderEvents.h>
#include <SDL3/SDL_platform_defines.h>

namespace BECore {

    namespace {

        constexpr StringView kSlangcName = "slangc";
        constexpr StringView kSpirvCrossName = "spirv-cross";

        String ConfigPrefix() {
            return Format("{}/", PoolString(MountPoints::config).ToStringView());
        }

        /// The name of a shader file of the virtual path @p virtualPath (`config/shaders/<Name><extension>`), or empty when it is not one
        StringView ShaderNameOf(StringView virtualPath, StringView extension) {
            const String prefix = ConfigPrefix();
            if (!virtualPath.starts_with(prefix)) {
                return {};
            }
            const StringView relative = virtualPath.substr(prefix.size());
            if (!ShaderContent::IsShaderFile(relative, extension)) {
                return {};
            }
            return PathStem(relative);
        }

        /// The shader names of the files with @p extension in `config/shaders` of every layer, sorted, each once
        Vector<Pair<String, PoolString>> EnumerateShaders(const FileSystem& fs, StringView extension) {
            Vector<Pair<String, PoolString>> shaders;
            const Array<StringView, 1> extensions{extension};
            for (const PoolString virtualPath : fs.EnumerateFiles(MountPoints::config, Span<const StringView>(extensions.data(), extensions.size()))) {
                if (const StringView name = ShaderNameOf(virtualPath.ToStringView(), extension); !name.empty()) {
                    shaders.emplace_back(String(name), virtualPath);
                }
            }
            return shaders;
        }

        void Prefix(StringView file, Vector<String>& messages, Vector<String>& findings) {
            for (const String& message : messages) {
                findings.push_back(file.empty() ? message : Format("{}: {}", file, message));
            }
        }

        /// The `shaders` folder of every layer that has one, the top layer first
        Vector<String> IncludeFolders(const FileSystem& fs) {
            Vector<String> folders;
            const Vector<Path> layers = fs.GetMountLayers(MountPoints::config);
            for (size_t i = layers.size(); i > 0; --i) {
                const Path folder = layers[i - 1] / ShaderContent::kFolder;
                if (const Optional<FileInfo> info = GetFileInfo(folder.View()); info && info->kind == FileKind::Directory) {
                    folders.emplace_back(folder.View());
                }
            }
            return folders;
        }

        /// What a compile of a descriptor file reads: its text as it was, and the request made of it
        struct DescriptorInput {
            String text;
            ShaderCompileRequest request;
        };

        /// The error is findings, each starting with @p file
        std::expected<DescriptorInput, Vector<String>> ReadDescriptorInput(const FileSystem& fs, const String& file, const ShaderCompileEnvironment& environment) {
            if (const String missing = CheckShaderCompileEnvironment(environment); !missing.empty()) {
                return std::unexpected(Vector<String>{Format("{}: {}", file, missing)});
            }
            auto text = ReadTextFile(fs.ResolvePath(file).View(), ShaderContent::kMaxDescriptorBytes);
            if (!text) {
                return std::unexpected(Vector<String>{Format("{}: {}", file, text.error())});
            }
            auto request = MakeShaderCompileRequest(fs, file, *text, environment);
            if (!request) {
                return std::unexpected(std::move(request.error()));
            }
            return DescriptorInput{std::move(*text), std::move(*request)};
        }

        /// The shader of the descriptor file @p file, compiled through @p cache when there is one; the error is findings, each starting with the file
        std::expected<CompiledShader, Vector<String>> CompileDescriptorFile(const FileSystem& fs, StringView name, const String& file, const ShaderCompileEnvironment& environment, ShaderCache* cache,
                                                                            bool* toolDidNotRun = nullptr) {
            auto input = ReadDescriptorInput(fs, file, environment);
            if (!input) {
                return std::unexpected(std::move(input.error()));
            }
            input->request.toolDidNotRun = toolDidNotRun;
            std::expected<CompiledShader, String> compiled = CompileShaderCached(cache, name, input->text, input->request);
            if (!compiled) {
                return std::unexpected(Vector<String>{Format("{}: {}", file, compiled.error())});
            }
            return std::move(*compiled);
        }

        /// The file name of @p virtualPath when it is a file with @p extension in `config/shaders`, else empty
        StringView ShaderFileNameOf(StringView virtualPath, StringView extension) {
            return ShaderNameOf(virtualPath, extension).empty() ? StringView() : PathFilename(virtualPath);
        }

        bool IsBackendShader(ShaderId id) {
            return id == BackendShaderIds::imGui || id == BackendShaderIds::emptyFragment;
        }

    }  // namespace

    bool ShaderContent::IsShaderFile(StringView relative, StringView extension) {
        const String folder = Format("{}/", kFolder);
        if (!relative.starts_with(folder)) {
            return false;
        }
        const StringView name = relative.substr(folder.size());
        return name.find('/') == StringView::npos && PathExtension(name) == extension && !PathStem(name).empty();
    }

    Vector<ShaderForm> DesktopRunForms() {
        Vector<ShaderForm> forms{ShaderForm::VulkanSpirv, ShaderForm::SdlSpirv};
#if defined(SDL_PLATFORM_APPLE)
        forms.push_back(ShaderForm::Metal);
#endif
        return forms;
    }

    Optional<ShaderToolPaths> FindShaderToolPaths() {
        Optional<String> slangc = FindShaderTool(kSlangcName);
        if (!slangc) {
            return std::nullopt;
        }
        ShaderToolPaths paths;
        paths.slangc = std::move(*slangc);
        if (Optional<String> spirvCross = FindShaderTool(kSpirvCrossName)) {
            paths.spirvCross = std::move(*spirvCross);
        }
        return paths;
    }

    String CheckShaderCompileEnvironment(const ShaderCompileEnvironment& environment) {
        if (environment.tools.slangc.empty()) {
            return Format("{} was not found or did not run: shaders cannot be compiled here (install the Vulkan SDK or put it on PATH)", kSlangcName);
        }
        // A tool that does not say its version passes: the compile then says what is wrong with it
        if (const Optional<String> version = ShaderToolRun::AskVersion(environment.tools.slangc, ShaderToolRun::kSlangcVersionArgument)) {
            if (String problem = ShaderToolRun::FindSlangcVersionProblem(environment.tools.slangc, *version); !problem.empty()) {
                return problem;
            }
        }
        if (environment.tools.spirvCross.empty() && std::ranges::find(environment.forms, ShaderForm::GlslEs) != environment.forms.end()) {
            return Format("{} was not found or did not run: the GLSL ES form cannot be made here", kSpirvCrossName);
        }
        if (environment.workFolder.empty()) {
            return "no work folder for the shader tools";
        }
        return {};
    }

    std::expected<ShaderCompileRequest, Vector<String>> MakeShaderCompileRequest(const FileSystem& fs, StringView descriptorFile, StringView descriptorText,
                                                                                 const ShaderCompileEnvironment& environment) {
        auto descriptor = ReadShaderDescriptor(descriptorText);
        if (!descriptor) {
            Vector<String> findings;
            Prefix(descriptorFile, descriptor.error(), findings);
            return std::unexpected(std::move(findings));
        }
        const Path source = fs.ResolvePath(Format("{}{}/{}", ConfigPrefix(), ShaderContent::kFolder, descriptor->source));
        if (source.Empty()) {
            const String where = descriptorFile.empty() ? String() : Format("{}: ", descriptorFile);
            return std::unexpected(Vector<String>{Format("{}the source '{}' is in no layer of config/{}", where, descriptor->source, ShaderContent::kFolder)});
        }
        ShaderCompileRequest request;
        request.sourcePath = String(source.View());
        request.includeFolders = IncludeFolders(fs);
        request.tools = environment.tools;
        request.workFolder = environment.workFolder;
        request.forms = environment.forms;
        request.descriptor = std::move(*descriptor);
        return request;
    }

    void ShaderLibrary::Add(CompiledShader shader) {
        const PoolString id = PoolString::Intern(shader.name);
        _shaders[id] = std::move(shader);
    }

    const CompiledShader* ShaderLibrary::Find(ShaderId id) const {
        const auto found = _shaders.find(id);
        return found == _shaders.end() ? nullptr : &found->second;
    }

    bool ShaderLibrary::Knows(ShaderId id) const {
        return _shaders.find(id) != _shaders.end() || _descriptors.find(id) != _descriptors.end();
    }

    Vector<ShaderId> ShaderLibrary::GetNames() const {
        Vector<ShaderId> names;
        names.reserve(_shaders.size() + _descriptors.size());
        for (const auto& [name, shader] : _shaders) {
            names.push_back(name);
        }
        for (const auto& [name, file] : _descriptors) {
            if (_shaders.find(name) == _shaders.end()) {
                names.push_back(name);
            }
        }
        std::ranges::sort(names, [](ShaderId a, ShaderId b) { return a.ToStringView() < b.ToStringView(); });
        return names;
    }

    void ShaderLibrary::LoadCooked(const FileSystem& fs, Vector<String>& findings) {
        for (const auto& [name, virtualPath] : EnumerateShaders(fs, ShaderContent::kBinaryExtension)) {
            const Path real = fs.ResolvePath(virtualPath.ToStringView());
            auto bytes = ReadFileBytes(real.View(), kMaxShaderBinaryBytes);
            if (!bytes) {
                findings.push_back(Format("{}: {}", virtualPath.ToStringView(), bytes.error()));
                continue;
            }
            auto shader = ReadShaderBinary(Span<const uint8_t>(bytes->data(), bytes->size()));
            if (!shader) {
                findings.push_back(Format("{}: {}", virtualPath.ToStringView(), shader.error()));
                continue;
            }
            if (shader->name != name) {
                findings.push_back(Format("{}: the file holds the shader '{}', not '{}'", virtualPath.ToStringView(), shader->name, name));
                continue;
            }
            Add(std::move(*shader));
        }
    }

    void ShaderLibrary::CompileDescriptors(const FileSystem& fs, const ShaderCompileEnvironment& environment, Vector<String>& findings) {
        Vector<Pair<String, PoolString>> wanted;
        for (auto& entry : EnumerateShaders(fs, ShaderContent::kDescriptorExtension)) {
            if (Find(PoolString::Intern(entry.first)) == nullptr) {
                wanted.push_back(std::move(entry));
            }
        }
        if (wanted.empty()) {
            return;
        }
        if (const String missing = CheckShaderCompileEnvironment(environment); !missing.empty()) {
            findings.push_back(Format("{} shader(s) have no cooked file and cannot be compiled: {}", wanted.size(), missing));
            return;
        }
        for (const auto& [name, virtualPath] : wanted) {
            auto compiled = CompileDescriptorFile(fs, name, String(virtualPath.ToStringView()), environment, nullptr);
            if (!compiled) {
                for (String& finding : compiled.error()) {
                    findings.push_back(std::move(finding));
                }
                continue;
            }
            Add(std::move(*compiled));
        }
    }

    void ShaderLibrary::IndexDescriptors(const FileSystem& fs) {
        _descriptors.clear();
        for (const auto& [name, virtualPath] : EnumerateShaders(fs, ShaderContent::kDescriptorExtension)) {
            _descriptors[PoolString::Intern(name)] = String(virtualPath.ToStringView());
        }
    }

    void ShaderLibrary::Index(const FileSystem& fs, ShaderCache* cache, ShaderCompileEnvironment environment, Vector<String>& findings) {
        _fs = &fs;
        _cache = cache;
        _environment = std::move(environment);
        _environmentMade = true;
        _locate = nullptr;
        _toolFailures.clear();
        LoadCooked(fs, findings);
        IndexDescriptors(fs);
    }

    void ShaderLibrary::IndexForRun(const FileSystem& fs, ShaderCache* cache, Vector<String>& findings, ShaderToolLocator locate) {
        Index(fs, cache, {}, findings);
        _locate = locate;
        _toolSearches = 0;
        _environmentMade = false;
    }

    const ShaderCompileEnvironment& ShaderLibrary::EnvironmentForCompile() {
        if (_environmentMade) {
            return _environment;
        }
        _environment = {};
        _environment.forms = DesktopRunForms();
        if (_locate == nullptr) {
            return _environment;
        }
        ++_toolSearches;
        if (Optional<ShaderToolPaths> tools = _locate()) {
            _environment.tools = std::move(*tools);
            _environmentMade = true;
        } else {
            // An environment with no tools refuses this compile; the next one searches again, up to the bound
            _environmentMade = _toolSearches >= kMaxShaderToolAttempts;
        }
        return _environment;
    }

    Path ShaderLibrary::WorkFolderParent(const ShaderCompileEnvironment& environment) const {
        if (!environment.workFolder.empty()) {
            return Path(StringView(environment.workFolder));
        }
        return _cache != nullptr ? _cache->Folder() : Path();
    }

    const CompiledShader* ShaderLibrary::CompileDescriptor(ShaderId id, const String& virtualPath) {
        const ShaderCompileEnvironment& environment = EnvironmentForCompile();
        // An environment without a work folder (a run's) gets one per compile; with no tool there is nothing to work for
        const bool needsWork = environment.workFolder.empty() && !environment.tools.slangc.empty();
        const ShaderWorkFolder work = needsWork ? ShaderWorkFolder(WorkFolderParent(environment)) : ShaderWorkFolder();
        ShaderCompileEnvironment withWork;
        const ShaderCompileEnvironment* used = &environment;
        if (!work.Folder().empty()) {
            withWork = environment;
            withWork.workFolder = work.Folder();
            used = &withWork;
        }
        bool toolDidNotRun = false;
        auto compiled = CompileDescriptorFile(*_fs, id.ToStringView(), virtualPath, *used, _cache, &toolDidNotRun);
        if (!compiled) {
            ReportProblem(id, std::move(compiled.error()), toolDidNotRun);
            return nullptr;
        }
        _toolFailures.erase(id);
        ForgetProblem(id);
        Add(std::move(*compiled));
        return Find(id);
    }

    const CompiledShader* ShaderLibrary::Resolve(ShaderId id) {
        if (const CompiledShader* found = Find(id)) {
            return found;
        }
        const auto descriptor = _descriptors.find(id);
        if (_fs == nullptr || descriptor == _descriptors.end() || _failed.find(id) != _failed.end()) {
            return nullptr;
        }
        return CompileDescriptor(id, descriptor->second);
    }

    void ShaderLibrary::Refresh() {
        if (_fs == nullptr) {
            return;
        }
        _shaders.clear();
        _failed.clear();
        _toolFailures.clear();
        _prepared.clear();
        if (_locate != nullptr && _environment.tools.slangc.empty()) {
            _environmentMade = false;
            _toolSearches = 0;
        }
        if (!_problems.empty()) {
            _problems.clear();
            ++_problemsRevision;
        }
        Vector<String> findings;
        LoadCooked(*_fs, findings);
        IndexDescriptors(*_fs);
        for (const String& finding : findings) {
            LOG_ERROR("Shader library: {}", finding);
        }
    }

    uint64_t ShaderLibrary::GetRevision(ShaderId id) const {
        const auto found = _revisions.find(id);
        return found == _revisions.end() ? 0 : found->second;
    }

    void ShaderLibrary::Replace(CompiledShader shader) {
        const ShaderId id = PoolString::Intern(shader.name);
        Add(std::move(shader));
        _revisions[id] = ++_revision;
        _failed.erase(id);
        _toolFailures.erase(id);
        ForgetProblem(id);
        // Last: a listener reads the library as it is now
        RenderEvents::ShaderReplacedEvent::Emit(id);
    }

    void ShaderLibrary::ReportProblem(ShaderId id, Vector<String> findings, bool toolDidNotRun) {
        for (const String& finding : findings) {
            LOG_ERROR("Shader '{}' cannot be built: {}", id.ToStringView(), finding);
        }
        // A search that will be made again is bounded by its own count, so only a tool that was found and did not run is counted per shader
        const bool searchesAgain = _locate != nullptr && !_environmentMade;
        if (Find(id) == nullptr && !searchesAgain && (!toolDidNotRun || ++_toolFailures[id] >= kMaxShaderToolAttempts)) {
            _failed[id] = true;
        }
        const auto descriptor = _descriptors.find(id);
        ShaderProblem problem{id, descriptor == _descriptors.end() ? String() : descriptor->second, std::move(findings)};
        const auto place = std::ranges::lower_bound(_problems, id.ToStringView(), {}, [](const ShaderProblem& known) { return known.id.ToStringView(); });
        if (place != _problems.end() && place->id == id) {
            *place = std::move(problem);
        } else {
            _problems.insert(place, std::move(problem));
        }
        ++_problemsRevision;
    }

    void ShaderLibrary::ForgetProblem(ShaderId id) {
        const auto found = std::ranges::find(_problems, id, &ShaderProblem::id);
        if (found != _problems.end()) {
            _problems.erase(found);
            ++_problemsRevision;
        }
    }

    bool ShaderLibrary::IsBuiltFrom(ShaderId id, const Vector<StringView>& sourceNames) const {
        const auto descriptor = _descriptors.find(id);
        if (descriptor == _descriptors.end()) {
            return false;
        }
        // A descriptor that does not read names no source; its repair is a change of the descriptor, which names the shader itself
        const auto text = ReadTextFile(_fs->ResolvePath(descriptor->second).View(), ShaderContent::kMaxDescriptorBytes);
        if (!text) {
            return false;
        }
        const auto read = ReadShaderDescriptor(*text);
        return read && std::ranges::find(sourceNames, StringView(read->source)) != sourceNames.end();
    }

    Vector<ShaderId> ShaderLibrary::FindShadersToReload(Span<const PoolString> changedVirtualPaths) {
        Vector<ShaderId> affected;
        if (_fs == nullptr) {
            return affected;
        }
        Vector<ShaderId> described;
        Vector<StringView> sourceNames;
        bool includeChanged = false;
        for (const PoolString path : changedVirtualPaths) {
            const StringView text = path.ToStringView();
            if (const StringView name = ShaderNameOf(text, ShaderContent::kDescriptorExtension); !name.empty()) {
                described.push_back(PoolString::Intern(name));
            } else if (!ShaderNameOf(text, ShaderContent::kIncludeExtension).empty()) {
                includeChanged = true;
            } else if (const StringView source = ShaderFileNameOf(text, ShaderContent::kSourceExtension); !source.empty()) {
                sourceNames.push_back(source);
            }
        }
        if (!described.empty()) {
            IndexDescriptors(*_fs);
        }

        const auto addOnce = [&](ShaderId id) {
            if (!IsBackendShader(id) && _descriptors.find(id) != _descriptors.end() && std::ranges::find(affected, id) == affected.end()) {
                affected.push_back(id);
            }
        };
        for (const ShaderId id : described) {
            if (_descriptors.find(id) == _descriptors.end()) {
                _failed.erase(id);
                _toolFailures.erase(id);
                ForgetProblem(id);
            }
            addOnce(id);
        }
        if (includeChanged || !sourceNames.empty()) {
            // Only what somebody asked for: the others are compiled from the new files when they are first asked for
            const auto addBuilt = [&](ShaderId id) {
                if (includeChanged || IsBuiltFrom(id, sourceNames)) {
                    addOnce(id);
                }
            };
            for (const auto& [id, shader] : _shaders) {
                addBuilt(id);
            }
            for (const auto& [id, failed] : _failed) {
                addBuilt(id);
            }
            for (const auto& [id, prepared] : _prepared) {
                addBuilt(id);
            }
            for (const ShaderProblem& problem : _problems) {
                addBuilt(problem.id);
            }
        }
        std::ranges::sort(affected, [](ShaderId a, ShaderId b) { return a.ToStringView() < b.ToStringView(); });
        return affected;
    }

    std::expected<ShaderReloadJob, Vector<String>> ShaderLibrary::PrepareReload(ShaderId id) {
        const auto descriptor = _descriptors.find(id);
        if (_fs == nullptr || descriptor == _descriptors.end()) {
            return std::unexpected(Vector<String>{Format("the shader '{}' has no descriptor", id.ToStringView())});
        }
        const String& file = descriptor->second;
        ShaderCompileEnvironment environment = EnvironmentForCompile();
        // A folder of the job's own even where the environment has one, since the job runs beside what compiles here
        ShaderWorkFolder work = environment.tools.slangc.empty() ? ShaderWorkFolder() : ShaderWorkFolder(WorkFolderParent(environment));
        environment.workFolder = work.Folder();
        auto input = ReadDescriptorInput(*_fs, file, environment);
        if (!input) {
            return std::unexpected(std::move(input.error()));
        }
        _prepared[id] = true;
        return ShaderReloadJob({}, id, file, std::move(input->text), std::move(input->request), _cache, std::move(work));
    }

}  // namespace BECore
