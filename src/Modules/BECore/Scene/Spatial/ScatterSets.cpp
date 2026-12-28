#include "ScatterSets.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelImpostor.h>
#include <BECore/Model/ModelPose.h>
#include <BECore/Renderer/Gpu/GpuBytes.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/FrameCostSources.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Scene/Spatial/SpatialWorld.h>

namespace BECore {

    namespace {

        struct Names {
            static constexpr auto instances = "ScatterInstances"_intern;
            static constexpr auto card = "ScatterFlatPicture"_intern;
        };

        constexpr uint32_t kMaxDensityMapSide = 4096;
        constexpr size_t kMaxDensityMapBytes = size_t{16} * 1024 * 1024;  // of the file

        std::expected<PixelBuffer, String> LoadDensityMap(IRenderer& renderer, PoolString path) {
            const Path realPath = CoreManager::GetFileSystem().ResolveContentPath(path.ToStringView());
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

        /// The base colour images of @p model at their indices, within the limits ModelRenderData has for the images of a model. One that does
        /// not decode is empty, and ModelRenderData::Create() has said so
        Vector<PixelBuffer> DecodeBaseColors(IRenderer& renderer, const ModelData& model) {
            Vector<PixelBuffer> images(model.images.size());
            Vector<uint8_t> isBaseColor(model.images.size());
            for (const ModelMaterial& material : model.materials) {
                if (material.baseColorImage) {
                    isBaseColor[*material.baseColorImage] = 1;
                }
            }
            uint64_t texelsLeft = kMaxModelTexels;
            for (size_t i = 0; i < model.images.size(); ++i) {
                if (isBaseColor[i] == 0) {
                    continue;
                }
                const Vector<uint8_t>& encoded = model.images[i].bytes;
                std::expected<PixelBuffer, String> pixels = renderer.DecodeImage({encoded.data(), encoded.size()}, kMaxModelImageSide);
                if (!pixels) {
                    continue;
                }
                const uint64_t texels = uint64_t{pixels->width} * pixels->height;
                if (texels > texelsLeft) {
                    break;
                }
                texelsLeft -= texels;
                images[i] = std::move(*pixels);
            }
            return images;
        }

        bool HasModel(const ModelScatterComponent& component) {
            const Span<const IntrusivePtr<ModelResource>> resources = component.GetResources();
            return std::any_of(resources.begin(), resources.end(), [](const IntrusivePtr<ModelResource>& resource) { return static_cast<bool>(resource); });
        }

        String DescribeProblem(const ModelScatterComponent& component, StringView reason) {
            return Format("the scattered models of node '{}': {}", component.GetNode().GetName().ToStringView(), reason);
        }

        /// The copies of @p component about its node, from its density map when it has one; empty when they cannot be placed, which is reported
        Optional<ScatterField> Place(const ModelScatterComponent& component, IRenderer& renderer, FunctionRef<void(const String& reason)> report) {
            Optional<PixelBuffer> pixels;
            if (component._places.empty() && !component._densityMap.Empty()) {
                std::expected<PixelBuffer, String> loaded = LoadDensityMap(renderer, component._densityMap);
                if (!loaded) {
                    report(DescribeProblem(component, loaded.error()));
                    return std::nullopt;
                }
                pixels = std::move(*loaded);
            }
            ScatterDensityMap map;
            if (pixels) {
                map = {{pixels->rgba.data(), pixels->rgba.size()}, pixels->width, pixels->height};
            }
            Vector<float> weights;
            std::expected<ScatterField, String> placed = PlaceScatter(component.MakeParams(weights), pixels ? &map : nullptr);
            if (!placed) {
                report(DescribeProblem(component, placed.error()));
                return std::nullopt;
            }
            return std::move(*placed);
        }

    }  // namespace

    void ScatterSets::Add(const ModelScatterComponent& component) {
        _fields.emplace_back().component = &component;
    }

