#include "GltfLayout.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Model/GltfJson.h>
#include <BECore/Model/GltfSkeleton.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/UI/UITidyMessage.h>

namespace BECore {

    namespace {

        constexpr StringView kLightsExtension = "KHR_lights_punctual";
        constexpr float kDegreesPerRadian = 180.0f / std::numbers::pi_v<float>;
        constexpr float kMaxOuterConeAngle = std::numbers::pi_v<float> / 2.0f;

        /// A camera or a light of the file, read once however many nodes name it: its value, or why the nodes go without it
        template <typename T>
        struct Entry {
            Optional<T> value;
            StringView skipReason;  ///< a literal; empty when `value` is set
        };

        template <typename T>
        std::expected<Entry<T>, String> Skip(StringView reason) {
            return Entry<T>{{}, reason};
        }

        std::expected<Entry<LayoutCamera>, String> ReadCamera(JsonView source) {
            const Optional<JsonView> type = source.Find("type");
            if (type && !type->IsString()) {
                return std::unexpected(String("'type' is not a string"));
            }
            if (!type || !type->TextEquals("perspective")) {
                return Skip<LayoutCamera>("only a perspective camera is read");
            }
            const auto perspective = GltfJson::FindObject(source, "perspective");
            if (!perspective) {
                return std::unexpected(perspective.error());
            }
            if (!*perspective) {
                return Skip<LayoutCamera>("the camera has no 'perspective'");
            }
            const JsonView numbers = **perspective;
            const auto yfov = GltfJson::ReadFloat(numbers, "yfov", 0.0f);
            const auto znear = GltfJson::ReadFloat(numbers, "znear", 0.0f);
            const auto zfar = GltfJson::ReadFloat(numbers, "zfar", 0.0f);
            for (const auto* member : {&yfov, &znear, &zfar}) {
                if (!*member) {
                    return std::unexpected(member->error());
                }
            }
            LayoutCamera camera;
            camera.fovYDegrees = *yfov * kDegreesPerRadian;
            camera.nearPlane = *znear;
            if (numbers.Find("zfar")) {
                camera.farPlane = *zfar;
            }
            if (!(camera.fovYDegrees > 0.0f && camera.fovYDegrees < 180.0f)) {
                return Skip<LayoutCamera>("the camera's 'yfov' is not between 0 and pi");
            }
            if (!(camera.nearPlane > 0.0f) || (camera.farPlane && !(*camera.farPlane > camera.nearPlane))) {
                return Skip<LayoutCamera>("the camera's planes are not 0 < 'znear' < 'zfar'");
            }
            return Entry<LayoutCamera>{camera, {}};
        }

        std::expected<Entry<LayoutLight>, String> ReadLight(JsonView source) {
            const Optional<JsonView> type = source.Find("type");
            if (type && !type->IsString()) {
                return std::unexpected(String("'type' is not a string"));
            }
            LayoutLight light;
            if (type && type->TextEquals("directional")) {
                light.type = LayoutLightType::Directional;
            } else if (type && type->TextEquals("point")) {
                light.type = LayoutLightType::Point;
            } else if (type && type->TextEquals("spot")) {
                light.type = LayoutLightType::Spot;
            } else {
                return Skip<LayoutLight>("only directional, point and spot lights are read");
            }

            Array<float, 3> color{1.0f, 1.0f, 1.0f};
            const auto readColor = GltfJson::FindFloats(source, "color", color);
            const auto intensity = GltfJson::ReadFloat(source, "intensity", light.intensity);
            const auto range = GltfJson::ReadFloat(source, "range", 0.0f);
            if (!readColor) {
                return std::unexpected(readColor.error());
            }
            for (const auto* member : {&intensity, &range}) {
                if (!*member) {
                    return std::unexpected(member->error());
                }
            }
            light.color = {color[0], color[1], color[2]};
            light.intensity = *intensity;
            if (source.Find("range")) {
                light.range = *range;
            }
            if (!(light.color.x >= 0.0f && light.color.y >= 0.0f && light.color.z >= 0.0f && light.intensity >= 0.0f)) {
                return Skip<LayoutLight>("the light's colour or intensity is below 0");
            }
            if (light.range && !(*light.range > 0.0f)) {
                return Skip<LayoutLight>("the light's 'range' is not above 0");
            }
            if (light.type != LayoutLightType::Spot) {
                return Entry<LayoutLight>{light, {}};
            }

            const auto spot = GltfJson::FindObject(source, "spot");
            if (!spot) {
                return std::unexpected(spot.error());
            }
            if (*spot) {
                const auto inner = GltfJson::ReadFloat(**spot, "innerConeAngle", light.innerConeAngle);
                const auto outer = GltfJson::ReadFloat(**spot, "outerConeAngle", light.outerConeAngle);
                for (const auto* member : {&inner, &outer}) {
                    if (!*member) {
                        return std::unexpected(member->error());
                    }
                }
                light.innerConeAngle = *inner;
                light.outerConeAngle = *outer;
            }
            if (!(light.innerConeAngle >= 0.0f && light.innerConeAngle <= light.outerConeAngle && light.outerConeAngle > 0.0f && light.outerConeAngle <= kMaxOuterConeAngle)) {
                return Skip<LayoutLight>("the spot's cone angles are not 0 <= inner <= outer <= pi / 2");
            }
            return Entry<LayoutLight>{light, {}};
        }

