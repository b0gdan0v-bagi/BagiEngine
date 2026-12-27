#pragma once

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Renderer/Gpu/GpuTypes.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Renderer/Shader/ShaderReloadJob.h>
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

    /// Finds the shader tools for whoever compiles; the engine's own is `FindShaderToolPaths`, a test gives its own to have none
    using ShaderToolLocator = Optional<ShaderToolPaths> (*)();

    /// How often a library tries what failed because a tool did not run: a search for the tools, and the compile of one shader. Drawing asks at
    /// every frame, and a hung tool blocks its caller for its whole time limit, so it is not for ever
    inline constexpr uint32_t kMaxShaderToolAttempts = 3;

    /// Why @p environment cannot compile (a tool of a form it asks for is missing, a `slangc` below the minimum, no work folder), or an empty string; asks `slangc` its version, once per process when
    /// it answers (again at every call while it does not)
    [[nodiscard]] String CheckShaderCompileEnvironment(const ShaderCompileEnvironment& environment);

    /**
     * @brief The request that compiles the descriptor text @p descriptorText of the shader file @p descriptorFile
     *
     * The source is looked up in `config/shaders` through the layers of @p fs, the top layer first, and the include folders are the `shaders` folder of
     * every layer, top first, so a game's file of a name wins for the source and for what it includes, also for what lies beside an engine source
     * (`ShaderSourceView.h`). The error is every finding, each starting with @p descriptorFile (no prefix when it is empty).
     */
    [[nodiscard]] std::expected<ShaderCompileRequest, Vector<String>> MakeShaderCompileRequest(const FileSystem& fs, StringView descriptorFile, StringView descriptorText,
                                                                                               const ShaderCompileEnvironment& environment);

    /// Why the newest text of a shader did not become the shader in use
    struct ShaderProblem {
        ShaderId id;
        /// The virtual path of the shader's descriptor, empty when the library has none of that name
        String descriptorFile;
        /// As the compile gives them, each starting with `descriptorFile` when it comes from a file (`ParseShaderDiagnostics` reads one)
        Vector<String> findings;
    };

    /**
     * @brief The compiled shaders of a program by name, from cooked files or compiled from descriptors; the service behind the backends
     *
     * A service (`CoreManager::GetShaderLibrary()`) filled lazily: `Index` only reads the cooked files and notes the names of the descriptors, and a
     * shader with no cooked file is compiled by the first `Resolve` of it, through the cache. Most processes never draw 3D, and the engine's shaders
     * are about a hundred tool runs. A problem with a file is a finding, one line starting with the virtual path of the file, and the other shaders
     * still load. Main thread (`PrepareReload` gives the work for another); a pointer from `Find` or `Resolve` lives until the shader is replaced by `Add`
     * or `Replace`, or the library is cleared or refreshed.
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

        /// `Index` for a program that runs: the tools of @p locate and `DesktopRunForms()` are found at the first compile, so a process
        /// that compiles nothing starts no tool, and each compile works in a folder of its own that is removed when it is done. A search that
        /// finds nothing is made again at a later compile, `kMaxShaderToolAttempts` times in all
        void IndexForRun(const FileSystem& fs, ShaderCache* cache, Vector<String>& findings, ShaderToolLocator locate = &FindShaderToolPaths);

        /**
         * @brief The shader of @p id: the library's own, else the descriptor of that name compiled and added, else null
         *
         * An unknown name is null and says nothing. A descriptor that does not compile, or that cannot be compiled here, is one `LOG_ERROR` (the
         * name, the form, the stage and the tool's message) and is remembered as failed, so a frame that asks again does not run the tools again.
         * A tool that did not run is no word about the descriptor: such a shader is tried again, and logged, up to `kMaxShaderToolAttempts` times.
         */
        [[nodiscard]] const CompiledShader* Resolve(ShaderId id);

        /// Empties the library and indexes again over the same file system, so a layer mounted since is seen; findings are logged, and the
        /// problems of the shaders are forgotten
        void Refresh();

        /// Moves at every `Replace`, so whoever keeps something made from a shader compares it with the value it saw
        [[nodiscard]] uint64_t GetRevision() const {
            return _revision;
        }

        /// The value of `GetRevision()` at the last `Replace` of @p id, 0 when it was never replaced
        [[nodiscard]] uint64_t GetRevision(ShaderId id) const;

        /**
         * @brief `Add` of a newer build of a shader: the revisions move, its problem and the memory of a failure are forgotten, and
         * `RenderEvents::ShaderReplacedEvent` is emitted
         */
        void Replace(CompiledShader shader);

        /**
         * @brief The shaders a change of the files at @p changedVirtualPaths touches, each once, sorted by text (`Shader/CLAUDE.md`, "Reload")
         *
         * A changed descriptor makes the library read the names of the descriptors again. The shaders of `BackendShaderIds` are never here.
         */
        [[nodiscard]] Vector<ShaderId> FindShadersToReload(Span<const PoolString> changedVirtualPaths);

        /// The compile of the descriptor of @p id as its files read now, to run on any thread; the error is findings, for `ReportProblem`
        [[nodiscard]] std::expected<ShaderReloadJob, Vector<String>> PrepareReload(ShaderId id);

        /**
         * @brief Remembers why @p id could not be built from its newest text, and logs each finding
         *
         * The shader in use, when there is one, stays; without one the name counts as failed, so `Resolve` does not run the tools again. With
         * @p toolDidNotRun it counts as failed only at the `kMaxShaderToolAttempts`th such report, and while the tools are still searched for not at all.
         */
        void ReportProblem(ShaderId id, Vector<String> findings, bool toolDidNotRun = false);

        /// Sorted by the name of the shader; at most one per shader
        [[nodiscard]] const Vector<ShaderProblem>& GetProblems() const {
            return _problems;
        }

        /// Moves whenever `GetProblems()` changes
        [[nodiscard]] uint64_t GetProblemsRevision() const {
            return _problemsRevision;
        }

    private:
        [[nodiscard]] const CompiledShader* CompileDescriptor(ShaderId id, const String& virtualPath);
        [[nodiscard]] const ShaderCompileEnvironment& EnvironmentForCompile();
        /// Where the work folder of a compile lies
        [[nodiscard]] Path WorkFolderParent(const ShaderCompileEnvironment& environment) const;
        void IndexDescriptors(const FileSystem& fs);
        void ForgetProblem(ShaderId id);
        /// Whether the descriptor of @p id names one of the files of @p sourceNames as its source
        [[nodiscard]] bool IsBuiltFrom(ShaderId id, const Vector<StringView>& sourceNames) const;

        UnorderedPoolMap<CompiledShader> _shaders;
        UnorderedPoolMap<String> _descriptors;
        UnorderedPoolMap<bool> _failed;
        /// Per shader, the compiles a tool did not run for
        UnorderedPoolMap<uint32_t> _toolFailures;
        /// The names a reload job was made for, which count as asked for while the job runs
        UnorderedPoolMap<bool> _prepared;
        UnorderedPoolMap<uint64_t> _revisions;
        Vector<ShaderProblem> _problems;
        uint64_t _revision = 0;
        uint64_t _problemsRevision = 0;
        const FileSystem* _fs = nullptr;
        ShaderCache* _cache = nullptr;
        ShaderCompileEnvironment _environment;
        /// Set by `IndexForRun` alone: an environment that was given is not searched for
        ShaderToolLocator _locate = nullptr;
        uint32_t _toolSearches = 0;
        /// Off while the tools are still to be searched for
        bool _environmentMade = false;
    };

}  // namespace BECore
