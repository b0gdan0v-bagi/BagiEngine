#include "ShaderLibrary.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <BECore/Utils/ToolProcess.h>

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

    }  // namespace

    bool ShaderContent::IsShaderFile(StringView relative, StringView extension) {
        const String folder = Format("{}/", kFolder);
        if (!relative.starts_with(folder)) {
            return false;
        }
        const StringView name = relative.substr(folder.size());
        return name.find('/') == StringView::npos && PathExtension(name) == extension && !PathStem(name).empty();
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
            const String file(virtualPath.ToStringView());
            auto text = ReadTextFile(fs.ResolvePath(file).View(), ShaderContent::kMaxDescriptorBytes);
            if (!text) {
                findings.push_back(Format("{}: {}", file, text.error()));
                continue;
            }
            auto request = MakeShaderCompileRequest(fs, file, *text, environment);
            if (!request) {
                for (String& finding : request.error()) {
                    findings.push_back(std::move(finding));
                }
                continue;
            }
            auto compiled = CompileShader(name, *request);
            if (!compiled) {
                findings.push_back(Format("{}: {}", file, compiled.error()));
                continue;
            }
            Add(std::move(*compiled));
        }
    }

}  // namespace BECore
