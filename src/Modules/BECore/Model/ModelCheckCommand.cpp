#include "ModelCheckCommand.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Model/GltfImport.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr StringView kCheckPrefix = "--check-model=";
        constexpr StringView kCheckFlag = "--check-model";

        void WriteCounts(JsonWriter& writer, const ModelReport& report) {
            const ModelCounts& counts = report.counts;
            writer.Member("meshes", counts.meshes);
            writer.Member("vertices", counts.vertices);
            writer.Member("triangles", counts.triangles);
            writer.Member("materials", counts.materials);
            writer.Member("images", counts.images);
            writer.Member("skins", counts.skins);
            writer.Member("joints", counts.joints);
            writer.Member("clips", counts.clips);
            writer.Member("collisionParts", counts.collisionParts);
            writer.Key("warnings");
            writer.BeginArray();
            for (const String& warning : report.warnings) {
                writer.Value(StringView(warning));
            }
            writer.EndArray();
        }

    }  // namespace

    ModelCounts CountModel(const ModelData& model) {
        ModelCounts counts;
        Vector<uint8_t> drawn(model.meshes.size(), 0);
        Vector<uint8_t> collides(model.meshes.size(), 0);
        for (const ModelNode& node : model.nodes) {
            if (node.mesh) {
                drawn[*node.mesh] = 1;
            }
            if (node.collision) {
                collides[*node.collision] = 1;
                ++counts.collisionParts;
            }
        }
        size_t indices = 0;
        for (size_t i = 0; i < model.meshes.size(); ++i) {
            if (collides[i] != 0 && drawn[i] == 0) {
                continue;
            }
            for (const ModelPrimitive& primitive : model.meshes[i].primitives) {
                counts.vertices += primitive.mesh.vertices.size();
                indices += primitive.mesh.indices.size();
            }
        }
        for (const ModelSkin& skin : model.skins) {
            counts.joints = eastl::max(counts.joints, skin.joints.size());
        }
        counts.meshes = model.meshes.size();
        counts.triangles = indices / 3;
        counts.materials = model.materials.size();
        counts.images = model.images.size();
        counts.skins = model.skins.size();
        counts.clips = model.clips.size();
        return counts;
    }

    std::expected<ModelReport, String> InspectModel(Span<const uint8_t> bytes) {
        auto model = ImportGlb(bytes);
        if (!model) {
            return std::unexpected(std::move(model.error()));
        }
        return ModelReport{CountModel(*model), std::move(model->warnings)};
    }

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
        const auto report = InspectModel({bytes->data(), bytes->size()});

        ModelVerdict verdict;
        JsonWriter writer(verdict.json);
        writer.BeginObject();
        writer.Member("ok", report.has_value());
        if (report) {
            WriteCounts(writer, *report);
        } else {
            writer.Member("error", StringView(report.error()));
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
