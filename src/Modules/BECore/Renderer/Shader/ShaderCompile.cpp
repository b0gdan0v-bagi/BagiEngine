#include "ShaderCompile.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Renderer/Shader/ShaderToolRun.h>

namespace BECore {

    namespace {

        struct StageEntry {
            ShaderStage stage;
            const String* entry;
        };

        StringView Extension(ShaderForm form) {
            switch (form) {
                case ShaderForm::Metal:
                    return "metal";
                case ShaderForm::GlslEs:
                    return "glsl";
                case ShaderForm::Wgsl:
                    return "wgsl";
                default:
                    return "spv";
            }
        }

        class FormCompiler {
        public:
            explicit FormCompiler(const ShaderCompileRequest& request) : _request(request), _files(request.workFolder) {}

            std::expected<Vector<uint8_t>, String> Compile(ShaderForm form, ShaderStage stage, const String& entry) {
                const String finalPath = WorkFile(form, stage, Extension(form));
                if (form != ShaderForm::GlslEs) {
                    if (auto step = ShaderToolRun::Run(ShaderToolRun::SlangArguments(_request, form, stage, entry, finalPath), _request.toolDidNotRun); !step) {
                        return std::unexpected(std::move(step.error()));
                    }
                    return Read(finalPath);
                }
                const String spirvPath = WorkFile(form, stage, "spv");
                if (auto step = ShaderToolRun::Run(ShaderToolRun::SlangArguments(_request, form, stage, entry, spirvPath), _request.toolDidNotRun); !step) {
                    return std::unexpected(std::move(step.error()));
                }
                if (auto step = ShaderToolRun::Run(ShaderToolRun::SpirvCrossArguments(_request, stage, spirvPath, finalPath), _request.toolDidNotRun); !step) {
                    return std::unexpected(std::move(step.error()));
                }
                return Read(finalPath);
            }

        private:
            String WorkFile(ShaderForm form, ShaderStage stage, StringView extension) {
                return _files.Name(Format("{}.{}.{}", EnumUtils<ShaderForm>::ToString(form), EnumUtils<ShaderStage>::ToString(stage), extension));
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
            ShaderToolRun::WorkFiles _files;
        };

    }  // namespace

    std::expected<ShaderBlobs, String> CompileShaderForms(const ShaderCompileRequest& request) {
        const bool needsSpirvCross = std::ranges::find(request.forms, ShaderForm::GlslEs) != request.forms.end();
        if (auto checked = ShaderToolRun::CheckRequest(request, needsSpirvCross); !checked) {
            return std::unexpected(std::move(checked.error()));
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
