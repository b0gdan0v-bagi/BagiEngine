#include "ArtGenModelAccept.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenAcceptFrame.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Model3D/ArtGenNotices.h>

namespace BECore {

    namespace {

        void WriteAccepted(JsonWriter& writer, const Path& source, const ArtGenModelWritten& written) {
            writer.BeginObject();
            writer.Member("clips", written.counts.clips);
            writer.Member("collisionParts", written.counts.collisionParts);
            writer.Member("images", written.counts.images);
            writer.Member("joints", written.counts.joints);
            writer.Member("materials", written.counts.materials);
            writer.Member("meshes", written.counts.meshes);
            writer.Member("model", written.modelPath);
            writer.Member("skins", written.counts.skins);
            writer.Member("source", source.View());
            writer.Member("triangles", written.levelZeroTriangles);
            writer.Member("vertices", written.counts.vertices);
            writer.EndObject();
        }

        std::expected<Optional<ArtGenAttribution>, String> AttributionOf(const JsonMemberMap& record) {
            const String* const text = record.Find("attribution");
            if (text == nullptr) {
                return Optional<ArtGenAttribution>();
            }
            JsonTape tape;
            if (!tape.Parse(StringView(*text))) {
                return std::unexpected(String("'attribution' cannot be read"));
            }
            auto attribution = ReadArtGenAttribution(JsonView(tape, 0));
            if (!attribution) {
                return std::unexpected(attribution.error());
            }
            return Optional<ArtGenAttribution>(std::move(*attribution));
        }

        /// Writes the notices file only when the edit changes it; a file that is there and cannot be read is never written over
        std::expected<void, String> UpdateNotices(const Path& file, StringView path, const Optional<ArtGenAttribution>& attribution) {
            String text;
            if (const auto info = GetFileInfo(file)) {
                auto read = ReadTextFile(file);
                if (!read) {
                    return std::unexpected(Format("cannot read '{}': {}", file.View(), read.error()));
                }
                text = String(read->data(), read->size());
            }
            const String edited = EditArtGenNotices(StringView(text), path, attribution);
            if (edited == text) {
                return {};
            }
            if (const auto result = WriteFileAtomically(file, StringView(edited)); !result) {
                return std::unexpected(Format("cannot write '{}': {}", file.View(), result.error()));
            }
            return {};
        }

        void SetCounts(ArtGenAcceptAnswer& reply, const ModelCounts& counts) {
            reply.meshes = static_cast<uint32_t>(counts.meshes);
            reply.vertices = static_cast<uint32_t>(counts.vertices);
            reply.materials = static_cast<uint32_t>(counts.materials);
            reply.images = static_cast<uint32_t>(counts.images);
            reply.skins = static_cast<uint32_t>(counts.skins);
            reply.joints = static_cast<uint32_t>(counts.joints);
            reply.clips = static_cast<uint32_t>(counts.clips);
            reply.collisionParts = static_cast<uint32_t>(counts.collisionParts);
        }

    }  // namespace

    std::expected<ArtGenModelWritten, String> WriteModelIntoAssets(const Path& sourceFile, const Path& provenance, const Path& assetsDir, StringView name) {
        if (!IsValidSpriteName(name)) {
            return std::unexpected(Format("'{}' is not a model name ({})", name, kSpriteNameRule));
        }
        auto bytes = ReadFileBytes(sourceFile);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        const auto model = ImportGlb({bytes->data(), bytes->size()});
        if (!model) {
            return std::unexpected(Format("'{}': {}", sourceFile.View(), model.error()));
        }

        // A record that does not read may be the only place the licence of the file is in, so no error here reads as "no attribution"
        auto record = LoadArtGenProvenance(provenance);
        if (!record) {
            return std::unexpected(record.error());
        }
        const auto attribution = AttributionOf(*record);
        if (!attribution) {
            return std::unexpected(attribution.error());
        }

        ArtGenModelWritten written;
        written.modelPath = ArtGenGameFile(name, kKindModel);
        written.modelFile = assetsDir / kArtGenAssetsFolder / Format("{}{}", name, kArtGenModelExtension);
        written.provenanceFile = ProvenanceFileOf(written.modelFile);
        written.counts = CountModel(*model);
        written.levelZeroTriangles = CountModelLevels(*model).front().triangles;
        if (auto spelled = CheckFileCase(written.modelFile, written.provenanceFile); !spelled) {
            return std::unexpected(spelled.error());
        }

        const Path folder = written.modelFile.Parent();
        if (const auto made = CreateDirectories(folder); !made) {
            return std::unexpected(Format("cannot create '{}': {}", folder.View(), made.error()));
        }
        // A row is written before the file it is for and taken out after the file that needs none, so a failure between the two never
        // leaves a file in the game without the row its licence asks for
        const Path notices = assetsDir.Parent() / kArtGenNoticesFile;
        const bool rowNeeded = *attribution && (*attribution)->NeedsRow();
        if (rowNeeded) {
            if (const auto updated = UpdateNotices(notices, StringView(written.modelPath), *attribution); !updated) {
                return std::unexpected(updated.error());
            }
        }
        if (const auto result = WriteFileAtomically(written.modelFile, Span<const uint8_t>(bytes->data(), bytes->size())); !result) {
            return std::unexpected(Format("cannot write '{}': {}", written.modelFile.View(), result.error()));
        }
        if (!rowNeeded) {
            if (const auto updated = UpdateNotices(notices, StringView(written.modelPath), *attribution); !updated) {
                return std::unexpected(updated.error());
            }
        }

        record->SetWith("accepted", [&](JsonWriter& writer) { WriteAccepted(writer, sourceFile, written); });
        if (auto result = WriteArtGenProvenance(written.provenanceFile, *record); !result) {
            return std::unexpected(result.error());
        }
        if (auto result = RemoveLegacyProvenance(written.modelFile); !result) {
            return std::unexpected(result.error());
        }
        return written;
    }

    uint32_t ReloadModelsUsing(SceneNode& root, PoolString model) {
        return ReloadComponentsUnder<ModelRendererComponent>(root, [model](ModelRendererComponent& renderer) {
            if (renderer._model != model) {
                return false;
            }
            renderer.ReloadModel();
            return true;
        });
    }

    std::expected<ArtGenAcceptAnswer, ControlError> AcceptModelForControl(const ArtGenVariant& variant, StringView name, SceneNode* node) {
        const ArtGenPlayer<ModelRendererComponent> player{"ModelRendererComponent", &ModelRendererComponent::_model, &ModelRendererComponent::ReloadModel, &ReloadModelsUsing,
                                                          &ArtGenAcceptAnswer::reloadedModels};
        return AcceptForPlayer<ModelRendererComponent>(player, node, [&](const Path& assetsDir, ArtGenAcceptAnswer& reply) -> std::expected<ArtGenAcceptedFile, String> {
            auto written = WriteModelIntoAssets(Path(variant.path), Path(variant.provenancePath), assetsDir, name);
            if (!written) {
                return std::unexpected(std::move(written.error()));
            }
            reply.model = written->modelPath;
            reply.file = String(written->modelFile.View());
            SetCounts(reply, written->counts);
            reply.triangles = static_cast<uint32_t>(written->levelZeroTriangles);
            return ArtGenAcceptedFile{written->modelPath, written->modelFile};
        });
    }

}  // namespace BECore
