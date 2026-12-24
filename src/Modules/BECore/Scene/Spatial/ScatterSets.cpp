#include "ScatterSets.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto instances = "ScatterInstances"_intern;
        };

        constexpr uint32_t kMaxDensityMapSide = 4096;
        constexpr size_t kMaxDensityMapBytes = size_t{16} * 1024 * 1024;  // of the file

        std::expected<PixelBuffer, String> LoadDensityMap(IRenderer& renderer, PoolString path) {
            const Path realPath = CoreManager::GetFileSystem().ResolvePath(path.ToStringView());
            if (realPath.Empty()) {
                return std::unexpected(Format("the density map '{}' is not a file", path.ToStringView()));
            }
            const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(realPath, kMaxDensityMapBytes);
            if (!bytes) {
                return std::unexpected(Format("the density map '{}' cannot be read: {}", path.ToStringView(), bytes.error()));
            }
            std::expected<PixelBuffer, String> pixels = renderer.DecodeImage({bytes->data(), bytes->size()}, kMaxDensityMapSide);
            if (!pixels) {
                return std::unexpected(Format("the density map '{}' is not an image: {}", path.ToStringView(), pixels.error()));
            }
            return pixels;
        }

        bool HasModel(const ModelScatterComponent& component) {
            const Span<const IntrusivePtr<ModelResource>> resources = component.GetResources();
            return std::any_of(resources.begin(), resources.end(), [](const IntrusivePtr<ModelResource>& resource) { return static_cast<bool>(resource); });
        }

        String DescribeProblem(const ModelScatterComponent& component, StringView reason) {
            return Format("the scattered models of node '{}': {}", component.GetNode().GetName().ToStringView(), reason);
        }

    }  // namespace

    void ScatterSets::Add(const ModelScatterComponent& component) {
        _fields.emplace_back().component = &component;
    }

    void ScatterSets::Remove(const ModelScatterComponent& component) {
        _fields.erase(std::remove_if(_fields.begin(), _fields.end(), [&component](const Field& field) { return field.component == &component; }), _fields.end());
    }

    void ScatterSets::Fill(IRenderer& renderer, FindDevice findDevice, TakeModel takeModel, Report report, Vector<InstanceSet>& sets) {
        for (Field& field : _fields) {
            const ModelScatterComponent& component = *field.component;
            if (field.revision != 0 && field.revision != component.GetRevision()) {
                field.Clear();
            }
            for (const IntrusivePtr<ModelResource>& resource : field.resources) {
                takeModel(resource, false);
            }
            if (!SceneSpatialSystem::IsShown(component) || !HasModel(component)) {
                continue;
            }
            IGpuDevice* const device = findDevice();
            if (device == nullptr) {
                continue;
            }
            const Mat4 world = GetSpatialWorld(component.GetNode());
            if (field.revision == 0 || field.world != world) {
                Build(field, world, renderer, *device, takeModel, report);
            }
            for (const Primitive& primitive : field.primitives) {
                sets.push_back({.mesh = primitive.mesh,
                                .material = primitive.material,
                                .instances = primitive.buffer.Get(),
                                .groups = {primitive.groups.data(), primitive.groups.size()},
                                .density = component._density,
                                .shadowDistance = component._shadowDistance});
            }
        }
    }

    void ScatterSets::Build(Field& field, const Mat4& world, IRenderer& renderer, IGpuDevice& device, TakeModel takeModel, Report report) {
        const ModelScatterComponent& component = *field.component;
        // Marked as placed whatever comes of it, so that what failed is not tried at every frame
        field.Clear();
        field.revision = component.GetRevision();
        field.world = world;

        Optional<PixelBuffer> pixels;
        if (component._places.empty() && !component._densityMap.Empty()) {
            std::expected<PixelBuffer, String> loaded = LoadDensityMap(renderer, component._densityMap);
            if (!loaded) {
                report(DescribeProblem(component, loaded.error()));
                return;
            }
            pixels = std::move(*loaded);
        }
        ScatterDensityMap map;
        if (pixels) {
            map = {{pixels->rgba.data(), pixels->rgba.size()}, pixels->width, pixels->height};
        }
        Vector<float> weights;
        const std::expected<ScatterField, String> placed = PlaceScatter(component.MakeParams(weights), pixels ? &map : nullptr);
        if (!placed) {
            report(DescribeProblem(component, placed.error()));
            return;
        }

        const Span<const IntrusivePtr<ModelResource>> resources = component.GetResources();
        for (uint32_t model = 0; model < resources.size(); ++model) {
            const bool isPlaced = std::any_of(placed->groups.begin(), placed->groups.end(), [model](const ScatterGroup& group) { return group.model == model; });
            if (!resources[model] || !isPlaced) {
                continue;
            }
            // Listed when the renderer refused it too, so that the refusal is kept and it is not tried at every frame
            field.resources.push_back(resources[model]);
            if (const ModelRenderData* const data = takeModel(resources[model], true)) {
                BuildModel(field, device, *resources[model], *data, *placed, model, report);
            }
        }
    }

    void ScatterSets::BuildModel(Field& field, IGpuDevice& device, const ModelResource& resource, const ModelRenderData& data, const ScatterField& placed, uint32_t model, Report report) {
        // The model at rest, at level 0 and about its own origin
        const ModelData& source = resource.GetData();
        ModelPose pose;
        ResetToRest(source, pose);
        Vector<Mat4> nodes;
        ComputeWorldMatrices(source, pose, nodes);
        Vector<Vector<Mat4>> palettes(source.skins.size());
        for (size_t i = 0; i < source.skins.size(); ++i) {
            ComputeSkinPalette(source.skins[i], {nodes.data(), nodes.size()}, palettes[i]);
        }
        Vector<MeshInstance> parts;
        data.AppendInstances(source, {nodes.data(), nodes.size()}, {palettes.data(), palettes.size()}, Mat4::Identity(), parts);

        const ModelScatterComponent& component = *field.component;
        const float bend = component._bend > 0.0f ? std::min(component._bend, 1.0f) : 0.0f;
        // Of the whole model above its origin, so that the parts of a copy bend as one plant
        float height = 0.0f;
        for (const MeshInstance& part : parts) {
            if (part.mesh->JointCount() != 0) {
                continue;
            }
            if (const Optional<Aabb> bounds = WorldBounds(part)) {
                height = std::max(height, bounds->max.y);
            }
        }

        Vector<InstanceData> instances;
        for (const MeshInstance& part : parts) {
            if (part.mesh->JointCount() != 0) {
                if (std::find(_warnedSkinned.begin(), _warnedSkinned.end(), resource.GetPath()) == _warnedSkinned.end()) {
                    _warnedSkinned.push_back(resource.GetPath());
                    LOG_WARNING("The skinned parts of the model '{}' are left out where it is scattered: a copy has no pose", resource.GetPath().ToStringView());
                }
                continue;
            }
            const Optional<Aabb> bounds = LocalBounds(part);
            if (!bounds) {
                continue;
            }
            Material material = part.material;
            if (component._translucency > 0.0f && (material.doubleSided || material.alphaCutoff > 0.0f)) {
                material.translucency = std::max(material.translucency, component._translucency);
            }
            Primitive primitive{.mesh = part.mesh, .material = material};
            instances.clear();
            for (const ScatterGroup& group : placed.groups) {
                if (group.model != model) {
                    continue;
                }
                InstanceGroup made{.first = static_cast<uint32_t>(instances.size()), .count = group.count, .phase = group.phase};
                for (uint32_t i = group.first; i < group.first + group.count; ++i) {
                    const Mat4 plant = field.world * placed.instances[i].ToMatrix();
                    MeshInstance copy = part;
                    copy.material = material;
                    copy.model = plant * part.model;
                    InstanceData data = InstanceBatches::MakeData(copy);
                    const Aabb box = TransformBounds(copy.model, *bounds);
                    const float plantHeight = height * plant.TransformDirection({0.0f, 1.0f, 0.0f}).Length();
                    if (bend > 0.0f && plantHeight > 0.0f) {
                        const float perMetre = bend / plantHeight;
                        const Vec3 root = plant.TransformPoint({});
                        InstanceBatches::Bend(data, perMetre, root, placed.instances[i].phase);
                        // By the box in the world, which a tilted node raises above the height of an upright plant
                        const float above = std::max(0.0f, box.max.y - root.y);
                        made.sway = std::max(made.sway, perMetre * above * above);
                    }
                    instances.push_back(data);
                    if (i == group.first) {
                        made.bounds = box;
                    } else {
                        made.bounds.Extend(box);
                    }
                }
                primitive.groups.push_back(made);
            }
            const Span<const std::byte> bytes{reinterpret_cast<const std::byte*>(instances.data()), instances.size() * sizeof(InstanceData)};
            primitive.buffer = device.CreateBuffer({.usage = BufferUsage::Vertex, .size = static_cast<uint32_t>(bytes.size()), .debugName = Names::instances}, bytes);
            if (!primitive.buffer) {
                report(Format("the renderer made no instance buffer for the model '{}'", resource.GetPath().ToStringView()));
                continue;
            }
            field.primitives.push_back(std::move(primitive));
        }
    }

    bool ScatterSets::ShowsDrawable() const {
        return std::any_of(_fields.begin(), _fields.end(), [](const Field& field) { return HasModel(*field.component) && SceneSpatialSystem::IsShown(*field.component); });
    }

    void ScatterSets::OnModelReloaded(PoolString path) {
        for (const Field& field : _fields) {
            const Vector<ScatterModel>& models = field.component->_models;
            if (std::any_of(models.begin(), models.end(), [path](const ScatterModel& entry) { return entry.model == path; })) {
                // It registered itself, so it is not a const object
                const_cast<ModelScatterComponent*>(field.component)->Rebuild();
            }
        }
    }

    void ScatterSets::Release() {
        for (Field& field : _fields) {
            field.Clear();
        }
        _warnedSkinned.clear();
    }

}  // namespace BECore
