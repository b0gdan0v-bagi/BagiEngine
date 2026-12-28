#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Model/GltfCollision.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/GltfLodWriter.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/Model/ModelPickBounds.h>
#include <BECore/Model/ModelPose.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <cmath>
#include <cstring>

namespace BECore::Fuzz {

    namespace {

        /// How many clips of a model are sampled: every sample composes all its nodes, and a file may have as many clips as nodes
        constexpr size_t kMaxSampledClips = 8;
        constexpr float kUnitTolerance = 1e-4f;
        /// The most vertices and indices a model may have and still get levels: primitives can share accessors, and the levels copy each one
        constexpr size_t kMaxLevelledSize = 1 << 14;
        /// The most work (moments of the clips by what one pose touches) a model may ask of ComputeAnimatedSkinBounds() here: its own budget
        /// is for one model at its first draw, not for every input of a run
        constexpr uint64_t kMaxSkinBoundsSize = 1 << 14;
        /// A model is tame when it has at most so many nodes and no number of it that places a vertex is larger: no chain of them then leaves
        /// the range of a float
        constexpr size_t kMaxTameNodes = 16;
        constexpr float kMaxTameMagnitude = 4.0f;

        template <typename T>
        void CheckFinite(const T& value) {
            static_assert(sizeof(T) % sizeof(float) == 0);
            float floats[sizeof(T) / sizeof(float)];
            std::memcpy(floats, &value, sizeof(T));
            for (const float f : floats) {
                FUZZ_CHECK(std::isfinite(f));
            }
        }

        void CheckUnit(float x, float y, float z, float w) {
            FUZZ_CHECK(std::abs(x * x + y * y + z * z + w * w - 1.0f) <= kUnitTolerance);
        }

        void CheckMeshes(const ModelData& model) {
            size_t vertices = 0;
            size_t indices = 0;
            for (const ModelMesh& mesh : model.meshes) {
                CheckFinite(mesh.bounds);
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    const size_t count = primitive.mesh.vertices.size();
                    vertices += count;
                    indices += primitive.mesh.indices.size();
                    FUZZ_CHECK(primitive.mesh.indices.size() % 3 == 0);
                    for (const uint32_t index : primitive.mesh.indices) {
                        FUZZ_CHECK(index < count);
                    }
                    for (const Vertex3D& vertex : primitive.mesh.vertices) {
                        CheckFinite(vertex);
                    }
                    FUZZ_CHECK(!primitive.material || *primitive.material < model.materials.size());
                    FUZZ_CHECK(primitive.influences.empty() || primitive.influences.size() == count);
                    for (const ModelSkinInfluence& influence : primitive.influences) {
                        float sum = 0.0f;
                        for (size_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
                            const float weight = influence.weights[slot];
                            FUZZ_CHECK(weight >= 0.0f && weight <= 1.0f);
                            FUZZ_CHECK(weight > 0.0f || influence.joints[slot] == 0);
                            sum += weight;
                        }
                        FUZZ_CHECK(std::abs(sum - 1.0f) <= kUnitTolerance);
                    }
                }
            }
            FUZZ_CHECK(vertices <= kMaxModelVertices);
            FUZZ_CHECK(indices <= kMaxModelIndices);
        }

        void CheckMaterials(const ModelData& model, size_t inputSize) {
            for (const ModelMaterial& material : model.materials) {
                CheckFinite(material.baseColorFactor);
                CheckFinite(material.normalScale);
                CheckFinite(material.alphaCutoff);
                CheckFinite(material.metallicFactor);
                CheckFinite(material.roughnessFactor);
                CheckFinite(material.emissiveFactor);
                FUZZ_CHECK(!material.baseColorImage || *material.baseColorImage < model.images.size());
                FUZZ_CHECK(!material.normalImage || *material.normalImage < model.images.size());
            }
            size_t imageBytes = 0;
            for (const ModelImage& image : model.images) {
                FUZZ_CHECK(!image.bytes.empty());
                imageBytes += image.bytes.size();
            }
            FUZZ_CHECK(imageBytes <= inputSize);
        }

