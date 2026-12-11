#include "ShaderToolRun.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/ToolProcess.h>

namespace BECore::ShaderToolRun {

    namespace {

        using namespace ShaderFormArguments;

        constexpr size_t kMaxToolMessageChars = 4000;
        constexpr StringView kMessageCut = " ...";

        /// The tool's own words: what it wrote to standard error, else to standard output, as long as a person can read
        String ToolMessage(const ToolResult& result) {
            const String& text = result.standardError.empty() ? result.standardOutput : result.standardError;
            StringView view = text;
            while (!view.empty() && (view.back() == '\n' || view.back() == '\r' || view.back() == ' ')) {
                view.remove_suffix(1);
            }
            if (view.size() <= kMaxToolMessageChars) {
                return String(view);
            }
            return Format("{}{}", view.substr(0, kMaxToolMessageChars), kMessageCut);
        }

        String SpirvTargetProfile(ShaderForm form) {
            return String(form == ShaderForm::VulkanSpirv ? kVulkanSpirvProfile : kSpirv10Profile);
        }

        /// The macros of a form and stage: those of the descriptor, and what selects the form's layout
        Vector<String> FormDefines(const ShaderDescriptor& descriptor, ShaderForm form, ShaderStage stage) {
            Vector<String> defines;
            if (form == ShaderForm::SdlSpirv) {
                defines.emplace_back(stage == ShaderStage::Vertex ? kSdlVertexDefine : kSdlFragmentDefine);
            } else if (form == ShaderForm::GlslEs) {
                defines.emplace_back(kUniformDrawDefine);
            }
            defines.insert(defines.end(), descriptor.defines.begin(), descriptor.defines.end());
            if (form == ShaderForm::GlslEs) {
                defines.insert(defines.end(), descriptor.webGlDefines.begin(), descriptor.webGlDefines.end());
            }
            return defines;
        }

    }  // namespace

    std::expected<void, String> Run(const Vector<String>& arguments) {
        Vector<StringView> argv;
        argv.reserve(arguments.size());
        for (const String& argument : arguments) {
            argv.push_back(argument);
        }
        const auto result = RunTool(Span<const StringView>(argv.data(), argv.size()));
        if (!result) {
            return std::unexpected(result.error());
        }
        if (result->exitCode != 0) {
            const String message = ToolMessage(*result);
            return std::unexpected(Format("{} exited with {}{}{}", Path(StringView(arguments.front())).Filename().View(), result->exitCode, message.empty() ? "" : ": ", message));
        }
        return {};
    }

    std::expected<void, String> CheckRequest(const ShaderCompileRequest& request, bool needsSpirvCross) {
        if (const Vector<String> findings = FindShaderDescriptorFindings(request.descriptor); !findings.empty()) {
            return std::unexpected(Format("the descriptor of {} is not usable: {}", request.sourcePath, findings.front()));
        }
        if (request.tools.slangc.empty()) {
            return std::unexpected(String("slangc was not found"));
        }
        if (needsSpirvCross && request.tools.spirvCross.empty()) {
            return std::unexpected(String("spirv-cross was not found"));
        }
        if (request.sourcePath.empty() || request.workFolder.empty()) {
            return std::unexpected(String("the compile needs a source path and a work folder"));
        }
        return {};
    }

    Vector<String> SlangArguments(const ShaderCompileRequest& request, ShaderForm form, ShaderStage stage, const String& entry, const String& output, StringView reflectionJsonPath) {
        Vector<String> arguments;
        arguments.push_back(request.tools.slangc);
        arguments.push_back(request.sourcePath);
        if (form == ShaderForm::Metal) {
            arguments.emplace_back("-target");
            arguments.emplace_back("metal");
        } else {
            arguments.emplace_back("-target");
            arguments.emplace_back("spirv");
            arguments.emplace_back("-profile");
            arguments.push_back(SpirvTargetProfile(form));
            if (form != ShaderForm::VulkanSpirv) {
                arguments.emplace_back("-warnings-disable");
                arguments.emplace_back(kSpirv10Warning);
            }
        }
        arguments.emplace_back("-matrix-layout-column-major");
        for (const String& define : FormDefines(request.descriptor, form, stage)) {
            arguments.push_back(Format("-D{}", define));
        }
        for (const String& folder : request.includeFolders) {
            arguments.push_back(Format("-I{}", folder));
        }
        arguments.emplace_back("-entry");
        arguments.push_back(entry);
        if (!reflectionJsonPath.empty()) {
            arguments.emplace_back("-reflection-json");
            arguments.emplace_back(reflectionJsonPath);
        }
        arguments.emplace_back("-o");
        arguments.push_back(output);
        return arguments;
    }

    WorkFiles::~WorkFiles() {
        for (const String& file : _named) {
            [[maybe_unused]] const auto removed = RemoveFile(file);
        }
    }

    String WorkFiles::Name(StringView fileName) {
        _named.emplace_back((Path(StringView(_folder)) / fileName).View());
        return _named.back();
    }

}  // namespace BECore::ShaderToolRun
