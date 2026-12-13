#include "ShaderCache.h"

#include <BECore/File/File.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Utils/Sha256.h>
#include <BECore/Utils/ToolProcess.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

namespace BECore {

    namespace {

        constexpr const char* kPrefOrganization = "BagiEngine";
        constexpr const char* kPrefApplication = "shader-cache";
        constexpr StringView kSlangcVersionArgument = "-version";
        constexpr StringView kSpirvCrossVersionArgument = "--revision";
        constexpr StringView kPartExtension = ".part";
        constexpr uint32_t kHexDigitsPerByte = 2;

#if defined(SDL_PLATFORM_EMSCRIPTEN) || defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
        constexpr bool kIsDesktop = false;
#else
        constexpr bool kIsDesktop = true;
#endif

        /// The bytes a key is made of: each part has its length before it, so two inputs never read as one
        class KeyBuilder {
        public:
            void AddNumber(uint64_t value) {
                for (uint32_t byte = 0; byte < sizeof(uint64_t); ++byte) {
                    _bytes.push_back(static_cast<uint8_t>(value >> (8 * byte)));
                }
            }

            void AddBytes(const uint8_t* data, size_t size) {
                AddNumber(size);
                _bytes.insert(_bytes.end(), data, data + size);
            }

            void AddText(StringView text) {
                AddBytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
            }

            [[nodiscard]] String Hex() const {
                const Sha256Digest digest = Sha256(Span<const uint8_t>(_bytes.data(), _bytes.size()));
                constexpr StringView kDigits = "0123456789abcdef";
                String hex;
                hex.reserve(digest.size() * kHexDigitsPerByte);
                for (const uint8_t byte : digest) {
                    hex.push_back(kDigits[byte >> 4]);
                    hex.push_back(kDigits[byte & 0x0F]);
                }
                return hex;
            }

        private:
            Vector<uint8_t> _bytes;
        };

        bool IsShaderText(StringView name) {
            const StringView extension = PathExtension(name);
            return extension == ShaderContent::kSourceExtension || extension == ShaderContent::kIncludeExtension;
        }

