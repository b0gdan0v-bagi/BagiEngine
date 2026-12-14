#pragma once

#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore::ShaderToolRun {

    /// Runs one tool; a non-zero exit is an error holding the tool's own message (`slangc exited with 1: ...`), cut at a length a person can read
    [[nodiscard]] std::expected<void, String> Run(const Vector<String>& arguments);

    /// Whether the compile can start: the descriptor is usable, the tools it needs were found, and the source and the work folder are named
    [[nodiscard]] std::expected<void, String> CheckRequest(const ShaderCompileRequest& request, bool needsSpirvCross);

    /// `slangc` for one entry point of the source: the form's target, the macros, the folders `#include` searches, the entry and the output;
    /// with @p reflectionJsonPath it also writes the reflection of the compile there (`ShaderReflection.h`)
    [[nodiscard]] Vector<String> SlangArguments(const ShaderCompileRequest& request, ShaderForm form, ShaderStage stage, const String& entry, const String& output, StringView reflectionJsonPath = {});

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
