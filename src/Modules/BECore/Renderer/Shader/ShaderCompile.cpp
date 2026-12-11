#include "ShaderCompile.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/ToolProcess.h>

namespace BECore {

    namespace {

        using namespace ShaderFormArguments;

        constexpr size_t kMaxToolMessageChars = 4000;
        constexpr StringView kMessageCut = " ...";

        struct StageEntry {
            ShaderStage stage;
            const String* entry;
        };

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

        std::expected<void, String> RunStep(const Vector<String>& arguments) {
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

        /// `slangc` for one entry point of the source: the form's target, the macros, the folders `#include` searches, the entry and the output
        Vector<String> SlangArguments(const ShaderCompileRequest& request, ShaderForm form, ShaderStage stage, const String& entry, const String& output) {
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
            arguments.emplace_back("-o");
            arguments.push_back(output);
            return arguments;
        }

        /// `spirv-cross` over the SPIR-V of one stage of the GLSL ES form: clip space and Y as GL has them, the interface by location as `bagiVarying<n>`
        Vector<String> SpirvCrossArguments(const ShaderCompileRequest& request, ShaderStage stage, const String& input, const String& output) {
            Vector<String> arguments;
            arguments.push_back(request.tools.spirvCross);
            arguments.push_back(input);
            arguments.emplace_back("--es");
            arguments.emplace_back("--version");
            arguments.emplace_back(kGlslEsVersion);
            arguments.emplace_back("--flip-vert-y");
            arguments.emplace_back("--fixup-clipspace");
            const StringView side = stage == ShaderStage::Vertex ? "out" : "in";
            for (uint32_t location = 0; location < kGlslEsVaryingCount; ++location) {
                arguments.emplace_back("--rename-interface-variable");
                arguments.emplace_back(side);
                arguments.push_back(Format("{}", location));
                arguments.push_back(Format("{}{}", kGlslEsVaryingPrefix, location));
            }
            arguments.emplace_back("--output");
            arguments.push_back(output);
            return arguments;
        }

        StringView Extension(ShaderForm form) {
            switch (form) {
                case ShaderForm::Metal:
                    return "metal";
                case ShaderForm::GlslEs:
                    return "glsl";
                default:
                    return "spv";
            }
        }

        class FormCompiler {
        public:
            explicit FormCompiler(const ShaderCompileRequest& request) : _request(request) {}

            ~FormCompiler() {
                for (const String& file : _written) {
                    [[maybe_unused]] const auto removed = RemoveFile(file);
                }
            }
            FormCompiler(const FormCompiler&) = delete;
            FormCompiler& operator=(const FormCompiler&) = delete;

            std::expected<Vector<uint8_t>, String> Compile(ShaderForm form, ShaderStage stage, const String& entry) {
                const String finalPath = WorkFile(form, stage, Extension(form));
                if (form != ShaderForm::GlslEs) {
                    if (auto step = RunStep(SlangArguments(_request, form, stage, entry, finalPath)); !step) {
                        return std::unexpected(std::move(step.error()));
                    }
                    return Read(finalPath);
                }
                const String spirvPath = WorkFile(form, stage, "spv");
                if (auto step = RunStep(SlangArguments(_request, form, stage, entry, spirvPath)); !step) {
                    return std::unexpected(std::move(step.error()));
                }
                if (auto step = RunStep(SpirvCrossArguments(_request, stage, spirvPath, finalPath)); !step) {
                    return std::unexpected(std::move(step.error()));
                }
                return Read(finalPath);
            }

        private:
            /// Named before the tool runs, so a file a failed tool half wrote is removed too
            String WorkFile(ShaderForm form, ShaderStage stage, StringView extension) {
                const Path path = Path(StringView(_request.workFolder)) / Format("{}.{}.{}", EnumUtils<ShaderForm>::ToString(form), EnumUtils<ShaderStage>::ToString(stage), extension);
                _written.emplace_back(path.View());
                return _written.back();
            }

            static std::expected<Vector<uint8_t>, String> Read(const String& path) {
                auto bytes = ReadFileBytes(path);
                if (!bytes) {
                    return std::unexpected(Format("the tool wrote no output: {}", bytes.error()));
                }
                if (bytes->empty()) {
                    return std::unexpected(String("the tool wrote an empty output"));
                }
                return bytes;
            }

            const ShaderCompileRequest& _request;
            Vector<String> _written;
        };

    }  // namespace

    std::expected<ShaderBlobs, String> CompileShaderForms(const ShaderCompileRequest& request) {
        if (const Vector<String> findings = FindShaderDescriptorFindings(request.descriptor); !findings.empty()) {
            return std::unexpected(Format("the descriptor of {} is not usable: {}", request.sourcePath, findings.front()));
        }
        if (request.tools.slangc.empty()) {
            return std::unexpected(String("slangc was not found"));
        }
        if (request.tools.spirvCross.empty() && std::ranges::find(request.forms, ShaderForm::GlslEs) != request.forms.end()) {
            return std::unexpected(String("spirv-cross was not found"));
        }
        if (request.sourcePath.empty() || request.workFolder.empty()) {
            return std::unexpected(String("the compile needs a source path and a work folder"));
        }

        Vector<StageEntry> stages;
        stages.push_back({ShaderStage::Vertex, &request.descriptor.vertexEntry});
        if (request.descriptor.HasFragmentStage()) {
            stages.push_back({ShaderStage::Fragment, &request.descriptor.fragmentEntry});
        }

        ShaderBlobs blobs;
        FormCompiler compiler(request);
        for (const ShaderForm form : request.forms) {
            for (const StageEntry& stage : stages) {
                auto code = compiler.Compile(form, stage.stage, *stage.entry);
                if (!code) {
                    return std::unexpected(Format("{} {} stage of {}: {}", EnumUtils<ShaderForm>::ToString(form), EnumUtils<ShaderStage>::ToString(stage.stage),
                                                  Path(StringView(request.sourcePath)).Filename().View(), code.error()));
                }
                blobs.Set(form, stage.stage, std::move(*code));
            }
        }
        return blobs;
    }

}  // namespace BECore
