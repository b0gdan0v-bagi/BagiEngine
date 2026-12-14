#include "ArtGenModelAccept.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>

namespace BECore {

    namespace {

        void ReloadModelsUnder(SceneNode& node, PoolString model, uint32_t& count) {
            if (auto renderer = node.GetComponent<ModelRendererComponent>()) {
                if (renderer->_model == model) {
                    renderer->ReloadModel();
                    ++count;
                }
            }
            for (const auto& child : node.GetChildren()) {
                ReloadModelsUnder(*child, model, count);
            }
        }

        void WriteAccepted(JsonWriter& writer, const Path& source, const ArtGenModelWritten& written) {
            writer.BeginObject();
            writer.Member("clips", written.counts.clips);
            writer.Member("images", written.counts.images);
            writer.Member("joints", written.counts.joints);
            writer.Member("materials", written.counts.materials);
            writer.Member("meshes", written.counts.meshes);
            writer.Member("model", written.modelPath);
            writer.Member("skins", written.counts.skins);
            writer.Member("source", source.View());
            writer.Member("triangles", written.counts.triangles);
            writer.Member("vertices", written.counts.vertices);
            writer.EndObject();
        }

        void SetCounts(ArtGenAcceptAnswer& reply, const ModelCounts& counts) {
            reply.meshes = static_cast<uint32_t>(counts.meshes);
            reply.vertices = static_cast<uint32_t>(counts.vertices);
            reply.triangles = static_cast<uint32_t>(counts.triangles);
            reply.materials = static_cast<uint32_t>(counts.materials);
            reply.images = static_cast<uint32_t>(counts.images);
            reply.skins = static_cast<uint32_t>(counts.skins);
            reply.joints = static_cast<uint32_t>(counts.joints);
            reply.clips = static_cast<uint32_t>(counts.clips);
        }

    }  // namespace

    std::expected<ArtGenModelWritten, String> WriteModelIntoAssets(const Path& sourceFile, const Path& provenance, const Path& assetsDir, StringView name) {
        if (!IsValidSpriteName(name)) {
            return std::unexpected(Format("'{}' is not a model name (1 to {} of A-Z a-z 0-9 _ -)", name, kMaxSpriteNameLength));
        }
        auto bytes = ReadFileBytes(sourceFile);
        if (!bytes) {
            return std::unexpected(bytes.error());
        }
        const auto model = ImportGlb({bytes->data(), bytes->size()});
        if (!model) {
            return std::unexpected(Format("'{}': {}", sourceFile.View(), model.error()));
        }

        ArtGenModelWritten written;
        written.modelPath = ArtGenGameFile(name, kKindModel);
        written.modelFile = assetsDir / kArtGenAssetsFolder / Format("{}.glb", name);
        written.provenanceFile = ProvenanceFileOf(written.modelFile);
        written.counts = CountModel(*model);

        const Path folder = written.modelFile.Parent();
        if (const auto made = CreateDirectories(folder); !made) {
            return std::unexpected(Format("cannot create '{}': {}", folder.View(), made.error()));
        }
        if (const auto result = WriteFileAtomically(written.modelFile, Span<const uint8_t>(bytes->data(), bytes->size())); !result) {
            return std::unexpected(Format("cannot write '{}': {}", written.modelFile.View(), result.error()));
        }

        JsonMemberMap record = ReadArtGenProvenance(provenance);
        record.SetWith("accepted", [&](JsonWriter& writer) { WriteAccepted(writer, sourceFile, written); });
        if (auto result = WriteArtGenProvenance(written.provenanceFile, record); !result) {
            return std::unexpected(result.error());
        }
        return written;
    }

    uint32_t ReloadModelsUsing(SceneNode& root, PoolString model) {
        uint32_t count = 0;
        ReloadModelsUnder(root, model, count);
        return count;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> AcceptModelForControl(const ArtGenVariant& variant, StringView name, SceneNode* node) {
        auto fail = [](const String& message) { return std::unexpected(ControlError{String("artgen_accept_failed"), message}); };
        const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
        if (assetsDir.Empty()) {
            return fail(String("the game has no assets folder"));
        }
        if (node != nullptr && !node->GetComponent<ModelRendererComponent>()) {
            return fail(Format("'{}' has no ModelRendererComponent", node->GetName().ToStringView()));
        }
        auto written = WriteModelIntoAssets(Path(variant.path), Path(variant.provenancePath), assetsDir, name);
        if (!written) {
            return fail(written.error());
        }
        const PoolString model = PoolString::Intern(written->modelPath);
        CoreManager::GetResourceManager().Evict(written->modelPath);
        uint32_t reloaded = 0;
        if (Scene* scene = CoreManager::GetSceneManager().GetActiveScene()) {
            reloaded = ReloadModelsUsing(scene->GetRootNode(), model);
        }
        ArtGenAcceptAnswer reply;
        reply.model = written->modelPath;
        reply.file = String(written->modelFile.View());
        reply.reloadedModels = reloaded;
        SetCounts(reply, written->counts);
        if (node != nullptr) {
            auto renderer = node->GetComponent<ModelRendererComponent>();
            WriteArtGenStep(*renderer, "Use {} on {}"_format(model.CStr(), node->GetName().CStr()), [&renderer, model] {
                renderer->_model = model;
                renderer->ReloadModel();
            });
            reply.usedOn = String(node->GetName().ToStringView());
        }
        return reply;
    }

}  // namespace BECore
