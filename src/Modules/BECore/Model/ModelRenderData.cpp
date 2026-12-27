#include "ModelRenderData.h"

#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Render3D/LodFade.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>

namespace BECore {

    namespace {

        /// The parameters of the lit surface (MaterialPacking.h), and what the resources of a model are called in a log
        struct Names {
            static constexpr auto imported = "a material of a model"_intern;
            static constexpr auto tint = "tint"_intern;
            static constexpr auto normalScale = "normalScale"_intern;
            static constexpr auto alphaCutoff = "alphaCutoff"_intern;
            static constexpr auto metallicFactor = "metallicFactor"_intern;
            static constexpr auto roughnessFactor = "roughnessFactor"_intern;
            static constexpr auto emissiveFactor = "emissiveFactor"_intern;
            static constexpr auto occlusionStrength = "occlusionStrength"_intern;
        };

        constexpr uint8_t kOpaqueAlpha = 255;
        constexpr uint8_t kBlendedAlpha = 254;  // below opaque, so that the instance keeps its place in the list (Scene3D)
        constexpr size_t kBytesPerTexel = 4;
        constexpr size_t kAlphaByte = 3;
        constexpr uint32_t kMotionNodeShift = 12;  // the part of a motion id below it is the primitive and the level

        /// How the materials of a model read one of its images
        struct ImageUse {
            bool color = false;  ///< the base colour or the emission: sRGB, decoded to linear when sampled
            bool data = false;   ///< a normal, metallic-roughness or occlusion map: linear, whichever of them names the image
            bool alpha = false;  ///< some material that shows its colour reads its alpha too
        };

        struct ImageTextures {
            IntrusivePtr<ITexture> color;
            IntrusivePtr<ITexture> data;
        };

        /// Which forms of the primitives of one mesh the nodes of a model ask for
        struct MeshUse {
            bool withoutSkin = false;
            bool withSkin = false;
        };

        /// A mask that lets everything pass is an opaque material
        ModelAlphaMode AlphaModeOf(const ModelMaterial& material) {
            return material.alphaMode == ModelAlphaMode::Mask && !(material.alphaCutoff > 0.0f) ? ModelAlphaMode::Opaque : material.alphaMode;
        }

        Vector<ImageUse> FindImageUses(const ModelData& model) {
            Vector<ImageUse> uses(model.images.size());
            for (const ModelMaterial& material : model.materials) {
                if (material.baseColorImage) {
                    ImageUse& use = uses[*material.baseColorImage];
                    use.color = true;
                    use.alpha = use.alpha || AlphaModeOf(material) != ModelAlphaMode::Opaque;
                }
                for (const Optional<uint32_t>& image : {material.normalImage, material.metallicRoughnessImage, material.occlusionImage}) {
                    if (image) {
                        uses[*image].data = true;
                    }
                }
                if (material.emissiveImage) {
                    // Its alpha is never read, so an image that only emission shows is made opaque like any other
                    uses[*material.emissiveImage].color = true;
                }
            }
            return uses;
        }

        using DecodeCall = FunctionRef<std::expected<PixelBuffer, String>(Span<const uint8_t> encoded, uint32_t maxSide)>;

        /**
         * The pixels of @p images[index], @p texelsLeft being what the images before it left of kMaxModelTexels; of no size for one that
         * is not shown, with the reason added to @p warnings
         */
        PixelBuffer DecodeImageOf(Span<const ModelImage> images, size_t index, DecodeCall decode, uint64_t& texelsLeft, Vector<String>& warnings) {
            if (texelsLeft == 0) {
                warnings.push_back(Format("ModelRenderData: image {} of a model is not shown: the images before it used up the {} texels of a model", index, kMaxModelTexels));
                return {};
            }
            const Vector<uint8_t>& encoded = images[index].bytes;
            std::expected<PixelBuffer, String> pixels = decode({encoded.data(), encoded.size()}, kMaxModelImageSide);
            if (!pixels) {
                warnings.push_back(Format("ModelRenderData: image {} of a model is not shown: {}", index, pixels.error()));
                return {};
            }
            const uint64_t texels = uint64_t{pixels->width} * pixels->height;
            if (texels > texelsLeft) {
                warnings.push_back(Format("ModelRenderData: image {} of a model is not shown: {} x {} is past the {} texels of a model", index, pixels->width, pixels->height, kMaxModelTexels));
                // Nothing more is decoded: an image costs its full size before it can be seen not to fit
                texelsLeft = 0;
                return {};
            }
            texelsLeft -= texels;
            return std::move(*pixels);
        }

