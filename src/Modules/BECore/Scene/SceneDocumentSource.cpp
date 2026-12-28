#include "SceneDocumentSource.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneDocumentAccess.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Widgets/EditorDocumentRows.h>

namespace BECore {

    /// The active scene as a document; the scene is asked for in each call
    class SceneDocument final : public ContentDocument {
    public:
        SceneDocument(SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history, ConfigManagerProvider configs, ControlService& service, SceneListProvider scenes)
            : _activeScene(std::move(activeScene)), _authoring(std::move(authoring)), _history(history), _configs(std::move(configs)), _service(service), _scenes(std::move(scenes)) {}

        [[nodiscard]] Scene* FindScene() const {
            return _activeScene ? _activeScene() : nullptr;
        }

        /// The row of the scene config for a scene named @p name; without a config manager it names no file
        [[nodiscard]] EditorDocumentState MakeState(StringView name, bool dirty) const {
            const ConfigManager* const configs = _configs ? _configs() : nullptr;
            if (configs == nullptr) {
                return MakeDocumentRow(EditorDocumentKind::Scene, name, dirty);
            }
            return MakeConfigDocument(*configs, EditorDocumentKind::Scene, name, dirty, ConfigNames::scene);
        }

        /// The scenes that have a row besides the active one
        [[nodiscard]] Span<const IntrusivePtr<Scene>> ListScenes() const {
            return _scenes ? _scenes() : Span<const IntrusivePtr<Scene>>();
        }

        /// Another scene than the active one is unsaved when it was left so
        [[nodiscard]] bool IsDirty(Scene& scene) const {
            return _history.IsDirty(scene);
        }

        [[nodiscard]] EditorDocumentState GetInfo() const override {
            Scene* const scene = FindScene();
            return scene != nullptr ? MakeState(scene->GetName().ToStringView(), _history.IsDirty(*scene)) : MakeState({}, false);
        }

        [[nodiscard]] std::expected<PropertyValue, ControlError> Get(const ContentAddress& address) override {
            const auto target = RequireTarget(address);
            if (!target) {
                return std::unexpected(target.error());
            }
            return ReadDocumentValue(target->at, address.path);
        }

        [[nodiscard]] std::expected<void, ControlError> Set(const ContentAddress& address, const PropertyValue& value) override {
            const auto target = RequireTarget(address);
            if (!target) {
                return std::unexpected(target.error());
            }
            Scene& scene = *target->scene;
            IComponent* const component = target->at.component;
            // What a save leaves out is no edit of the document: written with no step and no unsaved mark
            const bool authored = RequireAuthoredNode(target->at.node).has_value();
            const bool authoring = _authoring && _authoring();
            SceneEditHistory* const history = authored ? &_history : nullptr;
            const auto setLayer = [&scene, history](SceneNode& node, int32_t layer) { WriteNodeLayer(scene, node, layer, history); };
            const auto write = [&] { return WriteDocumentValue(target->at, address.path, value, authoring, setLayer); };
            if (component == nullptr) {
                if (auto written = write(); !written) {
                    return written;
                }
                ReportNodeTouched(_service, *target->at.node.node);
                return {};
            }
            return WriteAsEdit(
                {scene, *target->at.node.node, *component, address.path, history}, _service, [&] { return GetProperty(TypedRef::Of(*component), address.path); },
                [&](SceneEditCapture& /*capture*/) { return write(); });
        }