    void ScatterSets::Remove(const ModelScatterComponent& component) {
        _fields.erase(std::remove_if(_fields.begin(), _fields.end(), [&component](const Field& field) { return field.component == &component; }), _fields.end());
    }

    void ScatterSets::Fill(IRenderer& renderer, FindDevice findDevice, TakeModel takeModel, Report report, Vector<InstanceSet>& sets, FrameCosts* costs, uint32_t levelSkip) {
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
            const float flatSize = component._flatSize > 0.0f ? std::min(component._flatSize, 1.0f) : 0.0f;
            for (const Primitive& primitive : field.primitives) {
                LodFade fade = primitive.fade;
                if (primitive.kind != ScatterSetKind::Picture) {
                    if (primitive.level < levelSkip && !primitive.isLastLevel) {
                        continue;
                    }
                    // The first level kept takes the sizes of the skipped ones
                    if (primitive.previousLevel < levelSkip) {
                        fade.nearScreenSize = 0.0f;
                    }
                }
                if (primitive.kind == ScatterSetKind::Picture) {
                    if (flatSize == 0.0f) {
                        continue;
                    }
                    fade.nearScreenSize = flatSize;
                } else if (primitive.kind == ScatterSetKind::LevelOverPicture) {
                    fade.farScreenSize = std::max(fade.farScreenSize, flatSize);
                    // A level wholly below the flat size has no size left
                    if (fade.nearScreenSize > 0.0f && !(fade.farScreenSize < fade.nearScreenSize)) {
                        continue;
                    }
                }
                fade.drawDistance = component._drawDistance;
                const bool isBounded = fade.nearScreenSize > 0.0f || fade.farScreenSize > 0.0f || fade.drawDistance > 0.0f;
                if (costs != nullptr) {
                    FrameCostSource source = MakeFrameCostSource(FrameCostKind::Scatter, component);
                    source.model = primitive.model;
                    source.levels = primitive.levels;
                    costs->NameSet(sets.size(), costs->FindOrAddSource(&component, std::move(source)));
                }
                sets.push_back({.mesh = primitive.mesh,
                                .material = primitive.material,
                                .instances = primitive.buffer.Get(),
                                .groups = {primitive.groups.data(), primitive.groups.size()},
                                .density = component._density,
                                .shadowDistance = component._shadowDistance,
                                .fade = isBounded ? Optional<LodFade>(fade) : std::nullopt,
                                .receiveDecals = component._receiveDecals,
                                .thinByQuality = component._thinByQuality});
            }
        }
        DropUnusedPictures(renderer);
    }

    void ScatterSets::Build(Field& field, const Mat4& world, IRenderer& renderer, IGpuDevice& device, TakeModel takeModel, Report report) {
        const ModelScatterComponent& component = *field.component;
        // Marked as placed whatever comes of it, so that what failed is not tried at every frame
        field.Clear();
        field.revision = component.GetRevision();
        field.world = world;

        if (!field.placement || field.placementRevision != component.GetRevision()) {
            field.placement = Place(component, renderer, report);
            field.placementRevision = component.GetRevision();
            if (!field.placement) {
                return;
            }
        }
        const ScatterField& placed = *field.placement;

        const Span<const IntrusivePtr<ModelResource>> resources = component.GetResources();
        for (uint32_t model = 0; model < resources.size(); ++model) {
            const bool isPlaced = std::any_of(placed.groups.begin(), placed.groups.end(), [model](const ScatterGroup& group) { return group.model == model; });
            if (!resources[model] || !isPlaced) {
                continue;
            }
            // Listed when the renderer refused it too, so that the refusal is kept and it is not tried at every frame
            field.resources.push_back(resources[model]);
            if (const ModelRenderData* const data = takeModel(resources[model], true)) {
                const FlatPicture picture = component._flatSize > 0.0f ? FindOrMakePicture(renderer, device, resources[model]) : FlatPicture{};
                BuildModel(field, device, *resources[model], *data, picture, placed, model, report);
            }
        }
        const Scene* const scene = component.GetNode().TryGetScene();
        if (scene == nullptr || !scene->AsksForOriginShift()) {
            field.placement.reset();
        }
    }