        void LogWarnings(const Vector<String>& warnings) {
            for (const String& warning : warnings) {
                LOG_WARNING("{}", warning);
            }
        }

        Vector<ImageTextures> MakeTextures(IRenderer& renderer, const ModelData& model, FunctionRef<PixelBuffer(size_t image)> pixelsOf) {
            const Vector<ImageUse> uses = FindImageUses(model);
            Vector<ImageTextures> textures(model.images.size());
            for (size_t i = 0; i < model.images.size(); ++i) {
                PixelBuffer pixels = pixelsOf(i);
                if (pixels.width == 0 || pixels.height == 0) {
                    continue;
                }

                ImageTextures& made = textures[i];
                if (uses[i].data) {
                    made.data = renderer.CreateDataTexture(pixels.rgba.data(), pixels.width, pixels.height);
                }
                if (uses[i].color) {
                    if (!uses[i].alpha) {
                        // Opaque by its materials, whatever the file holds: also before the mips, whose average weighs by alpha
                        for (size_t byte = kAlphaByte; byte < pixels.rgba.size(); byte += kBytesPerTexel) {
                            pixels.rgba[byte] = kOpaqueAlpha;
                        }
                    }
                    made.color = renderer.CreateTexture(pixels.rgba.data(), pixels.width, pixels.height);
                }
                if ((uses[i].color && !made.color) || (uses[i].data && !made.data)) {
                    LOG_WARNING("ModelRenderData: image {} of a model is not shown: the renderer made no texture of it", i);
                }
            }
            return textures;
        }

        /// The tint a surface of @p source has, as sRGB bytes
        Color TintOf(const ModelMaterial& source) {
            const Vec4& factor = source.baseColorFactor;
            Color tint{LinearToSrgb(factor.x), LinearToSrgb(factor.y), LinearToSrgb(factor.z), kOpaqueAlpha};
            const auto alpha = static_cast<uint8_t>(std::clamp(factor.w, 0.0f, 1.0f) * static_cast<float>(kOpaqueAlpha) + 0.5f);
            const ModelAlphaMode mode = AlphaModeOf(source);
            if (mode == ModelAlphaMode::Mask) {
                tint.a = alpha;
            } else if (mode == ModelAlphaMode::Blend) {
                tint.a = std::min(alpha, kBlendedAlpha);
            }
            return tint;
        }

        /// The material resource of @p source, with the textures of its images
        IntrusivePtr<MaterialResource> MakeMaterial(const ModelMaterial& source, const Vector<ImageTextures>& textures) {
            const auto unit = [](uint8_t value) { return static_cast<float>(value) / static_cast<float>(kOpaqueAlpha); };
            const Color tint = TintOf(source);
            const float cutoff = AlphaModeOf(source) == ModelAlphaMode::Mask ? source.alphaCutoff : 0.0f;
            const Vec3& emissive = source.emissiveFactor;

            MaterialAsset asset;
            asset.cull = source.doubleSided ? CullMode::None : CullMode::Back;
            // A see-through surface that wrote depth would cut whatever see-through is drawn after it and behind it (two puffs of smoke,
            // the far side of a glass) along a hard edge; without it the material keeps list order, after the opaque ones
            asset.depthWrite = AlphaModeOf(source) != ModelAlphaMode::Blend;
            const auto set = [&asset](PoolString name, float x, float y = 0.0f, float z = 0.0f, float w = 1.0f) {
                MaterialParameter& parameter = asset.parameters.emplace_back();
                parameter.name = name;
                parameter.x = x;
                parameter.y = y;
                parameter.z = z;
                parameter.w = w;
            };
            // A colour of a material is written as sRGB; a byte over 255 is packed and read back as that byte
            set(Names::tint, unit(tint.r), unit(tint.g), unit(tint.b), unit(tint.a));
            set(Names::normalScale, source.normalScale);
            set(Names::alphaCutoff, cutoff);
            set(Names::metallicFactor, source.metallicFactor);
            set(Names::roughnessFactor, source.roughnessFactor);
            set(Names::emissiveFactor, emissive.x, emissive.y, emissive.z);
            set(Names::occlusionStrength, source.occlusionStrength);

            IntrusivePtr<MaterialResource> material = MaterialResource::Create(Names::imported, std::move(asset));
            if (source.baseColorImage && textures[*source.baseColorImage].color) {
                material->SetTexture(SurfaceTextureNames::baseColor, textures[*source.baseColorImage].color, source.wraps.baseColor);
            }
            const auto setData = [&](Optional<uint32_t> image, PoolString name, TextureWrapping wrap) {
                if (image && textures[*image].data) {
                    material->SetTexture(name, textures[*image].data, wrap);
                }
            };
            setData(source.normalImage, SurfaceTextureNames::normalMap, source.wraps.normal);
            setData(source.metallicRoughnessImage, SurfaceTextureNames::metallicRoughnessMap, source.wraps.metallicRoughness);
            setData(source.occlusionImage, SurfaceTextureNames::occlusionMap, source.wraps.occlusion);
            if (source.emissiveImage && textures[*source.emissiveImage].color) {
                material->SetTexture(SurfaceTextureNames::emissiveMap, textures[*source.emissiveImage].color, source.wraps.emissive);
            }
            return material;
        }

