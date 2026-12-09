#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/Scene/SceneControlPut.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneControlUndo.h>
#include <BECore/Scene/SceneDocumentSource.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeControl.h>
#include <BECore/Scene/ScenePickControl.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentValidateControl.h>
#include <BECore/Widgets/DocumentControl.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/FuzzTargets.h>
#include <Fuzz/MemoryDocuments.h>
#include <Games/GameControl.h>

namespace BECore::Fuzz {

    namespace {

        /// The first byte of an input that stands for a request over the size limit (no request starts with it: it is not JSON)
        constexpr uint8_t kOversizeMarker = 0xFF;
        /// Frames the target lets a deferred call (`step`) wait for its answer; the rest is answered by Shutdown()
        constexpr int kFramesToWait = 4;

        constexpr StringView kNullText = "null";

        /// The scene the scene methods reach. Its components need no service when they are attached or written: namesakes, nested fields and a name field
        constexpr const char* kScene = R"(<SceneManager><scenes><scene type="Scene" name="Fuzz"><nodes>
  <node name="Board"><components>
    <component type="TransformComponent" x="1" y="2"/>
    <component type="RectComponent" width="3" height="4"/>
    <component type="QuadRendererComponent"><color r="1" g="2" b="3" a="4"/></component>
  </components><children>
    <node name="Cell"><components><component type="TransformComponent"/></components></node>
    <node name="Cell"><components><component type="ChangeToRandomColorDebugComponent"/></components></node>
  </children></node>
  <node name="Sparks"><components><component type="ParticleEmitterComponent"/></components></node>
  <node name="Hud"><components><component type="UICanvasComponent"><elements><element type="UIElement" name="Panel"/></elements></component></components></node>
</nodes></scene></scenes></SceneManager>)";

        IntrusivePtr<SceneManager> MakeScene() {
            XmlDeserializer deserializer;
            FUZZ_CHECK(deserializer.LoadFromString(kScene));
            IntrusivePtr<SceneManager> manager = New<SceneManager>();
            manager->Deserialize(deserializer);
            manager->Initialize();
            return manager;
        }

        /// The id the answer has to carry, as the text the request wrote it: the request's own when the request is an object with an integer or a string
        /// id, otherwise `null` (a request nested too deeply is refused before anything is read from it, the id included)
        String ExpectedId(StringView text) {
            if (IsJsonNestedDeeperThan(text, ControlService::kMaxRequestDepth)) {
                return String(kNullText);
            }
            JsonTape tape;
            if (!tape.Parse(text).has_value() || !JsonView(tape, 0).IsObject()) {
                return String(kNullText);
            }
            const Optional<JsonView> id = FindParam(JsonView(tape, 0), "id");
            const bool usable = id && (id->IsString() || (id->IsInteger() && (id->AsInt64() || id->AsUint64())));
            return usable ? String(id->Raw()) : String(kNullText);
        }

