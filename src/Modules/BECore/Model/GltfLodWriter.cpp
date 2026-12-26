#include "GltfLodWriter.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Model/GlbContainer.h>
#include <BECore/Model/GltfAccessor.h>
#include <BECore/Model/GltfCollision.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Model/GltfJson.h>
#include <BECore/Model/GltfLodRecord.h>
#include <BECore/Model/GltfLods.h>
#include <BECore/Model/ModelCardThin.h>
#include <BECore/UI/UITidyMessage.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr uint32_t kCorners = 3;
        constexpr uint32_t kTrianglesMode = 4;
        /// A level that keeps this share of the triangles of the one before it saves too little to be worth its memory
        constexpr double kTooMuchKept = 0.9;
        constexpr size_t kViewAlignment = 4;
        /// The largest source that is written again, well under the 32 bits of the lengths of a `.glb`
        constexpr size_t kMaxSourceBytes = size_t{1} << 30;
        constexpr StringView kPositionAttribute = "POSITION";
        /// What the refusals that `replace` lifts end with
        constexpr StringView kReplaceHint = " (replace removes its levels and makes them anew)";

        // The numbers glTF names these with, those of OpenGL
        constexpr uint32_t kArrayBuffer = 34962;
        constexpr uint32_t kElementArrayBuffer = 34963;
        constexpr uint32_t kUnsignedByte = 5121;
        constexpr uint32_t kUnsignedShort = 5123;
        constexpr uint32_t kUnsignedInt = 5125;
        constexpr uint32_t kFloat = 5126;

        /// The settings with every default filled in: `ratios` has `levels - 1` values and `screenSizes` has `levels`
        std::expected<ModelLodSettings, String> Resolve(const ModelLodSettings& given) {
            const size_t levels = given.levels ? *given.levels : !given.ratios.empty() ? given.ratios.size() + 1 : !given.screenSizes.empty() ? given.screenSizes.size() : kDefaultModelLodLevels;
            if (levels < 1 || levels > kMaxModelLodLevels) {
                return std::unexpected(Format("{} levels: a model has 1 to {}, level 0 included", levels, kMaxModelLodLevels));
            }
            if (!given.ratios.empty() && given.ratios.size() != levels - 1) {
                return std::unexpected(Format("{} ratios for {} levels: one per level after level 0", given.ratios.size(), levels));
            }
            if (!given.screenSizes.empty() && given.screenSizes.size() != levels) {
                return std::unexpected(Format("{} screen sizes for {} levels: one per level", given.screenSizes.size(), levels));
            }

            ModelLodSettings result = given;
            result.levels = static_cast<uint32_t>(levels);
            float below = 1.0f;
            for (const float ratio : result.ratios) {
                if (!(ratio > 0.0f && ratio < below)) {
                    return std::unexpected(String("the ratios are above 0, below 1 and each below the one before it"));
                }
                below = ratio;
            }
            float above = std::numeric_limits<float>::max();
            for (const float size : result.screenSizes) {
                if (!(size >= 0.0f && size <= above)) {
                    return std::unexpected(String("the screen sizes are 0 or more and none is above the one before it"));
                }
                above = size;
            }

            if (result.ratios.empty()) {
                float ratio = kDefaultModelLodRatio;
                for (size_t i = 1; i < levels; ++i, ratio *= kDefaultModelLodRatio) {
                    result.ratios.push_back(ratio);
                }
            }
            if (result.screenSizes.empty()) {
                float size = kDefaultLodScreenSize;
                for (size_t i = 1; i < levels; ++i, size *= kDefaultLodScreenSizeRatio) {
                    result.screenSizes.push_back(size);
                }
                result.screenSizes.push_back(0.0f);
            }
            return result;
        }

        void CopyMember(JsonWriter& writer, JsonView object, StringView key) {
            if (const Optional<JsonView> value = object.Find(key)) {
                writer.Key(key);
                WriteJson(writer, *value);
            }
        }

        void WriteIndices(JsonWriter& writer, StringView key, Span<const uint32_t> values) {
            writer.Key(key);
            writer.BeginArray();
            for (const uint32_t value : values) {
                writer.Value(value);
            }
            writer.EndArray();
        }

        /// The values of an array of floats three by three, two by two: whole elements, as the accessor's type has checked
        template <typename T, size_t Count = sizeof(T) / sizeof(float)>
        void ToVectors(const Vector<float>& floats, Vector<T>& out) {
            static_assert(sizeof(T) == Count * sizeof(float));
            out.resize(floats.size() / Count);
            std::memcpy(out.data(), floats.data(), out.size() * sizeof(T));
        }

        /// What the levels add to a file: the data after its binary chunk, and the new entries of its lists as JSON text
        class Appended {
        public:
            Appended(Span<const uint8_t> buffer, size_t viewCount, size_t accessorCount)
                : _binary(buffer.begin(), buffer.end()), _sourceBytes(buffer.size()), _firstView(viewCount), _firstAccessor(accessorCount) {}

            struct View {
                uint8_t* data = nullptr;  ///< zeroed, valid until the next AddView()
                uint32_t index = 0;
            };

            /// A new bufferView of @p size bytes; a @p stride of 0 writes none
            std::expected<View, String> AddView(size_t size, uint32_t stride, uint32_t target) {
                const size_t offset = (_binary.size() + kViewAlignment - 1) / kViewAlignment * kViewAlignment;
                if (size > kMaxModelLodBytes || offset + size - _sourceBytes > kMaxModelLodBytes) {
                    return std::unexpected(Format("the levels would add more than {} bytes to the file", kMaxModelLodBytes));
                }
                _binary.resize(offset + size, 0);

                String& json = views.emplace_back();
                JsonWriter writer(json);
                writer.BeginObject();
                writer.Member("buffer", 0);
                writer.Member("byteOffset", offset);
                writer.Member("byteLength", size);
                if (stride != 0) {
                    writer.Member("byteStride", stride);
                }
                writer.Member("target", target);
                writer.EndObject();
                return View{_binary.data() + offset, static_cast<uint32_t>(_firstView + views.size() - 1)};
            }

            uint32_t AddAccessor(String json) {
                accessors.push_back(std::move(json));
                return static_cast<uint32_t>(_firstAccessor + accessors.size() - 1);
            }

            /// The bytes of the buffer before anything was added
            [[nodiscard]] size_t SourceBytes() const {
                return _sourceBytes;
            }

            [[nodiscard]] Span<const uint8_t> Binary() const {
                return {_binary.data(), _binary.size()};
            }

            Vector<String> views;
            Vector<String> accessors;
            Vector<String> meshes;
            Vector<String> nodes;

        private:
            Vector<uint8_t> _binary;
            size_t _sourceBytes;
            size_t _firstView;
            size_t _firstAccessor;
        };

        /// A primitive the levels are made of: what the simplifier reads of it, over the vertices of its accessors
        struct SourcePrimitive {
            JsonView json;
            JsonView attributes;
            Vector<Vec3> positions;
            Vector<Vec3> normals;
            Vector<Vec2> uvs;
            Vector<ModelSkinInfluence> influences;
            Vector<uint32_t> indices;
            ModelCards cards = ModelCards::None;

            [[nodiscard]] ModelMeshView View() const {
                return {positions, normals, uvs, influences, indices};
            }

            [[nodiscard]] ModelReducedMesh Reduce(float ratio) const {
                const ModelMeshView view = View();
                if (cards != ModelCards::None) {
                    return ThinModelCards(view, ratio, cards);
                }
                const auto target = static_cast<size_t>(std::lround(double{ratio} * static_cast<double>(indices.size() / kCorners)));
                const Vector<uint32_t> simplified = SimplifyModelMesh(view, std::max<size_t>(target, 1));
                return CompactModelMesh(view, simplified);
            }
        };

        /// Makes the levels of one file that ImportGlb has read and that has none
        class LevelMaker {
        public:
            LevelMaker(JsonView document, const GlbChunks& chunks, const GltfBuffers& buffers, const ModelData& model, const ModelLodSettings& settings)
                : _document(document), _chunks(chunks), _buffers(buffers), _model(model), _settings(settings) {}

            std::expected<Vector<uint8_t>, String> Run() {
                auto nodes = GltfJson::ReadObjects(_document, "nodes");
                auto meshes = GltfJson::ReadObjects(_document, "meshes");
                auto accessors = GltfJson::ReadObjects(_document, "accessors");
                auto views = GltfJson::ReadObjects(_document, "bufferViews");
                auto buffers = GltfJson::ReadObjects(_document, "buffers");
                for (const auto* list : {&nodes, &meshes, &accessors, &views, &buffers}) {
                    if (!*list) {
                        return std::unexpected(list->error());
                    }
                }
                _nodes = std::move(*nodes);
                _meshes = std::move(*meshes);
                _accessors = std::move(*accessors);
                _views = std::move(*views);
                if (const auto checked = CheckRecordFits(); !checked) {
                    return std::unexpected(checked.error());
                }

                // A model without a buffer has no accessor that opens, so nothing of it is ever read
                size_t byteLength = 0;
                if (!buffers->empty()) {
                    _buffer = buffers->front();
                    const auto length = GltfJson::FindUint(_buffer, "byteLength");
                    if (!length) {
                        return std::unexpected(length.error());
                    }
                    byteLength = std::min<size_t>(length->value_or(0), _chunks.binary.size());
                }
                _added.emplace(Span<const uint8_t>(_chunks.binary.data(), byteLength), _views.size(), _accessors.size());

                if (auto made = AddNodeLevels(); !made) {
                    return std::unexpected(std::move(made.error()));
                }
                if (_added->nodes.empty()) {
                    return std::unexpected(String("nothing to simplify: no mesh of the model can be made much lighter"));
                }
                return WriteFile();
            }

            Vector<String> warnings;

        private:
            void Warn(StringView warning) {
                for (const String& known : warnings) {
                    if (StringView(known) == warning) {
                        return;
                    }
                }
                warnings.emplace_back(warning);
            }

            /// The record of the levels goes into `asset.extras`, which has to be able to hold it
            std::expected<void, String> CheckRecordFits() const {
                const Optional<JsonView> asset = _document.Find("asset");
                if (asset && !asset->IsObject()) {
                    return std::unexpected(String("its 'asset' is not an object"));
                }
                const Optional<JsonView> extras = asset ? asset->Find("extras") : Optional<JsonView>{};
                if (extras && !extras->IsObject()) {
                    return std::unexpected(String("its asset.extras is not an object, so the levels could not be recorded"));
                }
                return {};
            }

            std::expected<void, String> AddNodeLevels() {
                Vector<Optional<Vector<uint32_t>>> levelsOfMesh(_meshes.size());
                _levelsOfNode.resize(_nodes.size());
                String name;
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    const auto mesh = GltfJson::FindIndex(_nodes[i], "mesh", _meshes.size());
                    if (!mesh) {
                        return std::unexpected(mesh.error());
                    }
                    if (!*mesh) {
                        continue;
                    }
                    const Optional<JsonView> named = _nodes[i].Find("name");
                    if (named && named->ReadText(name) && StringView(name).starts_with(kCollisionNodePrefix)) {
                        continue;
                    }
                    Optional<Vector<uint32_t>>& levels = levelsOfMesh[**mesh];
                    if (!levels) {
                        auto made = AddMeshLevels(**mesh);
                        if (!made) {
                            return std::unexpected(std::move(made.error()));
                        }
                        if (made->empty()) {
                            Warn(Format("mesh {} cannot be made much lighter: it stays whole at every distance", **mesh));
                        }
                        levels = std::move(*made);
                    }
                    for (const uint32_t level : *levels) {
                        _levelsOfNode[i].push_back(static_cast<uint32_t>(_nodes.size() + _added->nodes.size()));
                        AddLevelNode(_nodes[i], level);
                    }
                }
                return {};
            }

            void AddLevelNode(JsonView source, uint32_t mesh) {
                String& json = _added->nodes.emplace_back();
                JsonWriter writer(json);
                writer.BeginObject();
                writer.Member("mesh", mesh);
                for (const StringView key : {StringView("skin"), StringView("translation"), StringView("rotation"), StringView("scale"), StringView("matrix")}) {
                    CopyMember(writer, source, key);
                }
                writer.EndObject();
            }

            /// The new meshes of levels 1 and on of mesh @p index, as far as each is much lighter than the one before
            std::expected<Vector<uint32_t>, String> AddMeshLevels(uint32_t index) {
                auto sources = ReadPrimitives(_meshes[index]);
                if (!sources) {
                    return std::unexpected(std::move(sources.error()));
                }
                size_t previous = 0;
                for (const SourcePrimitive& source : *sources) {
                    previous += source.indices.size() / kCorners;
                }
                Vector<uint32_t> result;
                if (previous < kMinModelLodTriangles) {
                    return result;
                }
                for (const float ratio : _settings.ratios) {
                    Vector<ModelReducedMesh> level;
                    level.reserve(sources->size());
                    size_t triangles = 0;
                    for (const SourcePrimitive& source : *sources) {
                        level.push_back(source.Reduce(ratio));
                        triangles += level.back().indices.size() / kCorners;
                    }
                    if (triangles == 0 || static_cast<double>(triangles) >= kTooMuchKept * static_cast<double>(previous)) {
                        break;
                    }
                    previous = triangles;

                    String json;
                    JsonWriter writer(json);
                    writer.BeginObject();
                    CopyMember(writer, _meshes[index], "name");
                    CopyMember(writer, _meshes[index], "extras");
                    writer.Key("primitives");
                    writer.BeginArray();
                    for (size_t i = 0; i < level.size(); ++i) {
                        if (level[i].indices.empty()) {
                            continue;
                        }
                        if (auto written = WritePrimitive(writer, (*sources)[i], level[i]); !written) {
                            return std::unexpected(std::move(written.error()));
                        }
                    }
                    writer.EndArray();
                    writer.EndObject();
                    result.push_back(static_cast<uint32_t>(_meshes.size() + _added->meshes.size()));
                    _added->meshes.push_back(std::move(json));
                }
                return result;
            }

            /// The numbers of the accessor that @p key of @p object names; none without the member
            template <typename T>
            std::expected<void, String> ReadMember(JsonView object, StringView key, Vector<T>& out) const {
                const auto index = GltfJson::FindUint(object, key);
                if (!index) {
                    return std::unexpected(index.error());
                }
                out.clear();
                if (!*index) {
                    return {};
                }
                const auto accessor = _buffers.Open(**index);
                if (!accessor) {
                    return std::unexpected(accessor.error());
                }
                if constexpr (std::is_same_v<T, float>) {
                    return accessor->ReadFloats(out);
                } else {
                    return accessor->ReadUints(out);
                }
            }

            /// The triangle lists of @p mesh with positions, those ImportGlb draws
            std::expected<Vector<SourcePrimitive>, String> ReadPrimitives(JsonView mesh) {
                const auto primitives = GltfJson::ReadObjects(mesh, "primitives");
                if (!primitives) {
                    return std::unexpected(primitives.error());
                }
                Vector<SourcePrimitive> result;
                for (const JsonView primitive : *primitives) {
                    const auto mode = GltfJson::FindUint(primitive, "mode");
                    const auto attributes = GltfJson::FindObject(primitive, "attributes");
                    const auto material = GltfJson::FindIndex(primitive, "material", _model.materials.size());
                    if (!mode || !attributes || !material) {
                        return std::unexpected(!mode ? mode.error() : !attributes ? attributes.error() : material.error());
                    }
                    if (mode->value_or(kTrianglesMode) != kTrianglesMode || !*attributes || !(*attributes)->Find(kPositionAttribute)) {
                        continue;
                    }
                    if (primitive.Find("targets")) {
                        Warn("morph targets are not in the levels of detail");
                    }
                    SourcePrimitive& source = result.emplace_back();
                    source.json = primitive;
                    source.attributes = **attributes;
                    source.cards = *material ? ModelCardsOf(_model.materials[**material]) : ModelCards::None;
                    if (auto read = ReadGeometry(source); !read) {
                        return std::unexpected(std::move(read.error()));
                    }
                }
                return result;
            }

            std::expected<void, String> ReadGeometry(SourcePrimitive& source) const {
                Vector<float> floats;
                if (auto read = ReadMember(source.attributes, kPositionAttribute, floats); !read) {
                    return read;
                }
                ToVectors(floats, source.positions);
                if (auto read = ReadMember(source.attributes, "NORMAL", floats); !read) {
                    return read;
                }
                ToVectors(floats, source.normals);
                if (auto read = ReadMember(source.attributes, "TEXCOORD_0", floats); !read) {
                    return read;
                }
                ToVectors(floats, source.uvs);

                Vector<uint32_t> joints;
                if (auto read = ReadMember(source.attributes, "JOINTS_0", joints); !read) {
                    return read;
                }
                if (auto read = ReadMember(source.attributes, "WEIGHTS_0", floats); !read) {
                    return read;
                }
                source.influences.resize(std::min(joints.size(), floats.size()) / kInfluencesPerVertex);
                for (size_t i = 0; i < source.influences.size(); ++i) {
                    for (size_t slot = 0; slot < kInfluencesPerVertex; ++slot) {
                        const size_t at = i * kInfluencesPerVertex + slot;
                        source.influences[i].weights[slot] = floats[at];
                        source.influences[i].joints[slot] = static_cast<uint8_t>(std::min<uint32_t>(joints[at], std::numeric_limits<uint8_t>::max()));
                    }
                }

                if (auto read = ReadMember(source.json, "indices", source.indices); !read) {
                    return read;
                }
                if (!source.json.Find("indices")) {
                    source.indices.resize(source.positions.size());
                    for (uint32_t i = 0; i < source.indices.size(); ++i) {
                        source.indices[i] = i;
                    }
                }
                return {};
            }

            std::expected<void, String> WritePrimitive(JsonWriter& writer, const SourcePrimitive& source, const ModelReducedMesh& level) {
                writer.BeginObject();
                writer.Key("attributes");
                writer.BeginObject();
                String scratch;
                for (const JsonMember member : source.attributes.Members()) {
                    const StringView name = DecodedJsonText(member.key, scratch);
                    const std::expected<Optional<uint32_t>, String> accessor =
                        name == kPositionAttribute ? AddPositions(level.positions) : AddAttribute(member.value, source.positions.size(), level.vertices);
                    if (!accessor) {
                        return std::unexpected(accessor.error());
                    }
                    if (*accessor) {
                        writer.Member(name, **accessor);
                    } else {
                        // The name is the file's
                        Warn(Format("the attribute '{}' cannot be read and is not in the levels of detail", UIText::Excerpt(name)));
                    }
                }
                writer.EndObject();

                const auto indices = AddIndices(level.indices, level.vertices.size());
                if (!indices) {
                    return std::unexpected(indices.error());
                }
                writer.Member("indices", *indices);
                CopyMember(writer, source.json, "material");
                CopyMember(writer, source.json, "extras");
                // Of the extensions of a primitive only the material variants hold for other geometry
                const Optional<JsonView> extensions = source.json.Find("extensions");
                if (const Optional<JsonView> variants = extensions ? extensions->Find("KHR_materials_variants") : Optional<JsonView>{}) {
                    writer.Key("extensions");
                    writer.BeginObject();
                    writer.Key("KHR_materials_variants");
                    WriteJson(writer, *variants);
                    writer.EndObject();
                }
                writer.EndObject();
                return {};
            }

            std::expected<Optional<uint32_t>, String> AddPositions(const Vector<Vec3>& positions) {
                constexpr uint32_t kStride = sizeof(Vec3);
                static_assert(kStride == 3 * sizeof(float));
                const auto view = _added->AddView(positions.size() * kStride, kStride, kArrayBuffer);
                if (!view) {
                    return std::unexpected(view.error());
                }
                std::memcpy(view->data, positions.data(), positions.size() * kStride);

                Vec3 low = positions.front();
                Vec3 high = low;
                for (const Vec3& p : positions) {
                    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
                }
                String json;
                JsonWriter writer(json);
                writer.BeginObject();
                writer.Member("bufferView", view->index);
                writer.Member("componentType", kFloat);
                writer.Member("count", positions.size());
                writer.Member("type", "VEC3");
                for (const auto& [key, corner] : {MakePair(StringView("min"), low), MakePair(StringView("max"), high)}) {
                    writer.Key(key);
                    writer.BeginArray();
                    // As doubles: a validator compares the bounds with the floats of the data exactly
                    writer.Value(double{corner.x});
                    writer.Value(double{corner.y});
                    writer.Value(double{corner.z});
                    writer.EndArray();
                }
                writer.EndObject();
                return Optional<uint32_t>{_added->AddAccessor(std::move(json))};
            }

            /// The elements of the accessor @p value names for @p vertices, as they are; none when it cannot be read for @p vertexCount vertices
            std::expected<Optional<uint32_t>, String> AddAttribute(JsonView value, size_t vertexCount, const Vector<uint32_t>& vertices) {
                const Optional<uint64_t> index = value.AsUint64();
                if (!index || *index >= _accessors.size()) {
                    return Optional<uint32_t>{};
                }
                const auto source = _buffers.Open(static_cast<uint32_t>(*index));
                if (!source || source->count != vertexCount) {
                    return Optional<uint32_t>{};
                }
                const uint32_t size = source->ElementSize();
                // glTF asks for a multiple of four from a vertex attribute
                const uint32_t stride = static_cast<uint32_t>((size + kViewAlignment - 1) / kViewAlignment * kViewAlignment);
                const auto view = _added->AddView(vertices.size() * stride, stride, kArrayBuffer);
                if (!view) {
                    return std::unexpected(view.error());
                }
                for (size_t i = 0; i < vertices.size(); ++i) {
                    std::memcpy(view->data + i * stride, source->data + size_t{vertices[i]} * source->stride, size);
                }

                String json;
                JsonWriter writer(json);
                writer.BeginObject();
                writer.Member("bufferView", view->index);
                CopyMember(writer, _accessors[*index], "componentType");
                writer.Member("count", vertices.size());
                CopyMember(writer, _accessors[*index], "type");
                CopyMember(writer, _accessors[*index], "normalized");
                writer.EndObject();
                return Optional<uint32_t>{_added->AddAccessor(std::move(json))};
            }

            /// In the narrowest type that holds them: the largest number of a type is no index in glTF
            std::expected<uint32_t, String> AddIndices(const Vector<uint32_t>& indices, size_t vertexCount) {
                const uint32_t type = vertexCount <= std::numeric_limits<uint8_t>::max() ? kUnsignedByte : vertexCount <= std::numeric_limits<uint16_t>::max() ? kUnsignedShort : kUnsignedInt;
                const size_t size = type == kUnsignedByte ? sizeof(uint8_t) : type == kUnsignedShort ? sizeof(uint16_t) : sizeof(uint32_t);
                const auto view = _added->AddView(indices.size() * size, 0, kElementArrayBuffer);
                if (!view) {
                    return std::unexpected(view.error());
                }
                for (size_t i = 0; i < indices.size(); ++i) {
                    // Little-endian (GlbContainer.cpp holds it), so the low bytes of an index are the narrower number
                    std::memcpy(view->data + i * size, &indices[i], size);
                }

                String json;
                JsonWriter writer(json);
                writer.BeginObject();
                writer.Member("bufferView", view->index);
                writer.Member("componentType", type);
                writer.Member("count", indices.size());
                writer.Member("type", "SCALAR");
                writer.EndObject();
                return _added->AddAccessor(std::move(json));
            }

            /// Level 0 with the list of its levels and their screen sizes
            void WriteNodeWithLevels(JsonWriter& writer, JsonView node, const Vector<uint32_t>& levels) {
                const Optional<JsonView> extensions = node.Find("extensions");
                const Optional<JsonView> extras = node.Find("extras");
                // Whatever else an application put into `extras` stays, and then there is no room for the sizes
                const bool takesCoverage = !extras || extras->IsObject();

                writer.BeginObject();
                if (takesCoverage) {
                    WriteJsonMembers(writer, node, {"extensions", "extras"});
                } else {
                    WriteJsonMembers(writer, node, {"extensions"});
                }
                writer.Key("extensions");
                writer.BeginObject();
                if (extensions) {
                    WriteJsonMembers(writer, *extensions, {kGltfLodExtension});
                }
                writer.Key(kGltfLodExtension);
                writer.BeginObject();
                WriteIndices(writer, "ids", levels);
                writer.EndObject();
                writer.EndObject();
                if (takesCoverage) {
                    writer.Key("extras");
                    writer.BeginObject();
                    if (extras) {
                        WriteJsonMembers(writer, *extras, {kGltfCoverageKey});
                    }
                    writer.Key(kGltfCoverageKey);
                    writer.BeginArray();
                    for (size_t i = 0; i < levels.size(); ++i) {
                        writer.Value(_settings.screenSizes[i]);
                    }
                    // A list that ends early still goes down to where the model was asked to go
                    writer.Value(_settings.screenSizes.back());
                    writer.EndArray();
                    writer.EndObject();
                } else {
                    Warn("a node whose extras is not an object takes the engine's default screen sizes");
                }
                writer.EndObject();
            }

            /// The list @p key: what the file had, then @p added
            static void WriteList(JsonWriter& writer, StringView key, const Vector<JsonView>& items, const Vector<String>& added) {
                writer.Key(key);
                writer.BeginArray();
                for (const JsonView item : items) {
                    WriteJson(writer, item);
                }
                for (const String& item : added) {
                    writer.Raw(item);
                }
                writer.EndArray();
            }

            Vector<uint8_t> WriteFile() {
                String json;
                JsonWriter writer(json);
                writer.BeginObject();
                WriteJsonMembers(writer, _document, {"asset", "nodes", "meshes", "accessors", "bufferViews", "buffers", "extensionsUsed"});
                WriteGltfLodAsset(writer, _document.Find("asset"), {_nodes.size(), _meshes.size(), _accessors.size(), _views.size(), _added->SourceBytes()});

                writer.Key("nodes");
                writer.BeginArray();
                for (size_t i = 0; i < _nodes.size(); ++i) {
                    if (_levelsOfNode[i].empty()) {
                        WriteJson(writer, _nodes[i]);
                    } else {
                        WriteNodeWithLevels(writer, _nodes[i], _levelsOfNode[i]);
                    }
                }
                for (const String& node : _added->nodes) {
                    writer.Raw(node);
                }
                writer.EndArray();

                WriteList(writer, "meshes", _meshes, _added->meshes);
                WriteList(writer, "accessors", _accessors, _added->accessors);
                WriteList(writer, "bufferViews", _views, _added->views);

                writer.Key("buffers");
                writer.BeginArray();
                writer.BeginObject();
                WriteJsonMembers(writer, _buffer, {"byteLength"});
                writer.Member("byteLength", _added->Binary().size());
                writer.EndObject();
                writer.EndArray();

                writer.Key("extensionsUsed");
                writer.BeginArray();
                bool isListed = false;
                if (const Optional<JsonView> used = _document.Find("extensionsUsed")) {
                    for (const JsonView name : used->Items()) {
                        isListed = isListed || name.TextEquals(kGltfLodExtension);
                        WriteJson(writer, name);
                    }
                }
                if (!isListed) {
                    writer.Value(kGltfLodExtension);
                }
                writer.EndArray();
                writer.EndObject();

                GlbChunks chunks;
                chunks.json = json;
                chunks.binary = _added->Binary();
                chunks.others = _chunks.others;
                return JoinGlb(chunks);
            }

            const JsonView _document;
            const GlbChunks& _chunks;
            const GltfBuffers& _buffers;
            const ModelData& _model;
            const ModelLodSettings& _settings;
            Vector<JsonView> _nodes;
            Vector<JsonView> _meshes;
            Vector<JsonView> _accessors;
            Vector<JsonView> _views;
            JsonView _buffer;
            Vector<Vector<uint32_t>> _levelsOfNode;  ///< the new nodes of each node's levels
            Optional<Appended> _added;
        };

        bool HasLowerLevels(const ModelData& model) {
            for (const ModelNode& node : model.nodes) {
                if (node.isLowerLevel) {
                    return true;
                }
            }
            return false;
        }

        /// The warning of what `replace` took out
        String DescribeStrip(const GltfLodStrip& stripped) {
            if (stripped.lists == 0) {
                return String("its record of levels of detail did not fit the file and was removed");
            }
            return Format("removed levels of detail that were not made here, listed by {} nodes: {} level nodes draw nothing now, their meshes stay in the file unused", stripped.lists,
                          stripped.hidden);
        }

    }  // namespace

    std::expected<void, String> CheckModelLodSettings(const ModelLodSettings& settings) {
        if (const auto resolved = Resolve(settings); !resolved) {
            return std::unexpected(resolved.error());
        }
        return {};
    }

    bool HasModelLodsMadeElsewhere(Span<const uint8_t> bytes) {
        const auto cut = CutGltfLods(bytes);
        // A record that holds names every level there is
        if (!cut || cut->has_value()) {
            return !cut;
        }
        const auto model = ImportGlb(bytes);
        return model && HasLowerLevels(*model);
    }

    std::expected<ModelLodFile, String> MakeModelLods(Span<const uint8_t> bytes, const ModelLodSettings& settings) {
        const auto resolved = Resolve(settings);
        if (!resolved) {
            return std::unexpected(resolved.error());
        }
        if (bytes.size() > kMaxSourceBytes) {
            return std::unexpected(Format("the file is over {} bytes: too large to write again", kMaxSourceBytes));
        }
        auto model = ImportGlb(bytes);
        if (!model) {
            return std::unexpected(std::move(model.error()));
        }
        // Levels made here come off first; whatever levels are left, or a record that does not hold, are someone else's doing
        auto cut = CutGltfLods(bytes);
        if (!cut && !settings.replace) {
            return std::unexpected(Format("{}{}", cut.error(), kReplaceHint));
        }
        const bool isCut = cut && cut->has_value();
        Vector<uint8_t> source = isCut ? std::move(**cut) : Vector<uint8_t>(bytes.begin(), bytes.end());
        if (isCut) {
            model = ImportGlb({source.data(), source.size()});
            if (!model) {
                return std::unexpected(std::move(model.error()));
            }
        }

        ModelLodFile result;
        if (!cut || HasLowerLevels(*model)) {
            if (!settings.replace) {
                return std::unexpected(Format("it has levels of detail already, and they were not made here{}", kReplaceHint));
            }
            auto stripped = StripGltfLods({source.data(), source.size()});
            if (!stripped) {
                return std::unexpected(std::move(stripped.error()));
            }
            source = std::move(stripped->bytes);
            model = ImportGlb({source.data(), source.size()});
            if (!model) {
                return std::unexpected(std::move(model.error()));
            }
            result.warnings.push_back(DescribeStrip(*stripped));
        }

        if (*resolved->levels == 1) {
            result.levels = CountModelLevels(*model);
            result.bytes = std::move(source);
            return result;
        }

        JsonTape tape;
        const auto chunks = GltfJson::ParseDocument({source.data(), source.size()}, tape);
        if (!chunks) {
            return std::unexpected(chunks.error());
        }
        const JsonView document(tape, 0);
        const auto buffers = GltfBuffers::Create(document, chunks->binary);
        if (!buffers) {
            return std::unexpected(buffers.error());
        }
        LevelMaker maker(document, *chunks, *buffers, *model, *resolved);
        auto made = maker.Run();
        if (!made) {
            return std::unexpected(std::move(made.error()));
        }
        // The limits of a model hold for the levels too, and a scaled card can leave the range of a float
        const auto levelled = ImportGlb({made->data(), made->size()});
        if (!levelled) {
            return std::unexpected(levelled.error());
        }
        // A reference that led nowhere now leads into what was added, and then the levels could not come off again
        if (const auto removable = CutGltfLods({made->data(), made->size()}); !removable) {
            return std::unexpected(String("it has a reference that leads nowhere, so its levels could not be taken off again"));
        }
        result.bytes = std::move(*made);
        result.levels = CountModelLevels(*levelled);
        for (String& warning : maker.warnings) {
            result.warnings.push_back(std::move(warning));
        }
        return result;
    }

}  // namespace BECore