        Vector<MeshUse> FindMeshUses(const ModelData& model) {
            Vector<MeshUse> uses(model.meshes.size());
            for (const ModelNode& node : model.nodes) {
                if (node.mesh) {
                    MeshUse& use = uses[*node.mesh];
                    (node.skin ? use.withSkin : use.withoutSkin) = true;
                }
            }
            return uses;
        }

        Vector<SkinnedVertex3D> MakeSkinnedVertices(const ModelPrimitive& primitive) {
            Vector<SkinnedVertex3D> vertices;
            vertices.reserve(primitive.mesh.vertices.size());
            for (size_t i = 0; i < primitive.mesh.vertices.size(); ++i) {
                const Vertex3D& vertex = primitive.mesh.vertices[i];
                const ModelSkinInfluence& influence = primitive.influences[i];
                const Vec4 weights{influence.weights[0], influence.weights[1], influence.weights[2], influence.weights[3]};
                vertices.push_back(SkinnedVertex3D{vertex.position, vertex.normal, vertex.uv, influence.joints, weights});
            }
            return vertices;
        }

        /// The size on screen of what @p full, level 0 of a node, draws; no number without a box to measure
        float SizeOnScreen(const Camera3D& view, Span<const MeshInstance> full) {
            Optional<Aabb> around;
            for (const MeshInstance& instance : full) {
                // The pose's own box, not MeshInstance::bounds: the level follows the size the model has now, as the box of every pose would not
                const Optional<Aabb> own = instance.mesh != nullptr ? instance.mesh->GetBounds(instance.joints) : std::nullopt;
                if (!own) {
                    continue;
                }
                const Aabb box = TransformBounds(instance.model, *own);
                if (around) {
                    around->Extend(box);
                } else {
                    around = box;
                }
            }
            if (!around) {
                return std::numeric_limits<float>::quiet_NaN();
            }
            return view.ScreenSize((around->min + around->max) * 0.5f, (around->max - around->min).Length() * 0.5f);
        }

        /// Calls @p visit with each node that is drawn on its own, a level of another not being one, and its index
        template <typename TVisit>
        void ForEachShownNode(const ModelData& model, TVisit visit) {
            for (size_t i = 0; i < model.nodes.size(); ++i) {
                const ModelNode& node = model.nodes[i];
                if (node.mesh && !node.isLowerLevel) {
                    visit(i, node);
                }
            }
        }

        /// What of the levels of a node is drawn: `level`, and with a share below 1 the next one too, which takes the rest of the pixels
        struct LevelChoice {
            size_t level = 0;    ///< the number of thresholds: nothing is left to draw
            float share = 1.0f;  ///< above 0
        };

        /// The levels that the size @p size on screen asks for, of a node whose thresholds are @p screenSizes, none above the one before it
        LevelChoice ChooseLevels(Span<const float> screenSizes, float size) {
            for (size_t i = 0; i < screenSizes.size(); ++i) {
                const float threshold = screenSizes[i];
                // The band of a threshold reaches no further than halfway to its neighbours, so that no size is in two bands
                float low = threshold * (1.0f - kLodFadeMargin);
                float high = threshold * (1.0f + kLodFadeMargin);
                if (i > 0) {
                    high = std::min(high, (screenSizes[i - 1] + threshold) * 0.5f);
                }
                if (i + 1 < screenSizes.size()) {
                    low = std::max(low, (threshold + screenSizes[i + 1]) * 0.5f);
                }
                // A size that is not a number is below nothing: such a model is shown in full
                if (!(size < high)) {
                    return {i, 1.0f};
                }
                if (size > low) {
                    return {i, (size - low) / (high - low)};
                }
            }
            return {screenSizes.size(), 1.0f};
        }

