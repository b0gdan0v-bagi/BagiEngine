#pragma once

#include <BECore/File/Path.h>
#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <atomic>
#include <expected>

namespace BECore {

    /// Bumped with `kShaderBinaryVersion`, whenever a flag of `ShaderForms.h` changes and when a tool's output is rewritten another way: neither
    /// the tools' arguments nor that rewrite are part of the key
    inline constexpr uint32_t kShaderCacheFormat = 7;

    /// Names the folder of the cache, over the default one (a test or a build machine keeps its own)
    inline constexpr StringView kShaderCacheEnvironmentVariable = "BAGI_SHADER_CACHE";

    /// A cache file is `<Name>-<key>` + this extension, in the folder of the cache
    inline constexpr StringView kShaderCacheExtension = ".shaderbin";

    /// What one `.slang` or `.slangh` of a layer may weigh when it is read into a key; a larger file makes the shader uncacheable
    inline constexpr size_t kMaxShaderCacheSourceBytes = 4 * 1024 * 1024;

    /**
     * @brief The versions of the tools @p forms will run (`slangc -version`, and `spirv-cross --revision` for the GLSL ES form), as one text for a key
     *
     * What a tool said is asked once per process; one that does not run or says nothing is run again at every call. Nullopt when a tool needed does not say, which makes the shader uncacheable rather
     * than failing it.
     */
    [[nodiscard]] Optional<String> QueryShaderToolVersions(const ShaderToolPaths& tools, Span<const ShaderForm> forms);

    /**
     * @brief A folder of compiled shaders, so a process that compiles a shader a process before it compiled does not run the tools again
     *
     * Every file is a whole `.shaderbin` under the name `<Name>-<key>.shaderbin` (`Shader/CLAUDE.md`, "Cache"). It is written by a rename, so
     * a reader sees a whole file or none, and several processes may fill one folder at once. A file that does not read back as the shader is
     * a miss and is replaced. A rename the OS refuses (Windows: the entry is open) drops the new file and the cache stays on. The engine never
     * deletes an entry. Safe to call from several threads. A cache with no folder (the web, a phone, a folder that cannot be written) compiles
     * every time.
     */
    class ShaderCache {
    public:
        /// A cache that never keeps anything
        ShaderCache() = default;

        /// A cache in @p folder, made on the first write
        explicit ShaderCache(Path folder) : _folder(std::move(folder)) {}

        /// `BAGI_SHADER_CACHE` when set, else the per-user folder of the engine on a desktop; empty on a platform that never compiles
        [[nodiscard]] static Path DefaultFolder();

        /**
         * @brief The key of the shader @p request compiles, or nullopt when an input cannot be read (the shader is then not cached)
         *
         * The SHA-256, as hex, of the format numbers, @p descriptorText as it was read, the forms, @p toolVersions and, per layer's `shaders`
         * folder in the order of `request.includeFolders`, the name and text of every `.slang` and `.slangh` in it: an include is found by the
         * compiler, not by this code, so every file counts and a file of an upper layer, or a changed include, changes the key. The text of
         * the source is in that set. Paths and times are not in it, so a checkout elsewhere shares the entries.
         */
        [[nodiscard]] static Optional<String> Key(StringView descriptorText, const ShaderCompileRequest& request, StringView toolVersions);

        using CompileFunction = FunctionRef<std::expected<CompiledShader, String>()>;

        /// The shader of @p name and @p key from the folder, else what @p compile makes, which is then written. An empty @p key or a cache with no folder only compiles
        [[nodiscard]] std::expected<CompiledShader, String> GetOrCompile(StringView name, StringView key, CompileFunction compile);

        /// As above, but what @p compile makes is written only when @p isCurrent, asked after it, says that the inputs of @p key still stand:
        /// the tools read the files themselves, so a file saved while they run may be in the result and not in the key
        [[nodiscard]] std::expected<CompiledShader, String> GetOrCompile(StringView name, StringView key, CompileFunction compile, FunctionRef<bool()> isCurrent);

        /// Removes every file this cache holds; for a test
        void Clear();

        /// A name that no other process, thread or call uses (`<process tag>.<n>`), for a file or a folder that lies beside the entries
        [[nodiscard]] static String UniqueName();

        /// The folder given at construction, empty for a cache that keeps nothing
        [[nodiscard]] const Path& Folder() const {
            return _folder;
        }

        [[nodiscard]] bool HasFolder() const {
            return !_folder.Empty() && !_writeFailed.load();
        }

    private:
        [[nodiscard]] String PathOf(StringView name, StringView key) const;
        void Store(const String& finalPath, const CompiledShader& shader);

        Path _folder;
        std::atomic<bool> _writeFailed{false};
    };

    /**
     * @brief `CompileShader` of @p request through @p cache: what the library and the cook both do for a descriptor
     *
     * @p descriptorText is the descriptor as it was read. With no cache, or when a tool does not say its version or an input cannot be read into
     * a key, the shader is compiled uncached, not refused. A shader whose inputs changed while the tools ran is returned and not stored.
     */
    [[nodiscard]] std::expected<CompiledShader, String> CompileShaderCached(ShaderCache* cache, StringView name, StringView descriptorText, const ShaderCompileRequest& request);

}  // namespace BECore
