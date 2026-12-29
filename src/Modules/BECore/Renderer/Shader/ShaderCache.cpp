#include "ShaderCache.h"

#include <BECore/File/File.h>
#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/Renderer/Shader/ShaderSourceView.h>
#include <BECore/Renderer/Shader/ShaderToolRun.h>
#include <BECore/Utils/Environment.h>
#include <BECore/Utils/Sha256.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_platform_defines.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

namespace BECore {

    namespace {

        constexpr const char* kPrefOrganization = "BagiEngine";
        constexpr const char* kPrefApplication = "shader-cache";
        constexpr StringView kSpirvCrossVersionArgument = "--revision";
        constexpr StringView kPartExtension = ".part";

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
                const Span<const uint8_t> bytes = StringUtils::AsBytes(text);
                AddBytes(bytes.data(), bytes.size());
            }

            [[nodiscard]] String Hex() const {
                return Sha256Hex(Sha256(Span<const uint8_t>(_bytes.data(), _bytes.size())));
            }

        private:
            Vector<uint8_t> _bytes;
        };

        /// The `.slang` and `.slangh` files of one folder as (name, text), by name; false when one does not read
        bool AddFolder(KeyBuilder& key, const String& folder) {
            const auto names = ListShaderTexts(folder);
            if (!names) {
                return false;
            }
            key.AddNumber(names->size());
            for (const String& name : *names) {
                auto bytes = ReadFileBytes((Path(folder) / name).View(), kMaxShaderCacheSourceBytes);
                if (!bytes) {
                    return false;
                }
                key.AddText(name);
                key.AddBytes(bytes->data(), bytes->size());
            }
            return true;
        }

        /// What the runs of @p request pass to the tools, with every tool and path left out: the builders are those of the runs, so a changed flag
        /// changes the key
        void AddToolArguments(KeyBuilder& key, const ShaderCompileRequest& request) {
            ShaderCompileRequest pathless = request;
            pathless.tools = {};
            pathless.sourcePath.clear();
            pathless.includeFolders.clear();
            const auto add = [&key](const Vector<String>& arguments) {
                key.AddNumber(arguments.size());
                for (const String& argument : arguments) {
                    key.AddText(argument);
                }
            };
            const auto addStage = [&](ShaderStage stage, const String& entry) {
                // The reflection of a shader comes from a run of this form, whatever the forms asked for
                add(ShaderToolRun::SlangArguments(pathless, ShaderForm::VulkanSpirv, stage, entry, {}));
                for (const ShaderForm form : pathless.forms) {
                    add(ShaderToolRun::SlangArguments(pathless, form, stage, entry, {}));
                    if (form == ShaderForm::GlslEs) {
                        add(ShaderToolRun::SpirvCrossArguments(pathless, stage, {}, {}));
                    }
                }
            };
            addStage(ShaderStage::Vertex, pathless.descriptor.vertexEntry);
            if (pathless.descriptor.HasFragmentStage()) {
                addStage(ShaderStage::Fragment, pathless.descriptor.fragmentEntry);
            }
        }

        bool IsSafeName(StringView name) {
            return !name.empty() && name.find('/') == StringView::npos && name.find('\\') == StringView::npos;
        }

    }  // namespace

    Optional<String> QueryShaderToolVersions(const ShaderToolPaths& tools, Span<const ShaderForm> forms) {
        Optional<String> slangc = ShaderToolRun::AskVersion(tools.slangc, ShaderToolRun::kSlangcVersionArgument);
        if (!slangc) {
            return std::nullopt;
        }
        String versions = Format("slangc {}", *slangc);
        if (std::ranges::find(forms, ShaderForm::GlslEs) != forms.end()) {
            Optional<String> spirvCross = ShaderToolRun::AskVersion(tools.spirvCross, kSpirvCrossVersionArgument);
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
        if (const Optional<String> overridden = ReadEnvironmentVariable(String(kShaderCacheEnvironmentVariable).c_str())) {
            return Path(*overridden);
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
        AddToolArguments(key, request);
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
        const auto current = [] { return true; };
        return GetOrCompile(name, key, compile, current);
    }

    std::expected<CompiledShader, String> ShaderCache::GetOrCompile(StringView name, StringView key, CompileFunction compile, FunctionRef<bool()> isCurrent) {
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
        if (compiled && isCurrent()) {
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
        // that someone has open (a reader, or another writer's replace). A writer of a key stores only what it compiled while the inputs of that
        // key stood still, so two writers have alike entries and the loser drops its part; a reader still sees a whole file or none, and a
        // corrupt entry that stays is a miss next time and is written again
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
        const auto isCurrent = [&] { return ShaderCache::Key(descriptorText, request, *versions) == key; };
        return cache->GetOrCompile(name, key.value_or(String()), compile, isCurrent);
    }

}  // namespace BECore