        void CheckSkeleton(const ModelData& model) {
            for (size_t i = 0; i < model.nodes.size(); ++i) {
                const ModelNode& node = model.nodes[i];
                FUZZ_CHECK(!node.parent || *node.parent < i);
                FUZZ_CHECK(!node.mesh || *node.mesh < model.meshes.size());
                FUZZ_CHECK(!node.skin || *node.skin < model.skins.size());
                CheckFinite(node.rest.translation);
                CheckFinite(node.rest.scale);
                CheckUnit(node.rest.rotation.x, node.rest.rotation.y, node.rest.rotation.z, node.rest.rotation.w);
                if (node.matrix) {
                    CheckFinite(*node.matrix);
                }
            }
            for (const ModelSkin& skin : model.skins) {
                FUZZ_CHECK(!skin.joints.empty() && skin.joints.size() <= kMaxSkinJoints);
                FUZZ_CHECK(skin.inverseBindMatrices.size() == skin.joints.size());
                for (const uint32_t joint : skin.joints) {
                    FUZZ_CHECK(joint < model.nodes.size());
                }
                for (const Mat4& matrix : skin.inverseBindMatrices) {
                    CheckFinite(matrix);
                }
            }
            // A mesh and its skin meet on a node: a mesh on a node without a skin may name any joint. Once per pair of mesh and skin size,
            // since any number of nodes may share both
            Vector<uint32_t> checkedUpTo(model.meshes.size(), kMaxSkinJoints + 1);
            for (const ModelNode& node : model.nodes) {
                if (!node.mesh || !node.skin) {
                    continue;
                }
                const auto joints = static_cast<uint32_t>(model.skins[*node.skin].joints.size());
                if (joints >= checkedUpTo[*node.mesh]) {
                    continue;
                }
                checkedUpTo[*node.mesh] = joints;
                for (const ModelPrimitive& primitive : model.meshes[*node.mesh].primitives) {
                    for (const ModelSkinInfluence& influence : primitive.influences) {
                        for (const uint8_t joint : influence.joints) {
                            FUZZ_CHECK(joint < joints);
                        }
                    }
                }
            }
        }

        void CheckLods(const ModelData& model) {
            for (const ModelNode& node : model.nodes) {
                FUZZ_CHECK(!node.lod || (*node.lod < model.lods.size() && node.mesh && !node.isLowerLevel));
                FUZZ_CHECK(!node.parent || !model.nodes[*node.parent].isLowerLevel || node.isLowerLevel);
            }
            for (const ModelLod& lod : model.lods) {
                FUZZ_CHECK(!lod.levels.empty() && lod.screenSizes.size() == lod.levels.size() + 1);
                for (const uint32_t level : lod.levels) {
                    FUZZ_CHECK(level < model.nodes.size() && model.nodes[level].isLowerLevel);
                }
                for (size_t i = 0; i < lod.screenSizes.size(); ++i) {
                    FUZZ_CHECK(std::isfinite(lod.screenSizes[i]));
                    FUZZ_CHECK(i == 0 || lod.screenSizes[i] <= lod.screenSizes[i - 1]);
                }
            }
        }

        void CheckCollision(const ModelData& model) {
            size_t parts = 0;
            for (const ModelNode& node : model.nodes) {
                if (!node.collision) {
                    continue;
                }
                ++parts;
                FUZZ_CHECK(*node.collision < model.meshes.size());
                FUZZ_CHECK(!node.mesh && !node.skin && !node.lod && !node.isLowerLevel);
            }
            FUZZ_CHECK(parts <= kMaxCollisionParts);
        }