        void CheckReply(StringView reply, StringView expectedId) {
            JsonTape tape;
            FUZZ_CHECK(tape.Parse(reply).has_value());
            const JsonView parsed(tape, 0);
            FUZZ_CHECK(parsed.IsObject());
            const Optional<JsonView> id = FindParam(parsed, "id");
            FUZZ_CHECK(id.has_value() && id->Raw() == expectedId);

            const auto ok = GetParamBool(parsed, "ok");
            FUZZ_CHECK(ok.has_value());
            if (*ok) {
                FUZZ_CHECK(FindParam(parsed, "result").has_value());
                FUZZ_CHECK(!FindParam(parsed, "error").has_value());
                return;
            }
            const Optional<JsonView> error = FindParam(parsed, "error");
            FUZZ_CHECK(error && error->IsObject());
            const auto code = GetParamString(*error, "code");
            const auto message = GetParamString(*error, "message");
            FUZZ_CHECK(code.has_value() && !code->empty());
            FUZZ_CHECK(message.has_value());
            FUZZ_CHECK(!FindParam(parsed, "result").has_value());
        }

    }  // namespace

    void FuzzControlRequest(const uint8_t* data, size_t size) {
        if (size == 0) {
            return;
        }
        const bool oversize = data[0] == kOversizeMarker;
        String text(reinterpret_cast<const char*>(data), size);
        if (oversize) {
            text.resize(ControlService::kMaxRequestBytes + 1, ' ');
        }

        IntrusivePtr<SceneManager> scenes;  // before the service: its handlers ask for it. Made on the first request that does
        SceneEditHistory history;           // before the service too, for the same reason
        const TextureLibrary library;       // empty: every sprite name of the scene is a finding of `content_validate`

        // Before the service too: the documents behind the doc methods. One is open, one is not, one refuses to open; none has a file
        ProbeState documentState = MakeFilledProbe();
        MemoryDocumentSource source(EditorDocumentKind::Config);
        source.Add("Probe", MakeProbeRef(documentState)).opened = true;
        source.Add("Closed", MakeProbeRef(documentState));
        source.Add("Text", MakeProbeRef(documentState)).openRefusal = MakeControlError(ControlErrors::kNotEditable, "edited as text");
        ContentDocuments documents;
        const ContentDocumentsHandle sourceHandle = documents.Add(source);
        // A row of a kind with no source
        EditorDocuments panels;
        const EditorDocumentsHandle panelHandle = panels.Add([](Vector<EditorDocumentState>& out) {
            out.push_back(
                {.id = "library:Sprites", .kind = EditorDocumentKind::Library, .name = "Sprites", .dirty = true, .path = "config/TextureLibrary.xml", .file = "/memory/config/TextureLibrary.xml"});
        });

        ControlService service;
        RegisterControlBuiltins(service);
        RegisterGameControl(service);
        const auto activeScene = [&scenes] {
            if (!scenes) {
                scenes = MakeScene();
            }
            return scenes->GetActiveScene();
        };
        RegisterSceneControl(service, activeScene);
        RegisterSceneNodeControl(service, activeScene);
        RegisterSceneSnapshotControl(service, activeScene);
        // Never authoring, here and for scene_set: a request must not grow the pool
        RegisterSceneStructureControl(service, activeScene, [] { return false; }, history);
        RegisterSceneComponentsControl(service, activeScene, history);
        RegisterSceneListsControl(service, activeScene, history);
        RegisterScenePutControl(service, activeScene, [] { return false; }, history);
        RegisterSceneGroupControl(service, activeScene, history);
        RegisterScenePickControl(service, activeScene, [] { return true; });
        // No config manager: a request must never write a file
        RegisterSceneSaveControl(service, activeScene, []() -> ConfigManager* { return nullptr; });
        RegisterDocumentControl(service, documents, panels, [] { return true; });
        RegisterSceneUndoControl(service, activeScene, history, {&documents, &panels, [] { return true; }});
        RegisterContentValidateControl(service, {activeScene, []() -> ConfigManager* { return nullptr; }, [&library] { return &library; }, []() -> Optional<Vec2> { return Vec2{1280.0f, 720.0f}; },
                                                 &documents, &panels, [] { return true; }});
        // The scene of the scene methods as a document: no config manager and never authoring, for the reasons above
        SceneDocumentSource sceneDocuments(activeScene, [] { return false; }, history, []() -> ConfigManager* { return nullptr; }, service);
        const ContentDocumentsHandle sceneHandle = documents.Add(sceneDocuments);

        // Real data for `get_property`, `set_property` and `call_method`; neither root allows interning, so a request cannot grow the pool
        ProbeState state = MakeFilledProbe();
        ProbeCalls calls;
        service.Roots().Register("state", ControlRoot{[&state] { return MakeProbeRef(state); }});
        service.Roots().Register("probe", ControlRoot{[&calls] { return MakeProbeRef(calls); }});

        Vector<String> replies;
        service.Post(text, [&replies](String reply) { replies.push_back(std::move(reply)); });
        service.Drain();
        for (int frame = 0; frame < kFramesToWait && replies.empty(); ++frame) {
            service.EndFrame();
        }
        service.Shutdown();  // answers what is still deferred

        FUZZ_CHECK(replies.size() == 1);
        CheckReply(replies[0], oversize ? kNullText : StringView(ExpectedId(text)));
        if (oversize) {
            JsonTape tape;
            FUZZ_CHECK(tape.Parse(replies[0]).has_value());
            const Optional<JsonView> error = FindParam(JsonView(tape, 0), "error");
            FUZZ_CHECK(error.has_value() && GetParamString(*error, "code") == Optional<String>(String(ControlErrors::kRequestTooLarge)));
        }
    }

}  // namespace BECore::Fuzz
