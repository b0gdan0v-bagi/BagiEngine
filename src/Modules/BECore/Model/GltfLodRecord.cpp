#include "GltfLodRecord.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Model/GlbContainer.h>
#include <BECore/Model/GltfJson.h>
#include <BECore/Model/GltfLods.h>

namespace BECore {

    namespace {

        constexpr StringView kRecordNodes = "nodes";
        constexpr StringView kRecordMeshes = "meshes";
        constexpr StringView kRecordAccessors = "accessors";
        constexpr StringView kRecordViews = "bufferViews";
        constexpr StringView kRecordBinary = "binaryLength";

        /// Whether the member @p key of @p object is absent or an index below @p limit
        bool IsBelow(JsonView object, StringView key, size_t limit) {
            const Optional<JsonView> value = object.Find(key);
            if (!value) {
                return true;
            }
            const Optional<uint64_t> index = value->AsUint64();
            return index && *index < limit;
        }

        /// Whether every item of the array, or every member of the object, @p list is an index below @p limit
        bool AreBelow(const Optional<JsonView>& list, size_t limit) {
            const auto isBelow = [limit](JsonView value) {
                const Optional<uint64_t> index = value.AsUint64();
                return index && *index < limit;
            };
            if (!list) {
                return true;
            }
            for (const JsonView item : list->Items()) {
                if (!isBelow(item)) {
                    return false;
                }
            }
            for (const JsonMember member : list->Members()) {
                if (!isBelow(member.value)) {
                    return false;
                }
            }
            return true;
        }

        /// Marks in @p used, whose entries stand for the indices from @p first, the one @p value names. An index below @p first is not marked;
        /// false for what is no index of the list
        bool Mark(JsonView value, size_t first, Vector<uint8_t>& used) {
            const Optional<uint64_t> index = value.AsUint64();
            if (!index || *index >= first + used.size()) {
                return false;
            }
            if (*index >= first) {
                used[*index - first] = 1;
            }
            return true;
        }

        bool AreAllSet(const Vector<uint8_t>& used) {
            for (const uint8_t isUsed : used) {
                if (isUsed == 0) {
                    return false;
                }
            }
            return true;
        }

        bool HasOtherMembers(JsonView object, StringView key) {
            for (const JsonMember member : object.Members()) {
                if (!member.key.TextEquals(key)) {
                    return true;
                }
            }
            return false;
        }

        /// The ids of `MSFT_lod` of @p node, none when it has none
        Optional<JsonView> LevelsOf(JsonView node) {
            const Optional<JsonView> extensions = node.Find("extensions");
            const Optional<JsonView> lod = extensions ? extensions->Find(kGltfLodExtension) : Optional<JsonView>{};
            const Optional<JsonView> ids = lod ? lod->Find("ids") : Optional<JsonView>{};
            return ids && ids->Size() != 0 ? ids : Optional<JsonView>{};
        }

        /// The lists of one document with a record, held against it
        class LevelCut {
        public:
            explicit LevelCut(JsonView document) : _document(document) {}

            std::expected<void, String> Read() {
                const struct {
                    StringView key;
                    Vector<JsonView>& list;
                } lists[] = {{"nodes", _nodes}, {"meshes", _meshes}, {"accessors", _accessors}, {"bufferViews", _views}, {"buffers", _buffers}};
                for (const auto& [key, list] : lists) {
                    auto read = GltfJson::ReadObjects(_document, key);
                    if (!read) {
                        return std::unexpected(std::move(read.error()));
                    }
                    list = std::move(*read);
                }
                return {};
            }

            /// The numbers of @p record, each within what the file holds now
            std::expected<void, String> ReadRecord(JsonView record, size_t binarySize) {
                size_t length = 0;
                if (!_buffers.empty()) {
                    const auto read = GltfJson::FindUint(_buffers.front(), "byteLength");
                    length = read && *read ? std::min<size_t>(**read, binarySize) : 0;
                }
                const struct {
                    StringView key;
                    size_t& value;
                    size_t limit;
                } numbers[] = {{kRecordNodes, _record.nodes, _nodes.size()},
                               {kRecordMeshes, _record.meshes, _meshes.size()},
                               {kRecordAccessors, _record.accessors, _accessors.size()},
                               {kRecordViews, _record.bufferViews, _views.size()},
                               {kRecordBinary, _record.binaryLength, length}};
                for (const auto& [key, value, limit] : numbers) {
                    const auto read = GltfJson::FindUint(record, key);
                    if (!read || !*read || **read > limit) {
                        return std::unexpected(Format("the record of its levels of detail does not fit the file: '{}'", key));
                    }
                    value = **read;
                }
                return {};
            }

