#pragma once

#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore::ShaderToolRun {

    inline constexpr StringView kSlangcVersionArgument = "-version";
    /// The oldest `slangc` the engine compiles with (`CLAUDE.md` of this folder, "The forms")
    inline constexpr uint32_t kMinSlangcMajor = 2026;
    inline constexpr uint32_t kMinSlangcMinor = 17;
    /// The Vulkan SDK that carries the minimum, which the refusal tells a person to install
    inline constexpr StringView kMinSlangcVulkanSdk = "1.4.363.0";

    /// What @p tool says about its version when run with @p argument: both outputs, since tools differ in the one they write to; its exit code is
    /// not read (`spirv-cross` exits with a usage error). A text the tool did say is remembered for the process by tool and argument, from any thread;
    /// nullopt when the tool does not run or says nothing, which is not remembered: the next call runs it again
    [[nodiscard]] Optional<String> AskVersion(const String& tool, StringView argument);

    /// Why the `slangc` at @p slangcPath is too old by what it says about its version, or an empty string; a text that does not start with
    /// `<major>.<minor>` (a `v` before it or not) is let through, since a build from source may print anything
    [[nodiscard]] String FindSlangcVersionProblem(StringView slangcPath, StringView versionText);

    /// Runs one tool; a non-zero exit is an error holding the tool's own message (`slangc exited with 1: ...`), cut at a length a person can read.
    /// A tool that did not start or did not run to its end is an error too, and sets @p toolDidNotRun when there is one
    [[nodiscard]] std::expected<void, String> Run(const Vector<String>& arguments, bool* toolDidNotRun = nullptr);

    /// Whether the compile can start: the descriptor is usable, the tools it needs were found, and the source and the work folder are named
    [[nodiscard]] std::expected<void, String> CheckRequest(const ShaderCompileRequest& request, bool needsSpirvCross);

    /// `slangc` for one entry point of the source: the form's target, the macros, the folders `#include` searches, the entry and the output;
    /// with @p reflectionJsonPath it also writes the reflection of the compile there (`ShaderReflection.h`)
    [[nodiscard]] Vector<String> SlangArguments(const ShaderCompileRequest& request, ShaderForm form, ShaderStage stage, const String& entry, const String& output, StringView reflectionJsonPath = {});

    /// `spirv-cross` over the SPIR-V of one stage of the GLSL ES form: clip space and Y as GL has them, the interface by location as `bagiVarying<n>`
    [[nodiscard]] Vector<String> SpirvCrossArguments(const ShaderCompileRequest& request, ShaderStage stage, const String& input, const String& output);

    /// The files one compile makes in its work folder. Each is named before the tool runs, so one a failed tool half wrote is removed too, and the
    /// destructor removes them all, on success and on failure
    class WorkFiles {
    public:
        explicit WorkFiles(const String& folder) : _folder(folder) {}
        ~WorkFiles();
        WorkFiles(const WorkFiles&) = delete;
        WorkFiles& operator=(const WorkFiles&) = delete;

        /// The path of @p fileName in the folder
        [[nodiscard]] String Name(StringView fileName);

    private:
        String _folder;
        Vector<String> _named;
    };

}  // namespace BECore::ShaderToolRun