        /// The finest level drawn with @p skip of them left out: one that some size asks for, since another has no mesh picked for it
        size_t FirstDrawnLevel(Span<const float> screenSizes, size_t skip) {
            const auto hasSize = [screenSizes](size_t level) { return level == 0 || std::max(screenSizes[level], 0.0f) < screenSizes[level - 1]; };
            size_t level = std::min(skip, screenSizes.size() - 1);
            while (level < screenSizes.size() && !hasSize(level)) {
                ++level;
            }
            if (level == screenSizes.size()) {
                do {
                    --level;
                } while (!hasSize(level));
            }
            return level;
        }

        /// Uploads the forms of @p primitive that @p use asks for; false when one could not be
        bool MakeMeshes(IGpuDevice& device, const ModelPrimitive& primitive, const MeshUse& use, ModelRenderPrimitive& made) {
            const MeshData& data = primitive.mesh;
            if (data.vertices.empty() || data.indices.empty()) {
                return true;
            }
            const bool hasInfluences = !primitive.influences.empty();
            if (use.withoutSkin || (use.withSkin && !hasInfluences)) {
                made.rigid = Mesh::Create(device, data);
                if (!made.rigid) {
                    return false;
                }
            }
            if (use.withSkin && hasInfluences) {
                const Vector<SkinnedVertex3D> vertices = MakeSkinnedVertices(primitive);
                made.skinned = Mesh::CreateSkinned(device, {vertices.data(), vertices.size()}, {data.indices.data(), data.indices.size()});
                if (!made.skinned) {
                    return false;
                }
            }
            return true;
        }

    }  // namespace

    void OverrideModelMaterials(MaterialResource& material, Span<MeshInstance> instances) {
        if (material.GetState() != ResourceState::Loaded) {
            return;
        }
        material.Prepare();
        const bool namesBaseColor = material.FindTexture(SurfaceTextureNames::baseColor) != nullptr;
        for (MeshInstance& instance : instances) {
            // Apply() leaves a texture that is there, so what the material names is left out
            Material surface;
            if (!namesBaseColor) {
                surface.texture = std::move(instance.material.texture);
                surface.uvRect = instance.material.uvRect;
                surface.wraps.baseColor = instance.material.wraps.baseColor;
            }
            material.Apply(surface);
            // The model's maps stay where the material gave none, unless the colour now lies in another part of its texture
            if (surface.uvRect == instance.material.uvRect) {
                if (!surface.normalMap) {
                    surface.normalMap = std::move(instance.material.normalMap);
                    surface.wraps.normal = instance.material.wraps.normal;
                    surface.normalScale *= instance.material.normalScale;
                }
                if (!surface.metallicRoughnessMap) {
                    surface.metallicRoughnessMap = std::move(instance.material.metallicRoughnessMap);
                    surface.wraps.metallicRoughness = instance.material.wraps.metallicRoughness;
                }
                if (!surface.occlusionMap) {
                    surface.occlusionMap = std::move(instance.material.occlusionMap);
                    surface.wraps.occlusion = instance.material.wraps.occlusion;
                    surface.occlusionStrength *= instance.material.occlusionStrength;
                }
                if (!surface.emissiveMap) {
                    surface.emissiveMap = std::move(instance.material.emissiveMap);
                    surface.wraps.emissive = instance.material.wraps.emissive;
                }
            }
            instance.material = std::move(surface);
        }
    }

    ModelPixels DecodeModelImages(Span<const ModelImage> images, ImageDecodeFunction decode) {
        ModelPixels pixels;
        pixels.images.reserve(images.size());
        uint64_t texelsLeft = kMaxModelTexels;
        for (size_t i = 0; i < images.size(); ++i) {
            pixels.images.push_back(DecodeImageOf(images, i, decode, texelsLeft, pixels.warnings));
        }
        return pixels;
    }