            /// Whether what is past the record's numbers is the levels and their data, and nothing that stays refers to any of it
            [[nodiscard]] bool IsUntouched() const {
                return AreNodesUntouched() && AreUsersOfNodesKept() && AreMeshDataUntouched() && AreViewsUntouched();
            }

            [[nodiscard]] Vector<uint8_t> Write(const GlbChunks& source) const {
                String json;
                JsonWriter writer(json);
                writer.BeginObject();
                WriteJsonMembers(writer, _document, {"asset", "nodes", "meshes", "accessors", "bufferViews", "buffers", "extensionsUsed"});
                WriteAsset(writer);

                writer.Key("nodes");
                writer.BeginArray();
                for (size_t i = 0; i < _record.nodes; ++i) {
                    if (LevelsOf(_nodes[i])) {
                        WriteNode(writer, _nodes[i]);
                    } else {
                        WriteJson(writer, _nodes[i]);
                    }
                }
                writer.EndArray();
                WriteList(writer, "meshes", _meshes, _record.meshes);
                WriteList(writer, "accessors", _accessors, _record.accessors);
                WriteList(writer, "bufferViews", _views, _record.bufferViews);
                if (!_buffers.empty()) {
                    writer.Key("buffers");
                    writer.BeginArray();
                    writer.BeginObject();
                    WriteJsonMembers(writer, _buffers.front(), {"byteLength"});
                    writer.Member("byteLength", _record.binaryLength);
                    writer.EndObject();
                    writer.EndArray();
                }
                WriteExtensionsUsed(writer);
                writer.EndObject();

                GlbChunks chunks;
                chunks.json = json;
                chunks.binary = Span<const uint8_t>(source.binary.data(), _record.binaryLength);
                chunks.others = source.others;
                return JoinGlb(chunks);
            }

        private:
            /// Every node past the record is listed as a level, is one of the appended meshes with nothing below it, and no node that stays
            /// lists, parents or shows anything that goes
            [[nodiscard]] bool AreNodesUntouched() const {
                Vector<uint8_t> isListed(_nodes.size() - _record.nodes, 0);
                for (size_t i = 0; i < _record.nodes; ++i) {
                    if (!IsBelow(_nodes[i], "mesh", _record.meshes) || !AreBelow(_nodes[i].Find("children"), _record.nodes)) {
                        return false;
                    }
                    const Optional<JsonView> levels = LevelsOf(_nodes[i]);
                    if (!levels) {
                        continue;
                    }
                    for (const JsonView level : levels->Items()) {
                        const Optional<uint64_t> index = level.AsUint64();
                        if (!index || *index < _record.nodes || !Mark(level, _record.nodes, isListed)) {
                            return false;
                        }
                    }
                }
                Vector<uint8_t> isShown(_meshes.size() - _record.meshes, 0);
                for (size_t i = _record.nodes; i < _nodes.size(); ++i) {
                    const Optional<JsonView> mesh = _nodes[i].Find("mesh");
                    const Optional<uint64_t> index = mesh ? mesh->AsUint64() : Optional<uint64_t>{};
                    if (_nodes[i].Find("children") || !index || *index < _record.meshes || !Mark(*mesh, _record.meshes, isShown)) {
                        return false;
                    }
                }
                return AreAllSet(isListed) && AreAllSet(isShown);
            }

            /// The scenes, skins and animations name no node that goes, and no accessor that goes
            [[nodiscard]] bool AreUsersOfNodesKept() const {
                const auto scenes = GltfJson::ReadObjects(_document, "scenes");
                const auto skins = GltfJson::ReadObjects(_document, "skins");
                const auto animations = GltfJson::ReadObjects(_document, "animations");
                if (!scenes || !skins || !animations) {
                    return false;
                }
                for (const JsonView scene : *scenes) {
                    if (!AreBelow(scene.Find("nodes"), _record.nodes)) {
                        return false;
                    }
                }
                for (const JsonView skin : *skins) {
                    if (!AreBelow(skin.Find("joints"), _record.nodes) || !IsBelow(skin, "skeleton", _record.nodes) || !IsBelow(skin, "inverseBindMatrices", _record.accessors)) {
                        return false;
                    }
                }
                for (const JsonView animation : *animations) {
                    const auto channels = GltfJson::ReadObjects(animation, "channels");
                    const auto samplers = GltfJson::ReadObjects(animation, "samplers");
                    if (!channels || !samplers) {
                        return false;
                    }
                    for (const JsonView channel : *channels) {
                        const Optional<JsonView> target = channel.Find("target");
                        if (target && !IsBelow(*target, "node", _record.nodes)) {
                            return false;
                        }
                    }
                    for (const JsonView sampler : *samplers) {
                        if (!IsBelow(sampler, "input", _record.accessors) || !IsBelow(sampler, "output", _record.accessors)) {
                            return false;
                        }
                    }
                }
                return true;
            }

