#include "ShaderLibrary.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <BECore/Utils/ToolProcess.h>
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

        constexpr StringView kWorkFolderPrefix = "work-";

        /// The shader of the descriptor file @p file, compiled through @p cache when there is one; the error is findings, each starting with the file
        std::expected<CompiledShader, Vector<String>> CompileDescriptorFile(const FileSystem& fs, StringView name, const String& file, const ShaderCompileEnvironment& environment,
                                                                            ShaderCache* cache) {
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
            const auto compile = [&]() -> std::expected<CompiledShader, String> { return CompileShader(name, *request); };
            std::expected<CompiledShader, String> compiled;
            const Optional<String> versions = cache != nullptr ? QueryShaderToolVersions(environment.tools, Span<const ShaderForm>(environment.forms.data(), environment.forms.size())) : std::nullopt;
            if (versions) {
                const Optional<String> key = ShaderCache::Key(*text, *request, *versions);
                compiled = cache->GetOrCompile(name, key.value_or(String()), compile);
            } else {
                compiled = compile();
            }
            if (!compiled) {
                return std::unexpected(Vector<String>{Format("{}: {}", file, compiled.error())});
            }
            return std::move(*compiled);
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
            return Format("{} was not found: shaders cannot be compiled here (install the Vulkan SDK or put it on PATH)", kSlangcName);
        }
        if (environment.tools.spirvCross.empty() && std::ranges::find(environment.forms, ShaderForm::GlslEs) != environment.forms.end()) {
            return Format("{} was not found: the GLSL ES form cannot be made here", kSpirvCrossName);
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

    ShaderLibrary::~ShaderLibrary() {
        if (!_ownWorkFolder.empty()) {
            static_cast<void>(RemoveTree(_ownWorkFolder));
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
        _runEnvironment = false;
        _environmentMade = true;
        LoadCooked(fs, findings);
        IndexDescriptors(fs);
    }

    void ShaderLibrary::IndexForRun(const FileSystem& fs, ShaderCache* cache, Vector<String>& findings) {
        Index(fs, cache, {}, findings);
        _runEnvironment = true;
        _environmentMade = false;
    }

    const ShaderCompileEnvironment& ShaderLibrary::EnvironmentForCompile() {
        if (_environmentMade) {
            return _environment;
        }
        _environmentMade = true;
        _environment = {};
        if (Optional<ShaderToolPaths> tools = FindShaderToolPaths()) {
            _environment.tools = std::move(*tools);
        }
        _environment.forms = DesktopRunForms();
        if (_cache != nullptr && !_cache->Folder().Empty()) {
            const String folder = String((_cache->Folder() / Format("{}{}", kWorkFolderPrefix, ShaderCache::UniqueName())).View());
            if (CreateDirectories(folder)) {
                _ownWorkFolder = folder;
                _environment.workFolder = folder;
            }
        }
        return _environment;
    }

    const CompiledShader* ShaderLibrary::CompileDescriptor(ShaderId id, const String& virtualPath) {
        auto compiled = CompileDescriptorFile(*_fs, id.ToStringView(), virtualPath, EnvironmentForCompile(), _cache);
        if (!compiled) {
            for (const String& finding : compiled.error()) {
                LOG_ERROR("Shader '{}' cannot be built: {}", id.ToStringView(), finding);
            }
            return nullptr;
        }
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
        const CompiledShader* compiled = CompileDescriptor(id, descriptor->second);
        if (compiled == nullptr) {
            _failed[id] = true;
        }
        return compiled;
    }

    void ShaderLibrary::Refresh() {
        if (_fs == nullptr) {
            return;
        }
        _shaders.clear();
        _failed.clear();
        Vector<String> findings;
        LoadCooked(*_fs, findings);
        IndexDescriptors(*_fs);
        for (const String& finding : findings) {
            LOG_ERROR("Shader library: {}", finding);
        }
    }

}  // namespace BECore