    std::expected<IntrusivePtr<ModelRenderData>, String> ModelRenderData::Create(IRenderer& renderer, const ModelData& model) {
        const std::expected<IGpuDevice*, String> device = RequireGpuDevice(renderer);
        if (!device) {
            return std::unexpected(device.error());
        }
        // One image at a time, so that the pixels of one are held and not those of all
        uint64_t texelsLeft = kMaxModelTexels;
        const auto decode = [&renderer](Span<const uint8_t> encoded, uint32_t maxSide) { return renderer.DecodeImage(encoded, maxSide); };
        const auto pixelsOf = [&model, &decode, &texelsLeft](size_t image) {
            Vector<String> warnings;
            PixelBuffer pixels = DecodeImageOf({model.images.data(), model.images.size()}, image, decode, texelsLeft, warnings);
            LogWarnings(warnings);
            return pixels;
        };
        return Upload(renderer, **device, model, pixelsOf);
    }

    std::expected<IntrusivePtr<ModelRenderData>, String> ModelRenderData::Create(IRenderer& renderer, const ModelData& model, ModelPixels pixels) {
        const std::expected<IGpuDevice*, String> device = RequireGpuDevice(renderer);
        if (!device) {
            return std::unexpected(device.error());
        }
        LogWarnings(pixels.warnings);
        ASSERT(pixels.images.size() == model.images.size());
        const auto pixelsOf = [&pixels](size_t image) { return std::move(pixels.images[image]); };
        return Upload(renderer, **device, model, pixelsOf);
    }

    std::expected<IntrusivePtr<ModelRenderData>, String> ModelRenderData::Upload(IRenderer& renderer, IGpuDevice& device, const ModelData& model, FunctionRef<PixelBuffer(size_t image)> pixelsOf) {
        const Vector<ImageTextures> textures = MakeTextures(renderer, model, pixelsOf);
        const Vector<MeshUse> uses = FindMeshUses(model);
        // One per material of the model and, last, that of a primitive without one
        Materials materials;
        materials.reserve(model.materials.size() + 1);
        for (const ModelMaterial& material : model.materials) {
            materials.push_back(MakeMaterial(material, textures));
        }
        materials.push_back(MakeMaterial(ModelMaterial{}, textures));
        Vector<Primitives> meshes(model.meshes.size());
        for (size_t mesh = 0; mesh < model.meshes.size(); ++mesh) {
            for (const ModelPrimitive& primitive : model.meshes[mesh].primitives) {
                ModelRenderPrimitive& made = meshes[mesh].emplace_back();
                const IntrusivePtr<MaterialResource>& material = primitive.material ? materials[*primitive.material] : materials.back();
                material->Apply(made.material);
                if (!MakeMeshes(device, primitive, uses[mesh], made)) {
                    return std::unexpected(Format("ModelRenderData: mesh {} of the model could not be uploaded", mesh));
                }
            }
        }
        return New<ModelRenderData>(std::move(meshes), std::move(materials), ComputeAnimatedSkinBounds(model, ComputeMeshBounds(model)));
    }

    void ModelRenderData::AppendInstances(const ModelData& model, Span<const Mat4> world, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix, Vector<MeshInstance>& instances,
                                          const Camera3D* view, bool exactSkinBounds, uint32_t motionOwner, uint32_t levelSkip) const {
        const Optional<Aabb> skinBounds = exactSkinBounds ? std::nullopt : _skinBounds;
        ForEachShownNode(model, [&](size_t i, const ModelNode& node) {
            const size_t first = instances.size();
            // Names what was appended from @p from on: by the node, the place among its primitives and whether it is the second of two levels
            const auto name = [&instances, motionOwner, i](size_t from, uint32_t second) {
                if (motionOwner == 0) {
                    return;
                }
                for (size_t instance = from; instance < instances.size(); ++instance) {
                    const uint32_t primitive = static_cast<uint32_t>(instance - from);
                    instances[instance].motionId = MakeMotionId(motionOwner, static_cast<uint32_t>(i) << kMotionNodeShift | primitive << 1 | second);
                }
            };
            const ModelLod* const lod = node.lod ? &model.lods[*node.lod] : nullptr;
            const size_t finest = lod != nullptr ? FirstDrawnLevel({lod->screenSizes.data(), lod->screenSizes.size()}, levelSkip) : 0;
            if (view == nullptr || lod == nullptr) {
                AppendLevel(model, node, finest, world[i], palettes, modelMatrix, skinBounds, instances);
                name(first, 0);
                return;
            }
            // Level 0 is measured as it would be drawn, and taken back when another level stands for it
            AppendLevel(model, node, 0, world[i], palettes, modelMatrix, skinBounds, instances);
            LevelChoice chosen = ChooseLevels({lod->screenSizes.data(), lod->screenSizes.size()}, SizeOnScreen(*view, {instances.data() + first, instances.size() - first}));
            if (chosen.level < finest) {
                chosen = {finest, 1.0f};
            }
            const auto appendLevel = [&](size_t level) { AppendLevel(model, node, level, world[i], palettes, modelMatrix, skinBounds, instances); };
            const auto fadeFrom = [&instances](size_t begin, float fade) {
                for (size_t instance = begin; instance < instances.size(); ++instance) {
                    instances[instance].fade = fade;
                }
            };
            if (chosen.level != 0) {
                instances.erase(instances.begin() + first, instances.end());
                appendLevel(chosen.level);
            }
            name(first, 0);
            if (chosen.share < 1.0f) {
                fadeFrom(first, chosen.share);
                const size_t coarser = instances.size();
                appendLevel(chosen.level + 1);
                fadeFrom(coarser, -chosen.share);
                name(coarser, 1);
            }
        });
    }