            /// The meshes that stay use only accessors that stay, and every accessor that goes is one of a mesh that goes
            [[nodiscard]] bool AreMeshDataUntouched() const {
                Vector<uint8_t> isUsed(_accessors.size() - _record.accessors, 0);
                for (size_t i = 0; i < _meshes.size(); ++i) {
                    const auto primitives = GltfJson::ReadObjects(_meshes[i], "primitives");
                    if (!primitives) {
                        return false;
                    }
                    for (const JsonView primitive : *primitives) {
                        const Optional<JsonView> attributes = primitive.Find("attributes");
                        const Optional<JsonView> indices = primitive.Find("indices");
                        if (i < _record.meshes) {
                            if (!AreBelow(attributes, _record.accessors) || !IsBelow(primitive, "indices", _record.accessors)) {
                                return false;
                            }
                            const auto targets = GltfJson::ReadObjects(primitive, "targets");
                            if (!targets) {
                                return false;
                            }
                            for (const JsonView target : *targets) {
                                if (!AreBelow(Optional<JsonView>{target}, _record.accessors)) {
                                    return false;
                                }
                            }
                            continue;
                        }
                        if (indices && !Mark(*indices, _record.accessors, isUsed)) {
                            return false;
                        }
                        if (!attributes) {
                            return false;
                        }
                        for (const JsonMember member : attributes->Members()) {
                            if (!Mark(member.value, _record.accessors, isUsed)) {
                                return false;
                            }
                        }
                    }
                }
                return AreAllSet(isUsed);
            }

            /// The accessors and images that stay use only views that stay, which lie in the bytes that stay; the others hold the added ones
            [[nodiscard]] bool AreViewsUntouched() const {
                Vector<uint8_t> isUsed(_views.size() - _record.bufferViews, 0);
                for (size_t i = 0; i < _accessors.size(); ++i) {
                    const Optional<JsonView> view = _accessors[i].Find("bufferView");
                    if (i >= _record.accessors) {
                        if (!view || !Mark(*view, _record.bufferViews, isUsed)) {
                            return false;
                        }
                        continue;
                    }
                    if (!IsBelow(_accessors[i], "bufferView", _record.bufferViews)) {
                        return false;
                    }
                    const Optional<JsonView> sparse = _accessors[i].Find("sparse");
                    for (const StringView part : {StringView("indices"), StringView("values")}) {
                        const Optional<JsonView> data = sparse ? sparse->Find(part) : Optional<JsonView>{};
                        if (data && !IsBelow(*data, "bufferView", _record.bufferViews)) {
                            return false;
                        }
                    }
                }
                const auto images = GltfJson::ReadObjects(_document, "images");
                if (!images) {
                    return false;
                }
                for (const JsonView image : *images) {
                    if (!IsBelow(image, "bufferView", _record.bufferViews)) {
                        return false;
                    }
                }
                for (size_t i = 0; i < _views.size(); ++i) {
                    const auto offset = GltfJson::FindUint(_views[i], "byteOffset");
                    const auto length = GltfJson::FindUint(_views[i], "byteLength");
                    if (!offset || !length) {
                        return false;
                    }
                    const uint64_t begin = offset->value_or(0);
                    if (i < _record.bufferViews ? begin + length->value_or(0) > _record.binaryLength : begin < _record.binaryLength) {
                        return false;
                    }
                }
                return AreAllSet(isUsed);
            }

            /// Without the record, and without `extras` when it held nothing else
            void WriteAsset(JsonWriter& writer) const {
                const Optional<JsonView> asset = _document.Find("asset");
                if (!asset) {
                    return;
                }
                writer.Key("asset");
                writer.BeginObject();
                WriteJsonMembers(writer, *asset, {"extras"});
                const Optional<JsonView> extras = asset->Find("extras");
                if (extras && HasOtherMembers(*extras, kGltfLodRecordKey)) {
                    writer.Key("extras");
                    writer.BeginObject();
                    WriteJsonMembers(writer, *extras, {kGltfLodRecordKey});
                    writer.EndObject();
                }
                writer.EndObject();
            }