    ScatterSets::FlatPicture ScatterSets::FindOrMakePicture(IRenderer& renderer, IGpuDevice& device, const IntrusivePtr<ModelResource>& resource) {
        const auto found = std::find_if(_pictures.begin(), _pictures.end(), [&resource](const FlatPicture& picture) { return picture.resource.Get() == resource.Get(); });
        if (found != _pictures.end()) {
            return *found;
        }
        FlatPicture picture{.resource = resource};
        const ModelData& source = resource->GetData();
        const Vector<PixelBuffer> images = DecodeBaseColors(renderer, source);
        const std::expected<ModelImpostor, String> baked = BakeModelImpostor(source, {images.data(), images.size()});
        if (baked) {
            picture.texture = renderer.CreateTexture(baked->picture.rgba.data(), baked->picture.width, baked->picture.height);
            if (picture.texture) {
                picture.card = Mesh::Create(device, baked->card, Names::card);
            }
        }
        if (!picture.card) {
            picture.texture = {};
            LOG_WARNING("The model '{}' has no flat picture where it is scattered: {}", resource->GetPath().ToStringView(),
                        baked ? StringView("the renderer did not make it") : StringView(baked.error()));
        }
        _pictures.push_back(picture);
        return picture;
    }

    void ScatterSets::DropUnusedPictures(IRenderer& renderer) {
        const auto isUnused = [this](const FlatPicture& picture) {
            return std::none_of(_fields.begin(), _fields.end(), [&picture](const Field& field) {
                return std::any_of(field.resources.begin(), field.resources.end(), [&picture](const IntrusivePtr<ModelResource>& resource) { return resource.Get() == picture.resource.Get(); });
            });
        };
        if (std::none_of(_pictures.begin(), _pictures.end(), isUnused)) {
            return;
        }
        renderer.WaitIdle();  // a frame in flight may still sample them
        _pictures.erase(std::remove_if(_pictures.begin(), _pictures.end(), isUnused), _pictures.end());
    }