        /// Every item of the array @p key of @p object through @p read
        template <typename T, typename Read>
        std::expected<Vector<Entry<T>>, String> ReadEntries(JsonView object, StringView key, Read read) {
            const auto items = GltfJson::ReadObjects(object, key);
            if (!items) {
                return std::unexpected(items.error());
            }
            Vector<Entry<T>> entries;
            entries.reserve(items->size());
            for (size_t i = 0; i < items->size(); ++i) {
                auto entry = read((*items)[i]);
                if (!entry) {
                    return std::unexpected(Format("'{}' item {}: {}", key, i, entry.error()));
                }
                entries.push_back(*entry);
            }
            return entries;
        }

        /// The object `extensions.KHR_lights_punctual` of the document or of a node; none when there is none
        std::expected<Optional<JsonView>, String> FindLightsExtension(JsonView object) {
            const auto extensions = GltfJson::FindObject(object, "extensions");
            if (!extensions || !*extensions) {
                return extensions;
            }
            return GltfJson::FindObject(**extensions, kLightsExtension);
        }

        /// One flag per node of the file: a root of the default scene (`scenes[scene]`, else `scenes[0]`, else every root of the file)
        std::expected<Vector<uint8_t>, String> SelectSceneRoots(JsonView document, const Vector<Optional<uint32_t>>& parents) {
            const auto scenes = GltfJson::ReadObjects(document, "scenes");
            if (!scenes) {
                return std::unexpected(scenes.error());
            }
            const auto scene = GltfJson::FindIndex(document, "scene", scenes->size());
            if (!scene) {
                return std::unexpected(scene.error());
            }
            Vector<uint8_t> isRoot(parents.size(), scenes->empty() ? 1 : 0);
            if (scenes->empty()) {
                return isRoot;
            }
            const auto roots = GltfJson::ReadIndexList((*scenes)[scene->value_or(0)], "nodes", parents.size());
            if (!roots) {
                return std::unexpected(roots.error());
            }
            for (const uint32_t root : *roots) {
                if (parents[root]) {
                    return std::unexpected(Format("the scene starts at node {}, which has a parent", root));
                }
                isRoot[root] = 1;
            }
            return isRoot;
        }

        std::expected<String, String> ReadNodeName(JsonView source) {
            String name;
            if (const Optional<JsonView> member = source.Find("name"); member && !member->ReadText(name)) {
                return std::unexpected(String("'name' is not a string"));
            }
            if (name.empty()) {
                return std::unexpected(String("it has no name"));
            }
            if (name.size() > ReaderLimits::kMaxPoolStringBytes) {
                return std::unexpected(Format("its name is longer than {} bytes", ReaderLimits::kMaxPoolStringBytes));
            }
            if (HasControlCharacter(name)) {
                return std::unexpected(String("its name has a control character"));
            }
            return name;
        }

        std::expected<Optional<String>, String> ReadModelName(JsonView source) {
            // `extras` is free in glTF, so only the member read here has a kind to be wrong
            const Optional<JsonView> extras = source.Find("extras");
            const Optional<JsonView> member = extras && extras->IsObject() ? extras->Find("model") : Optional<JsonView>{};
            if (!member) {
                return Optional<String>{};
            }
            String model;
            if (!member->ReadText(model)) {
                return std::unexpected(String("'extras.model' is not a string"));
            }
            return Optional<String>{std::move(model)};
        }