            /// A node of level 0 without its list and screen sizes
            static void WriteNode(JsonWriter& writer, JsonView node) {
                writer.BeginObject();
                WriteJsonMembers(writer, node, {"extensions", "extras"});
                const Optional<JsonView> extensions = node.Find("extensions");
                if (extensions && HasOtherMembers(*extensions, kGltfLodExtension)) {
                    writer.Key("extensions");
                    writer.BeginObject();
                    WriteJsonMembers(writer, *extensions, {kGltfLodExtension});
                    writer.EndObject();
                }
                const Optional<JsonView> extras = node.Find("extras");
                if (extras && !extras->IsObject()) {
                    writer.Key("extras");
                    WriteJson(writer, *extras);
                } else if (extras && HasOtherMembers(*extras, kGltfCoverageKey)) {
                    writer.Key("extras");
                    writer.BeginObject();
                    WriteJsonMembers(writer, *extras, {kGltfCoverageKey});
                    writer.EndObject();
                }
                writer.EndObject();
            }

            /// The first @p count items; glTF has no empty list
            static void WriteList(JsonWriter& writer, StringView key, const Vector<JsonView>& items, size_t count) {
                if (count == 0) {
                    return;
                }
                writer.Key(key);
                writer.BeginArray();
                for (size_t i = 0; i < count; ++i) {
                    WriteJson(writer, items[i]);
                }
                writer.EndArray();
            }

            void WriteExtensionsUsed(JsonWriter& writer) const {
                const Optional<JsonView> used = _document.Find("extensionsUsed");
                if (!used) {
                    return;
                }
                bool hasOthers = false;
                for (const JsonView name : used->Items()) {
                    hasOthers = hasOthers || !name.TextEquals(kGltfLodExtension);
                }
                if (!hasOthers) {
                    return;
                }
                writer.Key("extensionsUsed");
                writer.BeginArray();
                for (const JsonView name : used->Items()) {
                    if (!name.TextEquals(kGltfLodExtension)) {
                        WriteJson(writer, name);
                    }
                }
                writer.EndArray();
            }

            const JsonView _document;
            GltfLodRecord _record;
            Vector<JsonView> _nodes;
            Vector<JsonView> _meshes;
            Vector<JsonView> _accessors;
            Vector<JsonView> _views;
            Vector<JsonView> _buffers;
        };

    }  // namespace

    void WriteGltfLodAsset(JsonWriter& writer, Optional<JsonView> asset, const GltfLodRecord& record) {
        writer.Key("asset");
        writer.BeginObject();
        if (asset) {
            WriteJsonMembers(writer, *asset, {"extras"});
        } else {
            writer.Member("version", "2.0");
        }
        writer.Key("extras");
        writer.BeginObject();
        if (const Optional<JsonView> extras = asset ? asset->Find("extras") : Optional<JsonView>{}) {
            WriteJsonMembers(writer, *extras, {kGltfLodRecordKey});
        }
        writer.Key(kGltfLodRecordKey);
        writer.BeginObject();
        writer.Member(kRecordNodes, record.nodes);
        writer.Member(kRecordMeshes, record.meshes);
        writer.Member(kRecordAccessors, record.accessors);
        writer.Member(kRecordViews, record.bufferViews);
        writer.Member(kRecordBinary, record.binaryLength);
        writer.EndObject();
        writer.EndObject();
        writer.EndObject();
    }

    std::expected<Optional<Vector<uint8_t>>, String> CutGltfLods(Span<const uint8_t> bytes) {
        JsonTape tape;
        const auto chunks = GltfJson::ParseDocument(bytes, tape);
        if (!chunks) {
            return std::unexpected(chunks.error());
        }
        const JsonView document(tape, 0);
        const Optional<JsonView> asset = document.Find("asset");
        const Optional<JsonView> extras = asset ? asset->Find("extras") : Optional<JsonView>{};
        const Optional<JsonView> record = extras ? extras->Find(kGltfLodRecordKey) : Optional<JsonView>{};
        if (!record) {
            return Optional<Vector<uint8_t>>{};
        }

        LevelCut cut(document);
        if (auto read = cut.Read(); !read) {
            return std::unexpected(std::move(read.error()));
        }
        if (auto read = cut.ReadRecord(*record, chunks->binary.size()); !read) {
            return std::unexpected(std::move(read.error()));
        }
        if (!cut.IsUntouched()) {
            return std::unexpected(String("it changed since its levels of detail were made, so they are left as they are"));
        }
        return Optional<Vector<uint8_t>>{cut.Write(*chunks)};
    }

}  // namespace BECore
