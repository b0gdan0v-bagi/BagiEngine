#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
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
        /// Exists and is the caller's alone while the library or the cook compiles: one shader at a time uses it; empty in a run's environment, where
        /// the library makes one per compile
        String workFolder;
        Vector<ShaderForm> forms{kAllShaderForms.begin(), kAllShaderForms.end()};
    };

    /// The forms a desktop program takes and a run without a cook makes: the GLSL ES form only serves the web and a phone, which never compile, and
    /// a cooked file has every form
    [[nodiscard]] Vector<ShaderForm> DesktopRunForms();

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
     * @brief The compiled shaders of a program by name, from cooked files or compiled from descriptors; the service behind the backends
     *
     * A service (`CoreManager::GetShaderLibrary()`) filled lazily: `Index` only reads the cooked files and notes the names of the descriptors, and a
     * shader with no cooked file is compiled by the first `Resolve` of it, through the cache. Most processes never draw 3D, and the engine's shaders
     * are about a hundred tool runs. A problem with a file is a finding, one line starting with the virtual path of the file, and the other shaders
     * still load. Main thread; a pointer from `Find` or `Resolve` lives until the shader is replaced by `Add`, or the library is cleared or refreshed.
     */
    class ShaderLibrary {
    public:
        ShaderLibrary() = default;
        ShaderLibrary(const ShaderLibrary&) = delete;
        ShaderLibrary& operator=(const ShaderLibrary&) = delete;

        /// Takes @p shader under its name, replacing a shader of that name
        void Add(CompiledShader shader);

        [[nodiscard]] const CompiledShader* Find(ShaderId id) const;

        /// Whether a shader or a descriptor of the name is there, compiled or not; false tells a name nobody has from one that does not build
        [[nodiscard]] bool Knows(ShaderId id) const;

        /// Every name `Knows` answers true for, sorted by text
        [[nodiscard]] Vector<ShaderId> GetNames() const;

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

        /**
         * @brief Makes the library lazy over @p fs: `LoadCooked`, and the names of the descriptors of every layer are kept for `Resolve`
         *
         * @p fs outlives the library. @p cache, which may be null, is where a compile is kept (it outlives the library too). A later `Resolve`
         * compiles with @p environment.
         */
        void Index(const FileSystem& fs, ShaderCache* cache, ShaderCompileEnvironment environment, Vector<String>& findings);

        /// `Index` for a program that runs: the tools of `FindShaderToolPaths` and `DesktopRunForms()` are found at the first compile, so a process
        /// that compiles nothing starts no tool, and each compile works in a folder of its own that is removed when it is done
        void IndexForRun(const FileSystem& fs, ShaderCache* cache, Vector<String>& findings);

        /**
         * @brief The shader of @p id: the library's own, else the descriptor of that name compiled and added, else null
         *
         * An unknown name is null and says nothing. A descriptor that does not compile, or that cannot be compiled here, is one `LOG_ERROR` (the
         * name, the form, the stage and the tool's message) and is remembered as failed, so a frame that asks again does not run the tools again.
         */
        [[nodiscard]] const CompiledShader* Resolve(ShaderId id);

        /// Empties the library and indexes again over the same file system, so a layer mounted since is seen; findings are logged
        void Refresh();

    private:
        [[nodiscard]] const CompiledShader* CompileDescriptor(ShaderId id, const String& virtualPath);
        [[nodiscard]] const ShaderCompileEnvironment& EnvironmentForCompile();
        void IndexDescriptors(const FileSystem& fs);

        UnorderedPoolMap<CompiledShader> _shaders;
        UnorderedPoolMap<String> _descriptors;
        UnorderedPoolMap<bool> _failed;
        const FileSystem* _fs = nullptr;
        ShaderCache* _cache = nullptr;
        ShaderCompileEnvironment _environment;
        bool _environmentMade = false;
    };

}  // namespace BECore