    void ModelRenderData::AppendLevels(const ModelData& model, Span<const Mat4> world, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix, Vector<ModelLevelPart>& parts,
                                       bool isLastOpen) const {
        Vector<MeshInstance> instances;
        ForEachShownNode(model, [&](size_t i, const ModelNode& node) {
            const ModelLod* const lod = node.lod ? &model.lods[*node.lod] : nullptr;
            const size_t count = lod != nullptr ? lod->screenSizes.size() : 1;
            const size_t firstPart = parts.size();
            uint32_t previousLevel = 0;
            for (size_t level = 0; level < count; ++level) {
                const float nearScreenSize = level > 0 ? lod->screenSizes[level - 1] : 0.0f;
                const float farScreenSize = lod != nullptr && !(isLastOpen && level + 1 == count) ? lod->screenSizes[level] : 0.0f;
                // No size is left for it: a LodFade would read its bound of 0 as none
                if (level > 0 && !(std::max(farScreenSize, 0.0f) < nearScreenSize)) {
                    continue;
                }
                instances.clear();
                AppendLevel(model, node, level, world[i], palettes, modelMatrix, {}, instances);
                for (const MeshInstance& instance : instances) {
                    parts.push_back({instance, static_cast<uint32_t>(level), nearScreenSize, farScreenSize, previousLevel});
                }
                if (!instances.empty()) {
                    previousLevel = static_cast<uint32_t>(level);
                }
            }
            for (size_t part = firstPart; part < parts.size(); ++part) {
                parts[part].isLastLevel = parts[part].level == previousLevel;
            }
        });
    }

    void ModelRenderData::AppendLevel(const ModelData& model, const ModelNode& node, size_t level, const Mat4& nodeWorld, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix,
                                      const Optional<Aabb>& skinBounds, Vector<MeshInstance>& instances) const {
        if (level == 0) {
            AppendNode(node, nodeWorld, palettes, modelMatrix, skinBounds, instances);
            return;
        }
        const ModelLod& lod = model.lods[*node.lod];
        if (level <= lod.levels.size() && model.nodes[lod.levels[level - 1]].mesh) {
            AppendNode(model.nodes[lod.levels[level - 1]], nodeWorld, palettes, modelMatrix, skinBounds, instances);
        }
    }

    void ModelRenderData::AppendNode(const ModelNode& shape, const Mat4& nodeWorld, Span<const Vector<Mat4>> palettes, const Mat4& modelMatrix, const Optional<Aabb>& skinBounds,
                                     Vector<MeshInstance>& instances) const {
        for (const ModelRenderPrimitive& primitive : _meshes[*shape.mesh]) {
            if (shape.skin && primitive.skinned) {
                // The joints alone place a skinned mesh: the transform of its node is not part of it (ModelPose.h)
                const Vector<Mat4>& palette = palettes[*shape.skin];
                instances.push_back(MeshInstance{primitive.skinned.Get(), primitive.material, modelMatrix, {palette.data(), palette.size()}, skinBounds});
            } else if (primitive.rigid) {
                instances.push_back(MeshInstance{primitive.rigid.Get(), primitive.material, modelMatrix * nodeWorld});
            }
        }
    }

}  // namespace BECore
