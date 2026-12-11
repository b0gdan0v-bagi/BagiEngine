#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// Where the files of a shader lie, below the `config` of a content layer (`Shader/CLAUDE.md`)
    namespace ShaderContent {

        inline constexpr StringView kFolder = "shaders";
        inline constexpr StringView kDescriptorExtension = ".shader";
        inline constexpr StringView kBinaryExtension = ".shaderbin";
        inline constexpr StringView kSourceExtension = ".slang";
        inline constexpr StringView kIncludeExtension = ".slangh";

        /// A descriptor is a dozen lines; a larger file is refused before it is read
        inline constexpr size_t kMaxDescriptorBytes = 64 * 1024;

        /// True for a file of @p relative (a path below a layer's `config`, `/` between the names) that is a direct child of the shaders folder and has @p extension
        [[nodiscard]] bool IsShaderFile(StringView relative, StringView extension);

    }  // namespace ShaderContent

    /// What a compile of descriptors needs besides the content: the tools, a folder for their output and the forms to make
    struct ShaderCompileEnvironment {
        ShaderToolPaths tools;
        /// Exists and is the caller's alone while the library or the cook compiles: one shader at a time uses it
        String workFolder;
        Vector<ShaderForm> forms{kAllShaderForms.begin(), kAllShaderForms.end()};
    };

    /// `slangc` and `spirv-cross` as `FindShaderTool` finds them; nullopt without `slangc` (the other may be empty, and a compile of the GLSL ES form says so)
    [[nodiscard]] Optional<ShaderToolPaths> FindShaderToolPaths();

    /// Why @p environment cannot compile (a tool of a form it asks for is missing, no work folder), or an empty string
    [[nodiscard]] String CheckShaderCompileEnvironment(const ShaderCompileEnvironment& environment);

    /**
     * @brief The request that compiles the descriptor text @p descriptorText of the shader file @p descriptorFile
     *
     * The source is looked up in `config/shaders` through the layers of @p fs, the top layer first, and the include folders are the `shaders` folder of
     * every layer, top first, so a game's file of a name wins for the source and for what it includes. The error is every finding, each starting with
     * @p descriptorFile (no prefix when it is empty).
     */
    [[nodiscard]] std::expected<ShaderCompileRequest, Vector<String>> MakeShaderCompileRequest(const FileSystem& fs, StringView descriptorFile, StringView descriptorText,
                                                                                               const ShaderCompileEnvironment& environment);

    /**
     * @brief The compiled shaders of a program by name, from cooked files or compiled from descriptors
     *
     * Not a service: nothing in the engine reads it yet (stage 2 of `shader-assets`). A problem with a file is a finding, one line starting with the
     * virtual path of the file, and the other shaders still load. Main thread; a pointer from `Find` lives until the shader is replaced by `Add` or
     * the library is cleared.
     */
    class ShaderLibrary {
    public:
        /// Takes @p shader under its name, replacing a shader of that name
        void Add(CompiledShader shader);

        [[nodiscard]] const CompiledShader* Find(ShaderId id) const;

        [[nodiscard]] size_t Count() const {
            return _shaders.size();
        }

        void Clear() {
            _shaders.clear();
        }

        /**
         * @brief Loads every `config/shaders/<Name>.shaderbin` of @p fs; the name is the file stem and the top layer's file of a name wins
         *
         * A file that does not read, or whose name is not its stem, is a finding.
         */
        void LoadCooked(const FileSystem& fs, Vector<String>& findings);

        /**
         * @brief Compiles every `config/shaders/<Name>.shader` of @p fs whose name has no shader in the library yet
         *
         * With no tool to compile with it is one finding, not one per shader.
         */
        void CompileDescriptors(const FileSystem& fs, const ShaderCompileEnvironment& environment, Vector<String>& findings);

    private:
        UnorderedPoolMap<CompiledShader> _shaders;
    };

}  // namespace BECore
