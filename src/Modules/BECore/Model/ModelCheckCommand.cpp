#include "ModelCheckCommand.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Model/GltfImport.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr StringView kCheckPrefix = "--check-model=";
        constexpr StringView kCheckFlag = "--check-model";

        void WriteCounts(JsonWriter& writer, const ModelData& model) {
            size_t vertices = 0;
            size_t indices = 0;
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    vertices += primitive.mesh.vertices.size();
                    indices += primitive.mesh.indices.size();
                }
            }
            size_t joints = 0;
            for (const ModelSkin& skin : model.skins) {
                joints = eastl::max(joints, skin.joints.size());
            }

            writer.Member("meshes", model.meshes.size());
            writer.Member("vertices", vertices);
            writer.Member("triangles", indices / 3);
            writer.Member("materials", model.materials.size());
            writer.Member("images", model.images.size());
            writer.Member("skins", model.skins.size());
            writer.Member("joints", joints);
            writer.Member("clips", model.clips.size());
            writer.Key("warnings");
            writer.BeginArray();
            for (const String& warning : model.warnings) {
                writer.Value(StringView(warning));
            }
            writer.EndArray();
        }

    }  // namespace

    std::expected<Optional<String>, String> ParseModelCheckArguments(Span<const String> arguments) {
        Optional<String> file;
        for (const String& argument : arguments) {
            const StringView view(argument.data(), argument.size());
            if (view != kCheckFlag && !view.starts_with(kCheckPrefix)) {
                continue;
            }
            if (file.has_value()) {
                return std::unexpected(Format("'{}': {} is given twice", view, kCheckFlag));
            }
            if (view.size() <= kCheckPrefix.size()) {
                return std::unexpected(Format("'{}' needs a file: {}<file>", view, kCheckPrefix));
            }
            file = String(view.substr(kCheckPrefix.size()));
        }
        return file;
    }

    std::expected<ModelVerdict, String> CheckModelFile(StringView path) {
        const auto bytes = ReadFileBytes(path);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        const auto model = ImportGlb({bytes->data(), bytes->size()});

        ModelVerdict verdict;
        JsonWriter writer(verdict.json);
        writer.BeginObject();
        writer.Member("ok", model.has_value());
        if (model) {
            WriteCounts(writer, *model);
        } else {
            writer.Member("error", StringView(model.error()));
            verdict.exitCode = kModelCheckExitRefused;
        }
        writer.EndObject();
        return verdict;
    }

    int RunModelCheckCommand(StringView path) {
        const auto verdict = CheckModelFile(path);
        if (!verdict) {
            std::fprintf(stderr, "%s\n", verdict.error().c_str());  //-NoStd: the loggers are not up, the message is the program's output
            return kModelCheckExitUsage;
        }
        std::fwrite(verdict->json.data(), 1, verdict->json.size(), stdout);  //-NoStd: the verdict is the program's output
        std::fputc('\n', stdout);
        std::fflush(stdout);
        return verdict->exitCode;
    }

}  // namespace BECore