        void CheckClips(const ModelData& model) {
            size_t keys = 0;
            for (const ModelClip& clip : model.clips) {
                FUZZ_CHECK(!clip.name.Empty());
                float last = 0.0f;
                for (const ModelChannel& channel : clip.channels) {
                    FUZZ_CHECK(channel.node < model.nodes.size());
                    FUZZ_CHECK(!model.nodes[channel.node].matrix);
                    FUZZ_CHECK(!channel.times.empty());
                    keys += channel.times.size();
                    for (size_t i = 0; i < channel.times.size(); ++i) {
                        FUZZ_CHECK(std::isfinite(channel.times[i]));
                        FUZZ_CHECK(i == 0 ? channel.times[i] >= 0.0f : channel.times[i] > channel.times[i - 1]);
                    }
                    last = std::max(last, channel.times.back());
                    const bool cubic = channel.interpolation == ModelInterpolation::CubicSpline;
                    const size_t perKey = cubic ? kValuesPerCubicKey : 1;
                    FUZZ_CHECK(channel.values.size() == channel.times.size() * perKey);
                    for (const Vec4& value : channel.values) {
                        CheckFinite(value);
                    }
                    if (channel.path == ModelChannelPath::Rotation) {
                        for (size_t i = cubic ? 1 : 0; i < channel.values.size(); i += perKey) {
                            CheckUnit(channel.values[i].x, channel.values[i].y, channel.values[i].z, channel.values[i].w);
                        }
                    }
                }
                FUZZ_CHECK(clip.duration == last);
            }
            FUZZ_CHECK(keys <= kMaxModelKeys);
        }

        /// The matrices themselves are not judged: finite numbers of a file can still multiply past the range of a float
        void SampleClips(const ModelData& model) {
            ModelPose pose;
            Vector<Mat4> world;
            Vector<Mat4> palette;
            const size_t clips = std::min(model.clips.size(), kMaxSampledClips);
            for (size_t i = 0; i < clips; ++i) {
                const ModelClip& clip = model.clips[i];
                for (const float time : {0.0f, clip.duration * 0.5f, clip.duration}) {
                    ResetToRest(model, pose);
                    SampleClip(clip, time, pose);
                    ComputeWorldMatrices(model, pose, world);
                    FUZZ_CHECK(world.size() == model.nodes.size());
                    for (const ModelSkin& skin : model.skins) {
                        ComputeSkinPalette(skin, {world.data(), world.size()}, palette);
                        FUZZ_CHECK(palette.size() == skin.joints.size());
                    }
                }
            }
        }

        void CheckBox(const ModelBounds& box) {
            CheckFinite(box);
            FUZZ_CHECK(box.min.x <= box.max.x && box.min.y <= box.max.y && box.min.z <= box.max.z);
        }

        bool Contains(const ModelBounds& outer, const Vec3& point) {
            return point.x >= outer.min.x && point.y >= outer.min.y && point.z >= outer.min.z && point.x <= outer.max.x && point.y <= outer.max.y && point.z <= outer.max.z;
        }

        /// The boxes at rest: the vertices are finite (CheckMeshes), so every box is
        void CheckMeshBounds(const ModelData& model, const ModelMeshBounds& bounds) {
            FUZZ_CHECK(bounds.size() == model.meshes.size());
            for (size_t mesh = 0; mesh < bounds.size(); ++mesh) {
                const Vector<ModelPrimitive>& primitives = model.meshes[mesh].primitives;
                FUZZ_CHECK(bounds[mesh].size() == primitives.size());
                for (size_t p = 0; p < primitives.size(); ++p) {
                    const ModelPrimitiveBounds& box = bounds[mesh][p];
                    CheckBox(box.rest);
                    for (const Vertex3D& vertex : primitives[p].mesh.vertices) {
                        FUZZ_CHECK(Contains(box.rest, vertex.position));
                    }
                    FUZZ_CHECK(!primitives[p].influences.empty() || box.joints.empty());
                    Array<bool, kMaxSkinJoints> used{};
                    for (const JointBounds& joint : box.joints) {
                        CheckBox(joint.bounds);
                        FUZZ_CHECK(Contains(box.rest, joint.bounds.min) && Contains(box.rest, joint.bounds.max));
                        if (joint.joint < used.size()) {
                            FUZZ_CHECK(!used[joint.joint]);
                            used[joint.joint] = true;
                        }
                    }
                }
            }
        }