        /// The `.slang` and `.slangh` files of one folder as (name, text), by name; false when one does not read
        bool AddFolder(KeyBuilder& key, const String& folder) {
            Vector<String> names;
            const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView relative, FileKind kind) {
                if (kind == FileKind::File && IsShaderText(relative)) {
                    names.emplace_back(relative);
                }
                return true;
            });
            if (!walked) {
                return false;
            }
            std::ranges::sort(names);
            key.AddNumber(names.size());
            for (const String& name : names) {
                auto bytes = ReadFileBytes((Path(folder) / name).View(), kMaxShaderCacheSourceBytes);
                if (!bytes) {
                    return false;
                }
                key.AddText(name);
                key.AddBytes(bytes->data(), bytes->size());
            }
            return true;
        }

        /// What a tool says about its version: both outputs, since tools differ in the one they write to; its exit code is not read (`spirv-cross` exits with a usage error)
        Optional<String> AskVersion(const String& tool, StringView argument) {
            static Mutex mutex{BE_LOCK_SITE("Shader tool versions")};
            static HashMap<String, String> known;
            const String memo = Format("{}\n{}", tool, argument);
            {
                LockGuard lock(mutex);
                if (const auto found = known.find(memo); found != known.end()) {
                    return found->second;
                }
            }
            const StringView command[] = {tool, argument};
            auto result = RunTool(command);
            if (!result) {
                return std::nullopt;
            }
            String text = Format("{}{}", result->standardOutput, result->standardError);
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
                text.pop_back();
            }
            if (text.empty()) {
                return std::nullopt;
            }
            LockGuard lock(mutex);
            known[memo] = text;
            return text;
        }

        bool IsSafeName(StringView name) {
            return !name.empty() && name.find('/') == StringView::npos && name.find('\\') == StringView::npos;
        }

    }  // namespace

    Optional<String> QueryShaderToolVersions(const ShaderToolPaths& tools, Span<const ShaderForm> forms) {
        Optional<String> slangc = AskVersion(tools.slangc, kSlangcVersionArgument);
        if (!slangc) {
            return std::nullopt;
        }
        String versions = Format("slangc {}", *slangc);
        if (std::ranges::find(forms, ShaderForm::GlslEs) != forms.end()) {
            Optional<String> spirvCross = AskVersion(tools.spirvCross, kSpirvCrossVersionArgument);
            if (!spirvCross) {
                return std::nullopt;
            }
            versions = Format("{}\nspirv-cross {}", versions, *spirvCross);
        }
        return versions;
    }

    Path ShaderCache::DefaultFolder() {
        if (!kIsDesktop) {
            return {};
        }
        if (const char* overridden = SDL_getenv(String(kShaderCacheEnvironmentVariable).c_str()); overridden != nullptr && overridden[0] != '\0') {
            return Path(StringView(overridden));
        }
        char* pref = SDL_GetPrefPath(kPrefOrganization, kPrefApplication);
        if (pref == nullptr) {
            return {};
        }
        Path folder{StringView(pref)};
        SDL_free(pref);
        return folder;
    }

    Optional<String> ShaderCache::Key(StringView descriptorText, const ShaderCompileRequest& request, StringView toolVersions) {
        KeyBuilder key;
        key.AddNumber(kShaderCacheFormat);
        key.AddNumber(kShaderBinaryVersion);
        key.AddText(descriptorText);
        key.AddNumber(request.forms.size());
        for (const ShaderForm form : request.forms) {
            key.AddNumber(static_cast<uint64_t>(form));
        }
        key.AddText(toolVersions);
        key.AddNumber(request.includeFolders.size());
        for (const String& folder : request.includeFolders) {
            if (!AddFolder(key, folder)) {
                return std::nullopt;
            }
        }
        // The source usually lies in a folder above already; it is added on its own so a key never lacks it
        auto source = ReadFileBytes(request.sourcePath, kMaxShaderCacheSourceBytes);
        if (!source) {
            return std::nullopt;
        }
        key.AddBytes(source->data(), source->size());
        return key.Hex();
    }

    String ShaderCache::UniqueName() {
        static const String processTag = Format("{:x}{:x}{:x}", SDL_GetPerformanceCounter(), SDL_GetTicksNS(), SDL_rand_bits());
        static std::atomic<uint32_t> counter{0};
        return Format("{}.{}", processTag, counter.fetch_add(1));
    }

    String ShaderCache::PathOf(StringView name, StringView key) const {
        return String((_folder / Format("{}-{}{}", name, key, kShaderCacheExtension)).View());
    }

    std::expected<CompiledShader, String> ShaderCache::GetOrCompile(StringView name, StringView key, CompileFunction compile) {
        if (!HasFolder() || key.empty() || !IsSafeName(name)) {
            return compile();
        }
        const String path = PathOf(name, key);
        if (auto bytes = ReadFileBytes(path, kMaxShaderBinaryBytes)) {
            if (auto cached = ReadShaderBinary(Span<const uint8_t>(bytes->data(), bytes->size())); cached && cached->name == name) {
                return std::move(*cached);
            }
        }
        auto compiled = compile();
        if (compiled) {
            Store(path, *compiled);
        }
        return compiled;
    }

    void ShaderCache::Store(const String& finalPath, const CompiledShader& shader) {
        const Vector<uint8_t> bytes = WriteShaderBinary(shader);
        const String partPath = String((_folder / Format("{}{}", UniqueName(), kPartExtension)).View());
        const auto written = WriteFileAtomically(partPath, Span<const uint8_t>(bytes.data(), bytes.size()), WriteDurability::Flushed);
        if (!written) {
            if (!_writeFailed.exchange(true)) {
                LOG_WARNING("The shader cache '{}' cannot be written and is not used: {}", _folder.View(), written.error());
            }
            return;
        }
        // The part was just written, so the folder takes files and a refusal here concerns this entry alone: Windows does not replace a file
        // that someone has open (a reader, or another writer's replace). Every writer of a key writes an entry for the same inputs, so the loser
        // drops its part; a reader still sees a whole file or none, and a corrupt entry that stays is a miss next time and is written again
        if (const auto renamed = RenameFile(partPath, finalPath); !renamed) {
            static_cast<void>(RemoveFile(partPath));
            LOG_INFO("The shader cache entry '{}' is not replaced: {}", finalPath, renamed.error());
        }
    }

    void ShaderCache::Clear() {
        if (_folder.Empty()) {
            return;
        }
        Vector<String> files;
        static_cast<void>(WalkDirectory(_folder.View(), WalkMode::Folder, [&](StringView relative, FileKind kind) {
            if (kind == FileKind::File) {
                files.emplace_back(relative);
            }
            return true;
        }));
        for (const String& file : files) {
            static_cast<void>(RemoveFile((_folder / file).View()));
        }
    }

    std::expected<CompiledShader, String> CompileShaderCached(ShaderCache* cache, StringView name, StringView descriptorText, const ShaderCompileRequest& request) {
        const auto compile = [&]() -> std::expected<CompiledShader, String> { return CompileShader(name, request); };
        if (cache == nullptr) {
            return compile();
        }
        const Optional<String> versions = QueryShaderToolVersions(request.tools, Span<const ShaderForm>(request.forms.data(), request.forms.size()));
        if (!versions) {
            return compile();
        }
        const Optional<String> key = ShaderCache::Key(descriptorText, request, *versions);
        return cache->GetOrCompile(name, key.value_or(String()), compile);
    }

}  // namespace BECore
