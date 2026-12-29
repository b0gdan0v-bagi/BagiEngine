#include "SceneLayoutApply.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Math/Angles.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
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
            return eastl::clamp(2.0f * halfAngle / kDegreesToRadians, kMinConeDegrees, kMaxConeDegrees);
        }

        void FillLocalLight(LocalLightComponent& component, const LayoutLight& light) {
            component._color = SrgbColorOf(light.color);
            component._intensity = light.intensity;
            if (light.range) {
                component._range = *light.range;
            }
        }

        /// The authored nodes below @p node, depth first; a generated one is left out with what is below it
        void AppendAuthored(const SceneNode& node, Vector<SceneNode*>& out) {
            for (const auto& child : node.GetChildren()) {
                if (!child->IsGenerated()) {
                    out.push_back(child.Get());
                    AppendAuthored(*child, out);
                }
            }
        }

        /// The levels of the subtree of @p node without those of @p leaving that move elsewhere: 1 for a leaf
        size_t StayingHeight(const SceneNode& node, const HashSet<const SceneNode*>& leaving) {
            size_t below = 0;
            for (const auto& child : node.GetChildren()) {
                if (leaving.find(child.Get()) == leaving.end()) {
                    below = eastl::max(below, StayingHeight(*child, leaving));
                }
            }
            return below + 1;
        }

        class LayoutWriter {
        public:
            LayoutWriter(Scene& scene, SceneEditHistory& history, SceneLayoutChanges& changes, String label) : _scene(scene), _history(history), _changes(changes), _label(std::move(label)) {}

            void Write(const SceneLayoutImport& import) {
                SceneNode* root = import.root;
                if (root == nullptr) {
                    root = Add(import.rootName, import.parent);
                    if (root == nullptr) {
                        return;
                    }
                    Put<TransformComponent>(*root, [](TransformComponent&) {});
                }
                _changes.root = root;

                Vector<SceneNode*> nodes(import.layout.nodes.size(), nullptr);
                for (size_t i = 0; i < nodes.size(); ++i) {
                    const LayoutNode& from = import.layout.nodes[i];
                    // Placed ahead of those below it in the file, so no move goes into the node's own subtree
                    SceneNode& parent = from.parent ? *nodes[*from.parent] : *root;
                    if (SceneNode* const held = import.matched[i]) {
                        nodes[i] = held;
                        Update(*held, parent, from, import.models[i]);
                        continue;
                    }
                    nodes[i] = Add(import.names[i], parent);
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

            void Update(SceneNode& node, SceneNode& parent, const LayoutNode& from, PoolString model) {
                const size_t before = _changes.touches.size();
                // A move to the parent it has would send it behind its siblings
                if (node.GetParent() != &parent) {
                    _changes.complete = _history.MoveNode(_scene, node, &parent) && _changes.complete;
                    _changes.touches.push_back({node.GetRuntimeId(), {}, {}});
                }
                _updating = true;
                WriteComponents(node, from, model);
                _updating = false;
                NoteHeld(node, from, model);
                if (_changes.touches.size() != before) {
                    _changes.updated.push_back(&node);
                }
            }

            /**
             * @brief The component T of @p node as @p fill leaves it: added when the node has none, else its fields that @p fill changes, as one edit
             *
             * @p fill writes only what the file gives, so every other field of a component that is there stays.
             */
            template <typename T, typename TFill>
            void Put(SceneNode& node, TFill&& fill) {
                const IntrusivePtr<T> held = node.GetComponent<T>();
                if (!held) {
                    IntrusivePtr<T> component = New<T>();
                    fill(*component);
                    const StringView type = component->GetTypeMeta().typeName;
                    _changes.complete = _history.AddComponent(_scene, node, std::move(component)) && _changes.complete;
                    // A node made by this import is one touch, whatever it holds
                    if (_updating) {
                        _changes.touches.push_back({node.GetRuntimeId(), type, {}});
                    }
                    return;
                }
                IComponent* const edited[] = {held.Get()};
                _history.BeginEdit(_scene, _capture, edited);
                _before.Capture(*held);
                fill(*held);
                const ComponentEdit edit = _before.Diff(*held);
                for (const EditedField& change : edit.fields) {
                    held->OnPropertyWritten(change.field->name);
                    _changes.touches.push_back({node.GetRuntimeId(), held->GetTypeMeta().typeName, change.field->name});
                }
                // Records nothing when nothing differs
                _history.CommitEdit(_scene, _capture, _label);
            }

            /// Says which model and light a matched node holds that the file no longer gives it
            void NoteHeld(const SceneNode& node, const LayoutNode& from, PoolString model) {
                // A node with a mesh or `extras.model` has the line of FindLayoutModels
                if (model.Empty() && !from.hasMesh && !from.model && node.GetComponent<ModelRendererComponent>()) {
                    _changes.skipped.push_back({from.name, "the file gives no model: the node keeps its ModelRendererComponent"});
                }
                NoteHeldLight<DirectionalLightComponent>(node, from, LayoutLightType::Directional);
                NoteHeldLight<PointLightComponent>(node, from, LayoutLightType::Point);
                NoteHeldLight<SpotLightComponent>(node, from, LayoutLightType::Spot);
            }

            template <typename T>
            void NoteHeldLight(const SceneNode& node, const LayoutNode& from, LayoutLightType type) {
                if ((!from.light || from.light->type != type) && node.GetComponent<T>()) {
                    _changes.skipped.push_back({from.name, Format("the file gives no such light: the node keeps its {}", T::GetStaticTypeName())});
                }
            }

            void WriteComponents(SceneNode& node, const LayoutNode& from, PoolString model) {
                Put<TransformComponent>(node, [&from](TransformComponent& component) {
                    component.SetPosition(from.transform.translation);
                    component.SetRotation(from.transform.rotation);
                    component.SetScale(from.transform.scale);
                });
                if (!model.Empty()) {
                    Put<ModelRendererComponent>(node, [model](ModelRendererComponent& component) { component._model = model; });
                }
                if (from.camera) {
                    Put<Camera3DComponent>(node, [&camera = *from.camera](Camera3DComponent& component) {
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
                        Put<DirectionalLightComponent>(node, [&light](DirectionalLightComponent& component) {
                            component._color = SrgbColorOf(light.color);
                            component._intensity = light.intensity;
                        });
                        break;
                    case LayoutLightType::Point:
                        Put<PointLightComponent>(node, [&light](PointLightComponent& component) { FillLocalLight(component, light); });
                        break;
                    case LayoutLightType::Spot:
                        Put<SpotLightComponent>(node, [&light](SpotLightComponent& component) {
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
            String _label;
            // Kept from one component to the next: they remember the fields of a type
            SceneEditCapture _capture;
            ComponentEditState _before;
            bool _updating = false;  // the node being written was there before the import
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

    SceneLayoutMatch MatchSceneLayout(SceneNode* root, const LayoutData& layout) {
        SceneLayoutMatch match;
        match.matched.assign(layout.nodes.size(), nullptr);
        if (root == nullptr) {
            return match;
        }
        Vector<SceneNode*> authored;
        AppendAuthored(*root, authored);
        HashMap<StringView, SmallVector<SceneNode*, 1>> byName;  // the keys look at the pool
        for (SceneNode* const node : authored) {
            byName[node->GetName().ToStringView()].push_back(node);
        }

        HashSet<const SceneNode*> taken;
        for (size_t i = 0; i < layout.nodes.size(); ++i) {
            const LayoutNode& from = layout.nodes[i];
            const auto found = byName.find(StringView(from.name));
            if (found == byName.end()) {
                continue;
            }
            const SceneNode* const parent = from.parent ? match.matched[*from.parent] : root;
            SceneNode* chosen = found->second.front();
            for (SceneNode* const candidate : found->second) {
                if (parent != nullptr && candidate->GetParent() == parent) {
                    chosen = candidate;
                    break;
                }
            }
            match.matched[i] = chosen;
            taken.insert(chosen);
        }

        for (SceneNode* const node : authored) {
            if (taken.find(node) == taken.end()) {
                match.kept.push_back(node);
            }
        }
        return match;
    }

    size_t ImportedHeight(const LayoutData& layout, const SceneLayoutMatch& match) {
        HashSet<const SceneNode*> leaving;
        for (const SceneNode* const node : match.matched) {
            if (node != nullptr) {
                leaving.insert(node);
            }
        }
        Vector<size_t> depths(layout.nodes.size(), 1);
        size_t height = 1;  // the layout root
        for (size_t i = 0; i < depths.size(); ++i) {
            if (const Optional<uint32_t> parent = layout.nodes[i].parent) {
                depths[i] = depths[*parent] + 1;
            }
            const SceneNode* const node = match.matched[i];
            height = eastl::max(height, depths[i] + (node != nullptr ? StayingHeight(*node, leaving) : 1));
        }
        return height;
    }

    Vector<PlannedMove> LayoutMoves(SceneNode* root, const LayoutData& layout, const SceneLayoutMatch& match) {
        Vector<PlannedMove> moves;
        HashSet<const SceneNode*> moved;  // one scene node may be matched by several of the file
        // Where in the scene each node of the file comes to stand: itself, or for a new one the nearest node above it
        Vector<SceneNode*> places(layout.nodes.size(), nullptr);
        for (size_t i = 0; i < places.size(); ++i) {
            const Optional<uint32_t> above = layout.nodes[i].parent;
            SceneNode* const parent = above ? places[*above] : root;
            SceneNode* const held = match.matched[i];
            places[i] = held != nullptr ? held : parent;
            if (held == nullptr) {
                continue;
            }
            const bool isParentNew = above && match.matched[*above] == nullptr;
            if (isParentNew || moved.find(held) != moved.end() || held->GetParent() != parent) {
                moves.push_back({held, parent, Scene::kAppend});
                moved.insert(held);
            }
        }
        return moves;
    }

    SceneLayoutChanges ApplySceneLayout(Scene& scene, SceneEditHistory& history, const SceneLayoutImport& import, String label) {
        SceneLayoutChanges changes;
        history.BeginGroup(scene, label);
        LayoutWriter(scene, history, changes, std::move(label)).Write(import);
        changes.complete = RewriteReferences(history, scene, import.followed) && changes.complete;
        changes.changed = history.EndGroup();
        return changes;
    }

}  // namespace BECore
