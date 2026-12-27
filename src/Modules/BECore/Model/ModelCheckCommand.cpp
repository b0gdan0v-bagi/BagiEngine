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
            WriteModelLevels(writer, {report.levels.data(), report.levels.size()});
            writer.Key("warnings");
            writer.BeginArray();
            for (const String& warning : report.warnings) {
                writer.Value(StringView(warning));
            }
            writer.EndArray();
        }

    }  // namespace

    void WriteModelLevels(JsonWriter& writer, Span<const ModelLevel> levels) {
        writer.Key("levels");
        writer.BeginArray();
        for (const ModelLevel& level : levels) {
            writer.BeginObject();
            writer.Member("triangles", level.triangles);
            writer.Member("screenSize", level.screenSize);
            writer.EndObject();
        }
        writer.EndArray();
    }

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

    Vector<ModelLevel> CountModelLevels(const ModelData& model) {
        // Per mesh first: any number of nodes may share one with any number of primitives
        Vector<size_t> triangles(model.meshes.size(), 0);
        for (size_t i = 0; i < model.meshes.size(); ++i) {
            for (const ModelPrimitive& primitive : model.meshes[i].primitives) {
                triangles[i] += primitive.mesh.indices.size() / 3;
            }
        }

        const ModelLod* deepest = nullptr;
        for (const ModelLod& lod : model.lods) {
            if (!deepest || lod.levels.size() > deepest->levels.size()) {
                deepest = &lod;
            }
        }
        Vector<ModelLevel> result(deepest ? deepest->levels.size() + 1 : 1);
        for (size_t level = 0; level < result.size(); ++level) {
            result[level].screenSize = deepest ? deepest->screenSizes[level] : 0.0f;
        }

        // A node draws its last level at every level past it, so each node is walked over its own levels and what it draws past them is
        // summed once: one deep node beside many shallow ones stays linear
        Vector<size_t> past(result.size() + 1, 0);
        for (const ModelNode& node : model.nodes) {
            if (node.isLowerLevel || !node.mesh) {
                continue;
            }
            const ModelLod* lod = node.lod ? &model.lods[*node.lod] : nullptr;
            const size_t own = lod ? lod->levels.size() : 0;
            size_t last = 0;
            for (size_t level = 0; level <= own; ++level) {
                const Optional<uint32_t> mesh = level == 0 ? node.mesh : model.nodes[lod->levels[level - 1]].mesh;
                last = mesh ? triangles[*mesh] : 0;
                result[level].triangles += last;
            }
            past[own + 1] += last;
        }
        size_t carried = 0;
        for (size_t level = 0; level < result.size(); ++level) {
            carried += past[level];
            result[level].triangles += carried;
        }
        return result;
    }

    std::expected<ModelReport, String> InspectModel(Span<const uint8_t> bytes) {
        auto model = ImportGlb(bytes);
        if (!model) {
            return std::unexpected(std::move(model.error()));
        }
        return ModelReport{CountModel(*model), CountModelLevels(*model), std::move(model->warnings)};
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