        bool IsTameNumber(float value) {
            return std::abs(value) <= kMaxTameMagnitude;
        }

        template <typename T>
        bool IsTameValue(const T& value) {
            static_assert(sizeof(T) % sizeof(float) == 0);
            float floats[sizeof(T) / sizeof(float)];
            std::memcpy(floats, &value, sizeof(T));
            return std::all_of(std::begin(floats), std::end(floats), IsTameNumber);
        }

        /// Whether the poses of @p model stay finite: finite numbers of a file can still multiply past the range of a float
        bool IsTameModel(const ModelData& model) {
            if (model.nodes.size() > kMaxTameNodes) {
                return false;
            }
            for (const ModelNode& node : model.nodes) {
                if (!IsTameValue(node.rest.translation) || !IsTameValue(node.rest.scale) || (node.matrix && !IsTameValue(*node.matrix))) {
                    return false;
                }
            }
            for (const ModelSkin& skin : model.skins) {
                for (const Mat4& matrix : skin.inverseBindMatrices) {
                    if (!IsTameValue(matrix)) {
                        return false;
                    }
                }
            }
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    for (const Vertex3D& vertex : primitive.mesh.vertices) {
                        if (!IsTameValue(vertex.position)) {
                            return false;
                        }
                    }
                }
            }
            for (const ModelClip& clip : model.clips) {
                for (const ModelChannel& channel : clip.channels) {
                    // Times scale the tangents of a cubic spline
                    if (!std::all_of(channel.times.begin(), channel.times.end(), IsTameNumber)) {
                        return false;
                    }
                    for (const Vec4& value : channel.values) {
                        if (!IsTameValue(value)) {
                            return false;
                        }
                    }
                }
            }
            return true;
        }

        void CheckSkinBounds(const ModelData& model, const ModelMeshBounds& bounds) {
            bool skinned = false;
            uint64_t pose = model.nodes.size();
            for (const ModelSkin& skin : model.skins) {
                pose += skin.joints.size();
            }
            for (const ModelNode& node : model.nodes) {
                if (!node.mesh || !node.skin) {
                    continue;
                }
                const Vector<ModelPrimitive>& primitives = model.meshes[*node.mesh].primitives;
                for (size_t p = 0; p < primitives.size(); ++p) {
                    pose += 1 + bounds[*node.mesh][p].joints.size();
                    skinned = skinned || (!primitives[p].influences.empty() && !primitives[p].mesh.indices.empty());
                }
            }
            uint64_t size = pose;
            for (const ModelClip& clip : model.clips) {
                for (const ModelChannel& channel : clip.channels) {
                    size += channel.times.size() * (pose + clip.channels.size());
                }
            }
            if (size > kMaxSkinBoundsSize) {
                return;
            }
            const Optional<ModelBounds> animated = ComputeAnimatedSkinBounds(model, bounds);
            FUZZ_CHECK(animated.has_value() == skinned);
            if (animated && IsTameModel(model)) {
                CheckBox(*animated);
            }
        }

        /// What `--check-model` and the collider count of a model: every count is of something the model holds
        void CheckCounts(const ModelData& model) {
            size_t vertices = 0;
            size_t indices = 0;
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    vertices += primitive.mesh.vertices.size();
                    indices += primitive.mesh.indices.size();
                }
            }
            size_t parts = 0;
            for (const ModelNode& node : model.nodes) {
                parts += node.collision ? 1 : 0;
            }
            const ModelCounts counts = CountModel(model);
            FUZZ_CHECK(counts.meshes == model.meshes.size() && counts.materials == model.materials.size());
            FUZZ_CHECK(counts.images == model.images.size() && counts.skins == model.skins.size() && counts.clips == model.clips.size());
            FUZZ_CHECK(counts.vertices <= vertices && counts.triangles <= indices / 3);
            FUZZ_CHECK(counts.joints <= kMaxSkinJoints);
            FUZZ_CHECK(counts.collisionParts == parts);

            // The import refuses by the vertices of the parts alone: a hull reads no indices, so nothing bounds theirs
            const ModelPlacedGeometry placed = CountPlacedGeometry(model);
            FUZZ_CHECK(placed.collisionParts == parts);
            FUZZ_CHECK(placed.collision.vertices <= kMaxPlacedVertices);

            const Vector<ModelLevel> levels = CountModelLevels(model);
            size_t deepest = 0;
            for (const ModelLod& lod : model.lods) {
                deepest = std::max<size_t>(deepest, lod.levels.size());
            }
            FUZZ_CHECK(levels.size() == deepest + 1);
            FUZZ_CHECK(levels.front().triangles == placed.drawn.indices / 3);
            for (size_t i = 0; i < levels.size(); ++i) {
                FUZZ_CHECK(std::isfinite(levels[i].screenSize));
                FUZZ_CHECK(i == 0 || levels[i].screenSize <= levels[i - 1].screenSize);
            }
            FUZZ_CHECK(!model.lods.empty() || levels.front().screenSize == 0.0f);

            String json;
            JsonWriter writer(json);
            writer.BeginObject();
            WriteModelLevels(writer, {levels.data(), levels.size()});
            writer.EndObject();
            JsonTape tape;
            FUZZ_CHECK(tape.Parse(json).has_value());
        }

        /// What the writer of levels answers imports, and the levels it made come off again
        void CheckMadeLevels(const std::expected<ModelLodFile, String>& made) {
            if (!made) {
                FUZZ_CHECK(!made.error().empty() && made.error().size() <= kMaxRefusalBytes);
                FUZZ_CHECK(!HasControlCharacter(made.error()));
                return;
            }
            const Span<const uint8_t> levelled(made->bytes.data(), made->bytes.size());
            FUZZ_CHECK(ImportGlb(levelled).has_value());
            const std::expected<ModelLodFile, String> removed = MakeModelLods(levelled, {.levels = 1});
            FUZZ_CHECK(removed.has_value());
            FUZZ_CHECK(ImportGlb({removed->bytes.data(), removed->bytes.size()}).has_value());
        }

        /// The writer of levels over a model that imported, with the levels of others refused and replaced
        void CheckLevelWriter(Span<const uint8_t> bytes, const ModelData& model) {
            size_t size = 0;
            for (const ModelMesh& mesh : model.meshes) {
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    size += primitive.mesh.vertices.size() + primitive.mesh.indices.size();
                }
            }
            if (size > kMaxLevelledSize) {
                return;
            }
            CheckMadeLevels(MakeModelLods(bytes, {}));
            CheckMadeLevels(MakeModelLods(bytes, {.replace = true}));
            const std::expected<ModelLodFile, String> bare = MakeModelLods(bytes, {.levels = 1, .replace = true});
            if (bare) {
                const std::expected<ModelData, String> read = ImportGlb({bare->bytes.data(), bare->bytes.size()});
                FUZZ_CHECK(read.has_value() && read->lods.empty());
            }
        }

        /// Everything the model holds, field by field: structs have padding
        uint64_t DigestModel(const ModelData& model) {
            FuzzDigest digest;
            const auto addIndex = [&digest](const Optional<uint32_t>& index) {
                digest.Add(index.has_value());
                digest.Add(index.value_or(0));
            };
            const auto addVector = [&digest](const auto& values) {
                digest.Add(values.size());
                digest.AddBytes(values.data(), values.size() * sizeof(values[0]));
            };
            digest.Add(model.meshes.size());
            for (const ModelMesh& mesh : model.meshes) {
                digest.Add(mesh.bounds.min);
                digest.Add(mesh.bounds.max);
                digest.Add(mesh.primitives.size());
                for (const ModelPrimitive& primitive : mesh.primitives) {
                    addIndex(primitive.material);
                    addVector(primitive.mesh.vertices);
                    addVector(primitive.mesh.indices);
                    digest.Add(primitive.influences.size());
                    for (const ModelSkinInfluence& influence : primitive.influences) {
                        digest.Add(influence.joints);
                        digest.Add(influence.weights);
                    }
                }
            }
            digest.Add(model.materials.size());
            for (const ModelMaterial& material : model.materials) {
                digest.Add(material.baseColorFactor);
                addIndex(material.baseColorImage);
                addIndex(material.normalImage);
                digest.Add(material.normalScale);
                digest.Add(material.alphaMode);
                digest.Add(material.alphaCutoff);
                digest.Add(material.metallicFactor);
                digest.Add(material.roughnessFactor);
                digest.Add(material.emissiveFactor);
                digest.Add(material.doubleSided);
            }
            digest.Add(model.images.size());
            for (const ModelImage& image : model.images) {
                digest.Add(image.format);
                addVector(image.bytes);
            }
            digest.Add(model.nodes.size());
            for (const ModelNode& node : model.nodes) {
                digest.AddText(node.name.ToStringView());
                addIndex(node.parent);
                addIndex(node.mesh);
                addIndex(node.skin);
                addIndex(node.lod);
                addIndex(node.collision);
                digest.Add(node.isLowerLevel);
                digest.Add(node.rest.translation);
                digest.Add(node.rest.rotation);
                digest.Add(node.rest.scale);
                digest.Add(node.matrix.has_value());
                if (node.matrix) {
                    digest.Add(*node.matrix);
                }
            }
            digest.Add(model.skins.size());
            for (const ModelSkin& skin : model.skins) {
                addVector(skin.joints);
                addVector(skin.inverseBindMatrices);
            }
            digest.Add(model.clips.size());
            for (const ModelClip& clip : model.clips) {
                digest.AddText(clip.name.ToStringView());
                digest.Add(clip.duration);
                digest.Add(clip.channels.size());
                for (const ModelChannel& channel : clip.channels) {
                    digest.Add(channel.node);
                    digest.Add(channel.path);
                    digest.Add(channel.interpolation);
                    addVector(channel.times);
                    addVector(channel.values);
                }
            }
            digest.Add(model.lods.size());
            for (const ModelLod& lod : model.lods) {
                addVector(lod.levels);
                addVector(lod.screenSizes);
            }
            for (const String& warning : model.warnings) {
                digest.AddText(warning);
            }
            return digest.Value();
        }

    }  // namespace

    void FuzzGlb(const uint8_t* data, size_t size) {
        // The second read is of a copy one byte into its buffer: a file in memory need not be aligned
        Vector<uint8_t> shifted(size + 1, 0);
        if (size != 0) {
            std::memcpy(shifted.data() + 1, data, size);
        }
        const std::expected<ModelData, String> first = ImportGlb({data, size});
        const std::expected<ModelData, String> second = ImportGlb({shifted.data() + 1, size});
        FUZZ_CHECK(first.has_value() == second.has_value());
        if (!first) {
            // One bounded line: the loader logs it after the name of the file
            FUZZ_CHECK(!first.error().empty() && first.error().size() <= kMaxRefusalBytes);
            FUZZ_CHECK(!HasControlCharacter(first.error()));
            FUZZ_CHECK(first.error() == second.error());
            return;
        }
        const ModelData& model = *first;
        CheckMeshes(model);
        CheckMaterials(model, size);
        CheckSkeleton(model);
        CheckLods(model);
        CheckCollision(model);
        CheckClips(model);
        FUZZ_CHECK(DigestModel(model) == DigestModel(*second));
        SampleClips(model);
        const ModelMeshBounds bounds = ComputeMeshBounds(model);
        CheckMeshBounds(model, bounds);
        CheckSkinBounds(model, bounds);
        CheckCounts(model);
        CheckLevelWriter({data, size}, model);
    }

}  // namespace BECore::Fuzz