        class LayoutReader {
        public:
            std::expected<LayoutData, String> Read(JsonView document) {
                const auto nodes = GltfJson::ReadObjects(document, "nodes");
                if (!nodes) {
                    return std::unexpected(nodes.error());
                }
                if (nodes->size() > kMaxLayoutNodes) {
                    return std::unexpected(Format("the file has {} nodes, and a layout holds at most {}", nodes->size(), kMaxLayoutNodes));
                }
                Vector<Optional<uint32_t>> parents(nodes->size());
                const auto order = OrderGltfNodes(*nodes, parents);
                if (!order) {
                    return std::unexpected(order.error());
                }
                const auto isRoot = SelectSceneRoots(document, parents);
                if (!isRoot) {
                    return std::unexpected(isRoot.error());
                }
                if (const auto read = ReadReferenced(document); !read) {
                    return std::unexpected(read.error());
                }

                Vector<Optional<uint32_t>> layoutIndex(nodes->size());
                Vector<size_t> depths;
                HashSet<String> names;
                for (const uint32_t source : *order) {
                    const Optional<uint32_t> parent = parents[source] ? layoutIndex[*parents[source]] : Optional<uint32_t>{};
                    if (parents[source] ? !parent : !(*isRoot)[source]) {
                        continue;
                    }
                    const size_t depth = parent ? depths[*parent] + 1 : 1;
                    if (depth > SceneNodePathLimits::kMaxSegments) {
                        return std::unexpected(Format("the tree is deeper than the {} nodes of a path", SceneNodePathLimits::kMaxSegments));
                    }
                    auto node = ReadNode((*nodes)[source]);
                    if (!node) {
                        return std::unexpected(Format("node {}: {}", source, node.error()));
                    }
                    if (!names.insert(node->name).second) {
                        return std::unexpected(Format("two nodes are named '{}'", UIText::Excerpt(node->name)));
                    }
                    node->parent = parent;
                    layoutIndex[source] = static_cast<uint32_t>(_layout.nodes.size());
                    depths.push_back(depth);
                    _layout.nodes.push_back(std::move(*node));
                }

                for (const StringView key : {StringView("skins"), StringView("animations")}) {
                    const Optional<JsonView> member = document.Find(key);
                    if (member && !member->IsArray()) {
                        return std::unexpected(Format("'{}' is not an array", key));
                    }
                    if (member && member->Size() > 0) {
                        _layout.skipped.push_back({{}, Format("the {} of the file are not read", key)});
                    }
                }
                return std::move(_layout);
            }

        private:
            /// What a node names by index
            std::expected<void, String> ReadReferenced(JsonView document) {
                const auto meshes = GltfJson::ReadObjects(document, "meshes");
                if (!meshes) {
                    return std::unexpected(meshes.error());
                }
                _meshCount = meshes->size();

                auto cameras = ReadEntries<LayoutCamera>(document, "cameras", &ReadCamera);
                if (!cameras) {
                    return std::unexpected(cameras.error());
                }
                _cameras = std::move(*cameras);

                const auto extension = FindLightsExtension(document);
                if (!extension) {
                    return std::unexpected(extension.error());
                }
                if (*extension) {
                    auto lights = ReadEntries<LayoutLight>(**extension, "lights", &ReadLight);
                    if (!lights) {
                        return std::unexpected(lights.error());
                    }
                    _lights = std::move(*lights);
                }
                return {};
            }

            std::expected<LayoutNode, String> ReadNode(JsonView source) {
                LayoutNode node;
                auto name = ReadNodeName(source);
                if (!name) {
                    return std::unexpected(name.error());
                }
                node.name = std::move(*name);
                if (source.Find("matrix")) {
                    return std::unexpected(String("its transform is a 'matrix', which is not read"));
                }
                const auto transform = ReadGltfTransform(source);
                if (!transform) {
                    return std::unexpected(transform.error());
                }
                node.transform = *transform;
                auto model = ReadModelName(source);
                if (!model) {
                    return std::unexpected(model.error());
                }
                node.model = std::move(*model);

                const auto mesh = GltfJson::FindIndex(source, "mesh", _meshCount);
                if (!mesh) {
                    return std::unexpected(mesh.error());
                }
                node.hasMesh = mesh->has_value();

                const auto camera = GltfJson::FindIndex(source, "camera", _cameras.size());
                if (!camera) {
                    return std::unexpected(camera.error());
                }
                if (*camera) {
                    Take(node.name, _cameras[**camera], node.camera);
                }

                const auto extension = FindLightsExtension(source);
                if (!extension) {
                    return std::unexpected(extension.error());
                }
                if (*extension) {
                    const auto light = GltfJson::FindIndex(**extension, "light", _lights.size());
                    if (!light) {
                        return std::unexpected(light.error());
                    }
                    if (*light) {
                        Take(node.name, _lights[**light], node.light);
                    }
                }
                return node;
            }

            template <typename T>
            void Take(const String& node, const Entry<T>& entry, Optional<T>& out) {
                out = entry.value;
                if (!entry.value) {
                    _layout.skipped.push_back({node, String(entry.skipReason)});
                }
            }

            LayoutData _layout;
            Vector<Entry<LayoutCamera>> _cameras;
            Vector<Entry<LayoutLight>> _lights;
            size_t _meshCount = 0;
        };

    }  // namespace

    std::expected<LayoutData, String> ReadGlbLayout(Span<const uint8_t> bytes) {
        JsonTape tape;
        if (const auto chunks = GltfJson::ParseDocument(bytes, tape); !chunks) {
            return std::unexpected(chunks.error());
        }
        const JsonView document(tape, 0);
        if (const auto checked = GltfJson::CheckRequiredExtensions(document, kLightsExtension); !checked) {
            return std::unexpected(checked.error());
        }
        return LayoutReader{}.Read(document);
    }

}  // namespace BECore