    void ScatterSets::BuildModel(Field& field, IGpuDevice& device, const ModelResource& resource, const ModelRenderData& data, const FlatPicture& picture, const ScatterField& placed, uint32_t model,
                                 Report report) {
        // The model at rest about its own origin, at every level
        const ModelData& source = resource.GetData();
        if (std::find(_warnedHeavy.begin(), _warnedHeavy.end(), resource.GetPath()) == _warnedHeavy.end()) {
            if (const Optional<String> heavy = DescribeHeavyScatterModel(resource)) {
                _warnedHeavy.push_back(resource.GetPath());
                LOG_WARNING("{}", *heavy);
            }
        }
        ModelPose pose;
        ResetToRest(source, pose);
        Vector<Mat4> nodes;
        ComputeWorldMatrices(source, pose, nodes);
        Vector<Vector<Mat4>> palettes(source.skins.size());
        for (size_t i = 0; i < source.skins.size(); ++i) {
            ComputeSkinPalette(source.skins[i], {nodes.data(), nodes.size()}, palettes[i]);
        }
        const bool hasPicture = static_cast<bool>(picture.card);
        Vector<ModelLevelPart> parts;
        data.AppendLevels(source, {nodes.data(), nodes.size()}, {palettes.data(), palettes.size()}, Mat4::Identity(), parts, hasPicture);

        const ModelScatterComponent& component = *field.component;
        const float bend = component._bend > 0.0f ? std::min(component._bend, 1.0f) : 0.0f;
        // One height and one sphere, those of what a copy shows at level 0: all that it is made of bends as one plant and changes its level at one
        // distance
        float height = 0.0f;
        Optional<Aabb> around;
        bool hasLeaves = false;
        for (ModelLevelPart& part : parts) {
            const bool isDrawn = part.level == 0 && part.instance.mesh->JointCount() == 0;
            const Optional<Aabb> bounds = isDrawn ? WorldBounds(part.instance) : std::nullopt;
            if (bounds) {
                if (around) {
                    around->Extend(*bounds);
                } else {
                    around = bounds;
                }
                height = std::max(height, bounds->max.y);
            }
            Material& material = part.instance.material;
            if (material.doubleSided || material.alphaCutoff > 0.0f) {
                hasLeaves = hasLeaves || isDrawn;
                if (component._translucency > 0.0f) {
                    material.translucency = std::max(material.translucency, component._translucency);
                }
            }
        }
        const float radius = around ? (around->max - around->min).Length() * 0.5f : 0.0f;
        if (hasPicture) {
            // In the space of the model, so placed by the copy alone. The last of the parts
            const Material material{.texture = picture.texture, .alphaCutoff = kImpostorCutoff, .translucency = hasLeaves ? std::max(component._translucency, 0.0f) : 0.0f};
            parts.push_back({.instance = {picture.card.Get(), material, Mat4::Identity()}});
        }

        Vector<InstanceData> instances;
        for (const ModelLevelPart& levelPart : parts) {
            const MeshInstance& part = levelPart.instance;
            const bool isPicture = hasPicture && &levelPart == &parts.back();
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
            const ScatterSetKind kind = isPicture ? ScatterSetKind::Picture : (hasPicture ? ScatterSetKind::LevelOverPicture : ScatterSetKind::Level);
            Primitive primitive{.mesh = part.mesh,
                                .material = part.material,
                                .model = resource.GetPath(),
                                .levels = CountLodLevels(source),
                                .fade = {.radius = radius, .nearScreenSize = levelPart.nearScreenSize, .farScreenSize = levelPart.farScreenSize},
                                .level = levelPart.level,
                                .previousLevel = levelPart.previousLevel,
                                .isLastLevel = levelPart.isLastLevel,
                                .kind = kind};
            instances.clear();
            // The material is the same for every copy, so only the matrix is written per copy
            const InstanceData partData = InstanceBatches::MakeData(part);
            for (const ScatterGroup& group : placed.groups) {
                if (group.model != model) {
                    continue;
                }
                InstanceGroup made{.first = static_cast<uint32_t>(instances.size()), .count = group.count, .phase = group.phase};
                for (uint32_t i = group.first; i < group.first + group.count; ++i) {
                    const Mat4 plant = field.world * placed.instances[i].ToMatrix();
                    const Vec3 root = plant.TransformPoint({});
                    const float size = plant.TransformDirection({0.0f, 1.0f, 0.0f}).Length();
                    InstanceData data = partData;
                    data.model = plant * part.model;
                    // Written whether the set fades or not: a draw distance may be set at any frame
                    InstanceBatches::Fade(data, root, size);
                    const Aabb box = TransformBounds(data.model, *bounds);
                    const float plantHeight = height * size;
                    if (bend > 0.0f && plantHeight > 0.0f) {
                        const float perMetre = bend / plantHeight;
                        InstanceBatches::Bend(data, perMetre, root, placed.instances[i].phase);
                        // By the box in the world, which a tilted node raises above the height of an upright plant
                        const float above = std::max(0.0f, box.max.y - root.y);
                        made.sway = std::max(made.sway, perMetre * above * above);
                    }
                    instances.push_back(data);
                    if (i == group.first) {
                        made.bounds = box;
                        made.minSize = size;
                        made.maxSize = size;
                    } else {
                        made.bounds.Extend(box);
                        made.minSize = std::min(made.minSize, size);
                        made.maxSize = std::max(made.maxSize, size);
                    }
                    made.bounds.Extend(root);
                }
                primitive.groups.push_back(made);
            }
            const Span<const std::byte> bytes = AsByteSpan(Span<const InstanceData>{instances.data(), instances.size()});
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
        _pictures.clear();
        _warnedSkinned.clear();
        _warnedHeavy.clear();
    }

}  // namespace BECore
