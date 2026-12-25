#include "GltfMeshes.h"

#include <BECore/Model/GltfImport.h>
#include <BECore/Model/GltfJson.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kTrianglesMode = 4;
        constexpr uint32_t kCorners = 3;
        /// How far past 0..1 a texture coordinate may be before a clamped texture under it is worth a warning: exporters round
        constexpr float kUvTolerance = 1e-3f;

        /// A vector of any finite length as a unit one; zero stays zero. In doubles: the square of a large float is infinite
        Vec3 Unit(double x, double y, double z) {
            const double length = std::sqrt(x * x + y * y + z * z);
            if (!(length > 0.0) || !std::isfinite(length)) {
                return {};
            }
            return {static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)};
        }

        Vec3 FaceNormal(const Vec3& a, const Vec3& b, const Vec3& c) {
            const double abX = double{b.x} - a.x;
            const double abY = double{b.y} - a.y;
            const double abZ = double{b.z} - a.z;
            const double acX = double{c.x} - a.x;
            const double acY = double{c.y} - a.y;
            const double acZ = double{c.z} - a.z;
            return Unit(abY * acZ - abZ * acY, abZ * acX - abX * acZ, abX * acY - abY * acX);
        }

        /// The accessors of one primitive, opened and of the right types and counts
        struct PrimitiveSource {
            GltfAccessor positions;
            Optional<GltfAccessor> indices;
            Optional<GltfAccessor> normals;
            Optional<GltfAccessor> uvs;
            Optional<GltfAccessor> joints;
            Optional<GltfAccessor> weights;
        };

        bool IsFloat(const GltfAccessor& accessor) {
            return accessor.componentType == GltfComponentType::Float32;
        }

        /// Floats, or fractions in unsigned bytes or shorts
        bool IsFraction(const GltfAccessor& accessor) {
            return IsFloat(accessor) || (accessor.normalized && (accessor.componentType == GltfComponentType::Uint8 || accessor.componentType == GltfComponentType::Uint16));
        }

        /// Whether a texture of @p material clamps along an axis that the coordinates leave, so its edge texels are stretched there
        bool ClampsPast(const ModelMaterial& material, bool outsideU, bool outsideV) {
            const auto clamps = [outsideU, outsideV](const Optional<uint32_t>& image, const TextureWrapping& wrap) {
                return image && ((outsideU && wrap.u == TextureWrap::Clamp) || (outsideV && wrap.v == TextureWrap::Clamp));
            };
            const SurfaceWraps& wraps = material.wraps;
            return clamps(material.baseColorImage, wraps.baseColor) || clamps(material.normalImage, wraps.normal) || clamps(material.metallicRoughnessImage, wraps.metallicRoughness) ||
                   clamps(material.occlusionImage, wraps.occlusion) || clamps(material.emissiveImage, wraps.emissive);
        }

        class MeshImporter {
        public:
            MeshImporter(const GltfBuffers& buffers, ModelData& model) : _buffers(buffers), _model(model) {}

            std::expected<void, String> ImportPrimitive(JsonView primitive, ModelMesh& mesh) {
                const auto mode = GltfJson::FindUint(primitive, "mode");
                const auto material = GltfJson::FindIndex(primitive, "material", _model.materials.size());
                for (const auto* member : {&mode, &material}) {
                    if (!*member) {
                        return std::unexpected(member->error());
                    }
                }
                if (mode->value_or(kTrianglesMode) != kTrianglesMode) {
                    _model.AddWarning("a primitive that is not a triangle list is skipped");
                    return {};
                }
                const auto attributes = GltfJson::FindObject(primitive, "attributes");
                if (!attributes) {
                    return std::unexpected(attributes.error());
                }
                if (!*attributes || !(*attributes)->Find("POSITION")) {
                    _model.AddWarning("a primitive without positions is skipped");
                    return {};
                }
                if (primitive.Find("targets")) {
                    _model.AddWarning("morph targets are not supported");
                }
                if ((*attributes)->Find("JOINTS_1")) {
                    _model.AddWarning("only four joints move a vertex: JOINTS_1 is not read");
                }

                std::expected<PrimitiveSource, String> source = Open(primitive, **attributes);
                if (!source) {
                    return std::unexpected(source.error());
                }
                const uint32_t vertexCount = source->positions.count;
                const uint32_t indexCount = source->indices ? source->indices->count : vertexCount;
                if (indexCount % kCorners != 0) {
                    return std::unexpected(Format("{} indices are not whole triangles", indexCount));
                }
                // Without normals every corner of every triangle becomes a vertex of its own
                const uint32_t vertices = source->normals ? vertexCount : std::max(vertexCount, indexCount);
                if (vertices > kMaxModelVertices - _vertices || indexCount > kMaxModelIndices - _indices) {
                    return std::unexpected(Format("the model has more than {} vertices or {} indices", kMaxModelVertices, kMaxModelIndices));
                }
                _vertices += vertices;
                _indices += indexCount;

                ModelPrimitive result;
                result.material = *material;
                if (auto read = ReadVertices(*source, result); !read) {
                    return read;
                }
                if (auto read = ReadIndices(*source, indexCount, result.mesh); !read) {
                    return read;
                }
                if (!source->normals) {
                    MakeFlat(result);
                }
                mesh.primitives.push_back(std::move(result));
                return {};
            }

        private:
            /// The accessor of the attribute @p name of @p count elements (0: any), none when the primitive has no such attribute
            std::expected<Optional<GltfAccessor>, String> OpenMember(JsonView object, StringView name, GltfElementType type, uint32_t count) const {
                const auto index = GltfJson::FindUint(object, name);
                if (!index) {
                    return std::unexpected(index.error());
                }
                if (!*index) {
                    return Optional<GltfAccessor>{};
                }
                const auto accessor = _buffers.Open(**index);
                if (!accessor) {
                    return std::unexpected(accessor.error());
                }
                if (accessor->elementType != type) {
                    return std::unexpected(Format("{} is {}, not {}", name, accessor->elementType, type));
                }
                if (count != 0 && accessor->count != count) {
                    return std::unexpected(Format("{} has {} elements for {} vertices", name, accessor->count, count));
                }
                return Optional<GltfAccessor>{*accessor};
            }

            std::expected<PrimitiveSource, String> Open(JsonView primitive, JsonView attributes) const {
                const auto positions = OpenMember(attributes, "POSITION", GltfElementType::Vec3, 0);
                if (!positions) {
                    return std::unexpected(positions.error());
                }
                const uint32_t count = (*positions)->count;
                const auto indices = OpenMember(primitive, "indices", GltfElementType::Scalar, 0);
                const auto normals = OpenMember(attributes, "NORMAL", GltfElementType::Vec3, count);
                const auto uvs = OpenMember(attributes, "TEXCOORD_0", GltfElementType::Vec2, count);
                const auto joints = OpenMember(attributes, "JOINTS_0", GltfElementType::Vec4, count);
                const auto weights = OpenMember(attributes, "WEIGHTS_0", GltfElementType::Vec4, count);
                for (const auto* member : {&indices, &normals, &uvs, &joints, &weights}) {
                    if (!*member) {
                        return std::unexpected(member->error());
                    }
                }
                if (!IsFloat(**positions) || (*normals && !IsFloat(**normals))) {
                    return std::unexpected(String("positions and normals are floats"));
                }
                if ((*uvs && !IsFraction(**uvs)) || (*weights && !IsFraction(**weights))) {
                    return std::unexpected(String("texture coordinates and weights are floats or normalized unsigned integers"));
                }
                if (joints->has_value() != weights->has_value()) {
                    return std::unexpected(String("JOINTS_0 and WEIGHTS_0 come together"));
                }
                return PrimitiveSource{**positions, *indices, *normals, *uvs, *joints, *weights};
            }

            std::expected<void, String> ReadVertices(const PrimitiveSource& source, ModelPrimitive& result) {
                Vector<Vertex3D>& vertices = result.mesh.vertices;
                vertices.resize(source.positions.count);

                if (auto read = source.positions.ReadFloats(_floats); !read) {
                    return read;
                }
                for (size_t i = 0; i < vertices.size(); ++i) {
                    vertices[i].position = {_floats[3 * i], _floats[3 * i + 1], _floats[3 * i + 2]};
                }
                if (source.normals) {
                    if (auto read = source.normals->ReadFloats(_floats); !read) {
                        return read;
                    }
                    for (size_t i = 0; i < vertices.size(); ++i) {
                        vertices[i].normal = Unit(_floats[3 * i], _floats[3 * i + 1], _floats[3 * i + 2]);
                    }
                }
                if (source.uvs) {
                    if (auto read = source.uvs->ReadFloats(_floats); !read) {
                        return read;
                    }
                    const auto isOutside = [](float value) { return value < -kUvTolerance || value > 1.0f + kUvTolerance; };
                    bool outsideU = false;
                    bool outsideV = false;
                    for (size_t i = 0; i < vertices.size(); ++i) {
                        vertices[i].uv = {_floats[2 * i], _floats[2 * i + 1]};
                        outsideU |= isOutside(vertices[i].uv.x);
                        outsideV |= isOutside(vertices[i].uv.y);
                    }
                    if (result.material && ClampsPast(_model.materials[*result.material], outsideU, outsideV)) {
                        _model.AddWarning("texture coordinates outside 0 to 1 under a texture that clamps: its edge is stretched");
                    }
                }
                return source.joints ? ReadInfluences(*source.joints, *source.weights, result.influences) : std::expected<void, String>{};
            }

            std::expected<void, String> ReadInfluences(const GltfAccessor& joints, const GltfAccessor& weights, Vector<ModelSkinInfluence>& influences) {
                if (auto read = joints.ReadUints(_uints); !read) {
                    return read;
                }
                if (auto read = weights.ReadFloats(_floats); !read) {
                    return read;
                }
                influences.resize(joints.count);
                for (size_t i = 0; i < influences.size(); ++i) {
                    const float* given = _floats.data() + i * kInfluencesPerVertex;
                    double sum = 0.0;
                    for (size_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
                        if (given[slot] < 0.0f) {
                            return std::unexpected(Format("vertex {} has a negative weight", i));
                        }
                        sum += given[slot];
                    }
                    ModelSkinInfluence& influence = influences[i];
                    for (size_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
                        influence.weights[slot] = sum > 0.0 ? static_cast<float>(given[slot] / sum) : (slot == 0 ? 1.0f : 0.0f);
                        if (influence.weights[slot] == 0.0f) {
                            continue;
                        }
                        const uint32_t joint = _uints[i * kInfluencesPerVertex + slot];
                        if (joint > std::numeric_limits<uint8_t>::max()) {
                            return std::unexpected(Format("vertex {} names joint {}", i, joint));
                        }
                        influence.joints[slot] = static_cast<uint8_t>(joint);
                    }
                }
                return {};
            }

            static std::expected<void, String> ReadIndices(const PrimitiveSource& source, uint32_t indexCount, MeshData& mesh) {
                if (!source.indices) {
                    mesh.indices.resize(indexCount);
                    for (uint32_t i = 0; i < indexCount; ++i) {
                        mesh.indices[i] = i;
                    }
                    return {};
                }
                if (auto read = source.indices->ReadUints(mesh.indices); !read) {
                    return read;
                }
                for (const uint32_t index : mesh.indices) {
                    if (index >= mesh.vertices.size()) {
                        return std::unexpected(Format("index {} for {} vertices", index, mesh.vertices.size()));
                    }
                }
                return {};
            }

            static void MakeFlat(ModelPrimitive& primitive) {
                MeshData flat;
                flat.vertices.reserve(primitive.mesh.indices.size());
                flat.indices.reserve(primitive.mesh.indices.size());
                Vector<ModelSkinInfluence> influences;
                influences.reserve(primitive.influences.empty() ? 0 : primitive.mesh.indices.size());
                for (const uint32_t index : primitive.mesh.indices) {
                    flat.indices.push_back(static_cast<uint32_t>(flat.vertices.size()));
                    flat.vertices.push_back(primitive.mesh.vertices[index]);
                    if (!primitive.influences.empty()) {
                        influences.push_back(primitive.influences[index]);
                    }
                }
                for (size_t first = 0; first < flat.vertices.size(); first += kCorners) {
                    Vertex3D* corners = flat.vertices.data() + first;
                    const Vec3 normal = FaceNormal(corners[0].position, corners[1].position, corners[2].position);
                    for (uint32_t corner = 0; corner < kCorners; ++corner) {
                        corners[corner].normal = normal;
                    }
                }
                primitive.mesh = std::move(flat);
                primitive.influences = std::move(influences);
            }

            const GltfBuffers& _buffers;
            ModelData& _model;
            Vector<float> _floats;
            Vector<uint32_t> _uints;
            uint32_t _vertices = 0;
            uint32_t _indices = 0;
        };

        ModelBounds BoundsOf(const ModelMesh& mesh) {
            Optional<ModelBounds> bounds;
            for (const ModelPrimitive& primitive : mesh.primitives) {
                for (const Vertex3D& vertex : primitive.mesh.vertices) {
                    const Vec3& p = vertex.position;
                    if (!bounds) {
                        bounds = ModelBounds{p, p};
                    }
                    bounds->Extend(p);
                }
            }
            return bounds.value_or(ModelBounds{});
        }

    }  // namespace

    std::expected<void, String> ImportGltfMeshes(JsonView document, const GltfBuffers& buffers, ModelData& model) {
        const auto meshes = GltfJson::ReadObjects(document, "meshes");
        if (!meshes) {
            return std::unexpected(meshes.error());
        }
        MeshImporter importer(buffers, model);
        model.meshes.reserve(meshes->size());
        for (size_t i = 0; i < meshes->size(); ++i) {
            const auto primitives = GltfJson::ReadObjects((*meshes)[i], "primitives");
            if (!primitives) {
                return std::unexpected(Format("mesh {}: {}", i, primitives.error()));
            }
            ModelMesh& mesh = model.meshes.emplace_back();
            for (const JsonView primitive : *primitives) {
                if (const auto imported = importer.ImportPrimitive(primitive, mesh); !imported) {
                    return std::unexpected(Format("mesh {}: {}", i, imported.error()));
                }
            }
            mesh.bounds = BoundsOf(mesh);
        }
        return {};
    }

}  // namespace BECore
