#include "SceneLayoutApply.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/PointLightComponent.h>
#include <BECore/Scene/Spatial/SpotLightComponent.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kModelsFolder = "assets/models/";
        constexpr StringView kModelExtension = ".glb";
        constexpr size_t kMinCopyDigits = 3;
        // A cone of 0 or 180 degrees lights wrong and content_validate refuses it; a file may give either
        constexpr float kMinConeDegrees = 0.1f;
        constexpr float kMaxConeDegrees = 179.9f;
        constexpr uint8_t kOpaque = 255;

        /// @p name without the `.001` Blender appends to a copy of an object
        StringView WithoutCopySuffix(StringView name) {
            const size_t dot = name.find_last_of('.');
            if (dot == StringView::npos) {
                return name;
            }
            const StringView digits = name.substr(dot + 1);
            const bool isCopy = digits.size() >= kMinCopyDigits && digits.find_first_not_of("0123456789") == StringView::npos;
            return isCopy ? name.substr(0, dot) : name;
        }

        /// The models of `assets/models/`, by the two texts a node may name one with; the keys look at the pool
        class ModelIndex {
        public:
            explicit ModelIndex(Span<const PoolString> files) {
                for (const PoolString file : files) {
                    StringView below = file.ToStringView();
                    if (!below.starts_with(kModelsFolder)) {
                        continue;
                    }
                    below.remove_prefix(kModelsFolder.size());
                    below.remove_suffix(kModelExtension.size());
                    _byPath.emplace(below, file);
                    const size_t slash = below.find_last_of('/');
                    const auto [place, isFirst] = _byStem.emplace(slash == StringView::npos ? below : below.substr(slash + 1), file);
                    if (!isFirst) {
                        place->second = PoolString{};
                    }
                }
            }

            /// The model @p key names, empty for none; @p several says that more than one file has that stem
            PoolString Find(StringView key, bool& several) const {
                several = false;
                if (const auto found = _byPath.find(key); found != _byPath.end()) {
                    return found->second;
                }
                const auto found = _byStem.find(key);
                if (found == _byStem.end()) {
                    return {};
                }
                several = found->second.Empty();
                return found->second;
            }

        private:
            HashMap<StringView, PoolString> _byPath;
            HashMap<StringView, PoolString> _byStem;  // empty for a stem of several files
        };

        Color SrgbColorOf(const Vec3& linear) {
            return {LinearToSrgb(linear.x), LinearToSrgb(linear.y), LinearToSrgb(linear.z), kOpaque};
        }

        /// The full angle of a cone in degrees from the half angle of a file in radians
        float ConeDegrees(float halfAngle) {
            return eastl::clamp(2.0f * halfAngle / Camera3DComponent::kRadiansPerDegree, kMinConeDegrees, kMaxConeDegrees);
        }

        void FillLocalLight(LocalLightComponent& component, const LayoutLight& light) {
            component._color = SrgbColorOf(light.color);
            component._intensity = light.intensity;
            if (light.range) {
                component._range = *light.range;
            }
        }

        class LayoutWriter {
        public:
            LayoutWriter(Scene& scene, SceneEditHistory& history, SceneLayoutChanges& changes) : _scene(scene), _history(history), _changes(changes) {}

            void Write(const SceneLayoutImport& import) {
                SceneNode* root = import.root;
                if (root == nullptr) {
                    root = Add(import.rootName, import.parent);
                    if (root == nullptr) {
                        return;
                    }
                    Give<TransformComponent>(*root, [](TransformComponent&) {});
                }
                _changes.root = root;

                Vector<SceneNode*> nodes(import.layout.nodes.size(), nullptr);
                for (size_t i = 0; i < nodes.size(); ++i) {
                    const LayoutNode& from = import.layout.nodes[i];
                    nodes[i] = Add(import.names[i], from.parent ? *nodes[*from.parent] : *root);
                    if (nodes[i] == nullptr) {
                        return;
                    }
                    WriteComponents(*nodes[i], from, import.models[i]);
                }
            }

        private:
            SceneNode* Add(PoolString name, SceneNode& parent) {
                const IntrusivePtr<SceneNode> node = _history.AddNode(_scene, name, &parent);
                if (!node) {
                    _changes.complete = false;
                    return nullptr;
                }
                _changes.added.push_back(node.Get());
                _changes.touches.push_back({node->GetRuntimeId(), {}, {}});
                return node.Get();
            }

            /// A new component T of @p node, filled before it is attached
            template <typename T, typename TFill>
            void Give(SceneNode& node, TFill&& fill) {
                IntrusivePtr<T> component = New<T>();
                fill(*component);
                _changes.complete = _history.AddComponent(_scene, node, std::move(component)) && _changes.complete;
            }

            void WriteComponents(SceneNode& node, const LayoutNode& from, PoolString model) {
                Give<TransformComponent>(node, [&from](TransformComponent& component) {
                    component.SetPosition(from.transform.translation);
                    component.SetRotation(from.transform.rotation);
                    component.SetScale(from.transform.scale);
                });
                if (!model.Empty()) {
                    Give<ModelRendererComponent>(node, [model](ModelRendererComponent& component) { component._model = model; });
                }
                if (from.camera) {
                    Give<Camera3DComponent>(node, [&camera = *from.camera](Camera3DComponent& component) {
                        component._fovYDegrees = camera.fovYDegrees;
                        component._nearPlane = camera.nearPlane;
                        if (camera.farPlane) {
                            component._farPlane = *camera.farPlane;
                        }
                    });
                }
                if (from.light) {
                    WriteLight(node, *from.light);
                }
            }

            void WriteLight(SceneNode& node, const LayoutLight& light) {
                switch (light.type) {
                    case LayoutLightType::Directional:
                        Give<DirectionalLightComponent>(node, [&light](DirectionalLightComponent& component) {
                            component._color = SrgbColorOf(light.color);
                            component._intensity = light.intensity;
                        });
                        break;
                    case LayoutLightType::Point:
                        Give<PointLightComponent>(node, [&light](PointLightComponent& component) { FillLocalLight(component, light); });
                        break;
                    case LayoutLightType::Spot:
                        Give<SpotLightComponent>(node, [&light](SpotLightComponent& component) {
                            FillLocalLight(component, light);
                            component._innerAngle = ConeDegrees(light.innerConeAngle);
                            component._outerAngle = ConeDegrees(light.outerConeAngle);
                        });
                        break;
                }
            }

            Scene& _scene;
            SceneEditHistory& _history;
            SceneLayoutChanges& _changes;
        };

    }  // namespace

    void FindLayoutModels(const LayoutData& layout, Span<const PoolString> files, Vector<PoolString>& models, Vector<LayoutSkip>& skipped) {
        const ModelIndex index(files);
        models.assign(layout.nodes.size(), PoolString{});
        for (size_t i = 0; i < layout.nodes.size(); ++i) {
            const LayoutNode& node = layout.nodes[i];
            const StringView key = node.model ? StringView(*node.model) : WithoutCopySuffix(node.name);
            bool several = false;
            models[i] = index.Find(key, several);
            if (!models[i].Empty() || (!node.hasMesh && !node.model)) {
                continue;
            }
            const String shown = ShownClientText(key);
            skipped.push_back(
                {node.name, several ? Format("several models below assets/models are named '{}': give the path in extras.model", shown) : Format("there is no model '{}' below assets/models", shown)});
        }
    }

    size_t LayoutHeight(const LayoutData& layout) {
        Vector<size_t> depths(layout.nodes.size(), 1);
        size_t height = 0;
        for (size_t i = 0; i < depths.size(); ++i) {
            if (const Optional<uint32_t> parent = layout.nodes[i].parent) {
                depths[i] = depths[*parent] + 1;
            }
            height = eastl::max(height, depths[i]);
        }
        return height;
    }

    SceneLayoutChanges ApplySceneLayout(Scene& scene, SceneEditHistory& history, const SceneLayoutImport& import, String label) {
        SceneLayoutChanges changes;
        history.BeginGroup(scene, std::move(label));
        LayoutWriter(scene, history, changes).Write(import);
        changes.changed = history.EndGroup();
        return changes;
    }

}  // namespace BECore