        // The scene has its own methods for these, which also carry the edit group and the touch record
        [[nodiscard]] std::expected<bool, ControlError> Put(const ContentAddress& /*address*/, JsonView /*value*/) override {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, "a scene is put with scene_put"));
        }

        [[nodiscard]] std::expected<ListEditResult, ControlError> ListInsert(const ContentAddress& /*address*/, Optional<size_t> /*at*/, StringView /*type*/, Optional<JsonView> /*element*/) override {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, "the lists of a scene are edited with scene_list_insert; scene_put writes a whole element or several fields"));
        }

        [[nodiscard]] std::expected<ListEditResult, ControlError> ListRemove(const ContentAddress& /*address*/, size_t /*at*/) override {
            return std::unexpected(MakeControlError(ControlErrors::kNotEditable, "the lists of a scene are edited with scene_list_remove"));
        }

        [[nodiscard]] std::expected<void, ControlError> WriteSnapshot(const ContentAddress& address, JsonWriter& writer) override {
            if (address.node) {
                const auto target = RequireTarget(address);
                if (!target) {
                    return std::unexpected(target.error());
                }
                return WriteDocumentSnapshot(target->at, address.path, writer);
            }
            if (address.component || !address.path.empty()) {
                return std::unexpected(MakeNodeRequired());
            }
            const auto scene = RequireActiveScene(_activeScene);
            if (!scene) {
                return std::unexpected(scene.error());
            }
            writer.BeginObject();
            writer.Member("name", (*scene)->GetName().ToStringView());
            writer.Key("nodes");
            writer.BeginArray();
            for (const auto& node : (*scene)->GetRootNode().GetChildren()) {
                node->WriteJson(writer);
            }
            writer.EndArray();
            writer.EndObject();
            return {};
        }

        [[nodiscard]] std::expected<void, ControlError> Validate(const ContentCheckSources& sources, ContentFindings& findings) override {
            const auto scene = RequireActiveScene(_activeScene);
            if (!scene) {
                return std::unexpected(scene.error());
            }
            ValidateSceneContent(**scene, sources, findings);
            return {};
        }

        [[nodiscard]] std::expected<Vector<String>, ControlError> Save() override {
            const auto scene = RequireActiveScene(_activeScene);
            if (!scene) {
                return std::unexpected(scene.error());
            }
            return SaveSceneForClient(**scene, _configs);
        }

    private:
        struct Target {
            Scene* scene = nullptr;
            SceneDocumentTarget at;
        };

        static ControlError MakeNodeRequired() {
            return MakeControlError(ControlErrors::kInvalidParams, "'node' is missing: a part of the scene is addressed through its node");
        }

        /// What @p address names in the active scene, whose root has no address
        [[nodiscard]] std::expected<Target, ControlError> RequireTarget(const ContentAddress& address) {
            if (!address.node) {
                return std::unexpected(MakeNodeRequired());
            }
            const auto scene = RequireActiveScene(_activeScene);
            if (!scene) {
                return std::unexpected(scene.error());
            }
            auto target = RequireDocumentTarget((*scene)->GetRootNode(), address, "scene", (*scene)->GetName().ToStringView());
            if (!target) {
                return std::unexpected(std::move(target.error()));
            }
            return Target{*scene, std::move(*target)};
        }

        // Asking them changes nothing of the document, but a MoveOnlyFunction is not callable when const
        mutable SceneProvider _activeScene;
        mutable SceneAuthoringProvider _authoring;
        SceneEditHistory& _history;
        mutable ConfigManagerProvider _configs;
        ControlService& _service;
        mutable SceneListProvider _scenes;
    };

    SceneDocumentSource::SceneDocumentSource(SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history, ConfigManagerProvider configs, ControlService& service,
                                             SceneListProvider scenes)
        : _document(MakeUnique<SceneDocument>(std::move(activeScene), std::move(authoring), history, std::move(configs), service, std::move(scenes))) {}

    SceneDocumentSource::~SceneDocumentSource() = default;

    void SceneDocumentSource::AppendFiles(Vector<EditorDocumentState>& out) {
        const Scene* const active = _document->FindScene();
        if (active == nullptr) {
            return;
        }
        out.push_back(_document->GetInfo());
        for (const IntrusivePtr<Scene>& scene : _document->ListScenes()) {
            if (scene.Get() != active) {
                out.push_back(_document->MakeState(scene->GetName().ToStringView(), _document->IsDirty(*scene)));
            }
        }
    }

    std::expected<ContentDocument*, ControlError> SceneDocumentSource::Open(StringView path) {
        // The path of the row, which depends on the file of the config only
        if (path.empty() || StringView(_document->MakeState({}, false).path) != path) {
            return nullptr;
        }
        if (_document->FindScene() == nullptr) {
            return std::unexpected(MakeControlError(SceneControlErrors::kNoScene, "there is no active scene"));
        }
        return _document.get();
    }

    void SceneDocumentSource::AppendNewKinds(Vector<NewContentKind>& out) {
        out.push_back({.path = _document->MakeState({}, false).path,
                       .reason = "a scene is an entry of the scene config: editor_command 'scene.new' makes one",
                       .document = EditorDocumentKind::Scene,
                       .asset = AssetKind::Scene});
    }

    ContentDocument* SceneDocumentSource::Find(StringView id) {
        const Scene* const scene = _document->FindScene();
        if (scene == nullptr) {
            return nullptr;
        }
        const Optional<StringView> name = DocumentIdName(EditorDocumentKind::Scene, id);
        return name && *name == scene->GetName().ToStringView() ? _document.get() : nullptr;
    }

}  // namespace BECore
