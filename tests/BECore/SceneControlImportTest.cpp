// The control method `scene_import_layout`: a layout .glb becomes nodes of the active scene as one step.

#include <BECore/ContentValidateFixture.h>
#include <BECore/Control/ControlTouches.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlComponents.h>
#include <BECore/Scene/SceneControlGroup.h>
#include <BECore/Scene/SceneControlImport.h>
#include <BECore/Scene/SceneControlImportAnswers.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneControlStructure.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneSaveControl.h>
#include <BECore/Scene/Spatial/Camera3DComponent.h>
#include <BECore/Scene/Spatial/DirectionalLightComponent.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/PointLightComponent.h>
#include <BECore/Scene/Spatial/SpotLightComponent.h>
#include <Common/FreshText.h>
#include <Common/GlbBuilder.h>
#include <Common/Require.h>
#include <Events/SceneEvents.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTolerance = 1e-3f;
        constexpr StringView kLayoutFile = "assets/layouts/level.glb";
        constexpr StringView kImportLevel = R"({"file":"assets/layouts/level.glb"})";

        constexpr StringView kSceneNodes = R"(<node name="Props"><components><component type="TransformComponent" x="5"/></components></node>)";

        /// Three pieces, two of them of one model, a camera, the three lights and a placement whose model does not exist
        constexpr StringView kLevel = R"("extensionsUsed":["KHR_lights_punctual"],
            "scene":0,"scenes":[{"nodes":[0,3,4,5,6,7]}],
            "nodes":[
                {"name":"Floor","translation":[0,-1,0],"children":[1,2],"extras":{"model":"floor"}},
                {"name":"crate.001","translation":[1,0,0],"rotation":[0,0.7071068,0,0.7071068]},
                {"name":"crate.002","translation":[2,0,0],"scale":[2,2,2]},
                {"name":"Eye","camera":0,"translation":[0,3,5]},
                {"name":"Sun","extensions":{"KHR_lights_punctual":{"light":0}}},
                {"name":"Lamp","extensions":{"KHR_lights_punctual":{"light":1}}},
                {"name":"Torch","extensions":{"KHR_lights_punctual":{"light":2}}},
                {"name":"Ghost","extras":{"model":"nowhere"}}
            ],
            "cameras":[{"type":"perspective","perspective":{"yfov":1.0471976,"znear":0.25,"zfar":200}}],
            "extensions":{"KHR_lights_punctual":{"lights":[
                {"type":"directional","color":[1,0.5,0],"intensity":2},
                {"type":"point","range":6},
                {"type":"spot","spot":{"innerConeAngle":0,"outerConeAngle":0.5235988}}
            ]}})";

        /// kLevel edited: crate.001 moved, crate.002 out of the floor, a barrel added, the ghost gone
        constexpr StringView kEditedLevel = R"("extensionsUsed":["KHR_lights_punctual"],
            "scene":0,"scenes":[{"nodes":[0,2,3,4,5,6,7]}],
            "nodes":[
                {"name":"Floor","translation":[0,-1,0],"children":[1],"extras":{"model":"floor"}},
                {"name":"crate.001","translation":[4,0,0],"rotation":[0,0.7071068,0,0.7071068]},
                {"name":"crate.002","translation":[2,0,0],"scale":[2,2,2]},
                {"name":"Eye","camera":0,"translation":[0,3,5]},
                {"name":"Sun","extensions":{"KHR_lights_punctual":{"light":0}}},
                {"name":"Lamp","extensions":{"KHR_lights_punctual":{"light":1}}},
                {"name":"Torch","extensions":{"KHR_lights_punctual":{"light":2}}},
                {"name":"Barrel","extras":{"model":"props/crate"}}
            ],
            "cameras":[{"type":"perspective","perspective":{"yfov":1.0471976,"znear":0.25,"zfar":200}}],
            "extensions":{"KHR_lights_punctual":{"lights":[
                {"type":"directional","color":[1,0.5,0],"intensity":2},
                {"type":"point","range":6},
                {"type":"spot","spot":{"innerConeAngle":0,"outerConeAngle":0.5235988}}
            ]}})";

        Vector<uint8_t> LayoutFile(StringView members) {
            String json(R"({"asset":{"version":"2.0"},)");
            json.append(members.data(), members.size());
            json += "}";
            return MakeGlb(json, {});
        }

        class StructureEventCount : public SubscriptionHolder {
        public:
            StructureEventCount() {
                Subscribe<SceneEvents::SceneStructureEditedEvent, &StructureEventCount::OnEdited>(this);
            }

            size_t count = 0;

        private:
            void OnEdited(const SceneEvents::SceneStructureEditedEvent&) {
                ++count;
            }
        };

        class SceneControlImportTest : public ContentValidateFixture {
        protected:
            void SetUp() override {
                ContentValidateFixture::SetUp();
                ASSERT_NO_FATAL_FAILURE(Start(kSceneNodes));
                for (const char* model : {"assets/models/floor.glb", "assets/models/props/crate.glb"}) {
                    Write(model, "model");
                }
                WriteLayout(kLayoutFile, kLevel);
                const auto provider = [this] { return _active; };
                RegisterSceneControl(_service, provider, {}, &_history);
                RegisterSceneSnapshotControl(_service, provider);
                RegisterSceneGroupControl(_service, provider, _history);
                RegisterSceneStructureControl(_service, provider, [] { return true; }, _history);
                RegisterSceneComponentsControl(_service, provider, _history);
                RegisterSceneSaveControl(_service, provider, [this] { return &_configs; });
                RegisterSceneImportControl(_service, provider, [this] { return _authoring; }, _history, _fileSystem);
                _client = _service.OpenLocalClient("tool");
            }

            void TearDown() override {
                _history.Clear();
                ContentValidateFixture::TearDown();
            }

            void WriteLayout(StringView virtualPath, StringView members) const {
                const Vector<uint8_t> file = LayoutFile(members);
                WriteFile(Root() / virtualPath, StringView(reinterpret_cast<const char*>(file.data()), file.size()));
            }

            ControlReply Send(StringView method, StringView params = {}) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _client);
                _service.Drain();
                return reply;
            }

            SceneImportLayoutAnswer Import(StringView params = kImportLevel) {
                const ControlReply reply = Send("scene_import_layout", params);
                SceneImportLayoutAnswer answer;
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                JsonDeserializer deserializer;
                if (reply.IsOk() && deserializer.Load(reply.Result())) {
                    answer.Deserialize(deserializer);
                    EXPECT_FALSE(deserializer.HasErrors()) << String(reply.Text()).c_str();
                }
                return answer;
            }

            String Snapshot() {
                const ControlReply reply = Send("scene_snapshot");
                EXPECT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
                return RawOf(reply.Result(), "snapshot");
            }

            SceneNode& Node(StringView path) {
                const auto found = FindSceneNodeByPath(_active->GetRootNode(), path);
                return Require(found.has_value() ? *found : nullptr);
            }

            template <typename T>
            T& Component(StringView path) {
                return Require(Node(path).GetComponent<T>());
            }

            void Edit(StringView method, StringView params) {
                const ControlReply reply = Send(method, params);
                EXPECT_TRUE(reply.IsOk()) << String(method).c_str() << ": " << reply.ErrorMessage().c_str();
            }

            static Vector<String> Skips(const SceneImportLayoutAnswer& answer) {
                Vector<String> names;
                for (const SceneImportSkipAnswer& skip : answer.skipped) {
                    names.push_back(skip.name);
                }
                return names;
            }

            struct Refusal {
                String params;
                StringView code;
            };

            /// Each call fails with its code and leaves no trace: no change, step, touch or event
            void ExpectRefused(const Vector<Refusal>& refusals) {
                const String before = Snapshot();
                const StructureEventCount events;
                for (const Refusal& refusal : refusals) {
                    EXPECT_EQ(Send("scene_import_layout", refusal.params).ErrorCode(), refusal.code) << refusal.params.c_str();
                }
                EXPECT_EQ(Snapshot(), before);
                EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
                EXPECT_FALSE(_history.IsDirty());
                EXPECT_EQ(_service.Touches().Size(), 0u);
                EXPECT_EQ(events.count, 0u);
            }

            SceneEditHistory _history;
            IntrusivePtr<ControlClient> _client;
            bool _authoring = true;
        };

    }  // namespace

    TEST_F(SceneControlImportTest, MakesThePiecesUnderALayoutRootNamedAfterTheFileAsOneStepThatUndoTakesBack) {
        const String before = Snapshot();
        const StructureEventCount events;

        const SceneImportLayoutAnswer answer = Import();

        EXPECT_TRUE(answer.changed);
        EXPECT_EQ(answer.node, "level");
        EXPECT_EQ(answer.id, Node("level").GetRuntimeId());
        EXPECT_EQ(answer.added, (Vector<String>{"level", "level/Floor", "level/Eye", "level/Sun", "level/Lamp", "level/Torch", "level/Ghost", "level/Floor/crate.001", "level/Floor/crate.002"}));
        EXPECT_TRUE(answer.updated.empty());
        EXPECT_TRUE(answer.kept.empty());
        EXPECT_EQ(Skips(answer), Vector<String>{"Ghost"});
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(_history.GetSteps().GetStep(0).label, "Import layout level");
        EXPECT_EQ(events.count, 1u);
        EXPECT_EQ(_service.Touches().Size(), answer.added.size());

        EXPECT_EQ(Component<ModelRendererComponent>("level/Floor")._model.ToStringView(), "assets/models/floor.glb");
        // Both copies of one piece name its one model, by the name without Blender's suffix
        EXPECT_EQ(Component<ModelRendererComponent>("level/Floor/crate.001")._model.ToStringView(), "assets/models/props/crate.glb");
        EXPECT_EQ(Component<ModelRendererComponent>("level/Floor/crate.002")._model.ToStringView(), "assets/models/props/crate.glb");
        EXPECT_EQ(Node("level/Ghost").GetComponent<ModelRendererComponent>(), nullptr);
        EXPECT_EQ(Node("level/Eye").GetComponent<ModelRendererComponent>(), nullptr);

        EXPECT_EQ(Component<TransformComponent>("level").GetPosition(), Vec3(0.0f, 0.0f, 0.0f));
        EXPECT_EQ(Component<TransformComponent>("level/Floor").GetPosition(), Vec3(0.0f, -1.0f, 0.0f));
        EXPECT_NEAR(Component<TransformComponent>("level/Floor/crate.001").GetRotation().y, 0.7071068f, kTolerance);
        EXPECT_EQ(Component<TransformComponent>("level/Floor/crate.002").GetScale(), Vec3(2.0f, 2.0f, 2.0f));

        const Camera3DComponent& camera = Component<Camera3DComponent>("level/Eye");
        EXPECT_NEAR(camera._fovYDegrees, 60.0f, kTolerance);
        EXPECT_EQ(camera._nearPlane, 0.25f);
        EXPECT_EQ(camera._farPlane, 200.0f);

        const DirectionalLightComponent& sun = Component<DirectionalLightComponent>("level/Sun");
        // The file's colour is linear, the field is sRGB
        EXPECT_EQ(Format("{} {} {}", sun._color.r, sun._color.g, sun._color.b), "255 188 0");
        EXPECT_EQ(sun._intensity, 2.0f);
        const PointLightComponent& lamp = Component<PointLightComponent>("level/Lamp");
        EXPECT_EQ(lamp._intensity, 1.0f);
        EXPECT_EQ(lamp._range, 6.0f);
        const SpotLightComponent& torch = Component<SpotLightComponent>("level/Torch");
        EXPECT_EQ(torch._range, LocalLight::kDefaultRange);
        EXPECT_NEAR(torch._outerAngle, 60.0f, kTolerance);
        // A file's cone of no width is kept inside what the component takes
        EXPECT_GT(torch._innerAngle, 0.0f);
        EXPECT_LT(torch._innerAngle, 1.0f);

        for (const ContentFinding& finding : Validate().findings) {
            EXPECT_NE(finding.severity, ContentSeverity::Error) << finding.message.c_str();
        }

        const String imported = Snapshot();
        ASSERT_EQ(_history.Undo(*_active), EditResult::Applied);
        EXPECT_EQ(Snapshot(), before);
        ASSERT_EQ(_history.Redo(*_active), EditResult::Applied);
        EXPECT_EQ(Snapshot(), imported);
    }

    // `<Name>ModelCheck` loads every .glb of an app's content, so a layout kept under assets/ has to pass as a model too
    TEST_F(SceneControlImportTest, TheLayoutOfTheseCasesAlsoLoadsAsAModel) {
        const Vector<uint8_t> file = LayoutFile(kLevel);

        const auto model = ImportGlb({file.data(), file.size()});

        EXPECT_TRUE(model.has_value()) << model.error().c_str();
    }

    TEST_F(SceneControlImportTest, TheLayoutRootGoesUnderTheNamedParentByTheNamedName) {
        const SceneImportLayoutAnswer answer = Import(Format(R"({{"file":"{}","parent":{},"name":"Yard"}})", kLayoutFile, Node("Props").GetRuntimeId()));

        EXPECT_EQ(answer.node, "Props/Yard");
        EXPECT_EQ(Node("Props/Yard/Floor/crate.001").GetName().ToStringView(), "crate.001");
    }

    TEST_F(SceneControlImportTest, AModelIsFoundByItsPathBelowTheModelsFolderElseByAStemOnlyOneFileHas) {
        for (const char* model : {"assets/models/a/door.glb", "assets/models/b/door.glb", "assets/models/door/wide.glb", "assets/other/lost.glb"}) {
            Write(model, "model");
        }
        WriteLayout("assets/layouts/models.glb", R"("meshes":[{"primitives":[]}],"nodes":[
            {"name":"byPath","extras":{"model":"b/door"}},
            {"name":"door.001","mesh":0},
            {"name":"wide.12345"},
            {"name":"lost","mesh":0},
            {"name":"crate.01","mesh":0},
            {"name":"Group"}
        ])");

        const SceneImportLayoutAnswer answer = Import(R"({"file":"assets/layouts/models.glb"})");

        EXPECT_EQ(Component<ModelRendererComponent>("models/byPath")._model.ToStringView(), "assets/models/b/door.glb");
        EXPECT_EQ(Component<ModelRendererComponent>("models/wide.12345")._model.ToStringView(), "assets/models/door/wide.glb");
        // Two files have the stem, a file outside assets/models is no model of a node, a suffix of two digits is part of the name
        EXPECT_EQ(Skips(answer), (Vector<String>{"door.001", "lost", "crate.01"}));
        EXPECT_EQ(Node("models/door.001").GetComponent<ModelRendererComponent>(), nullptr);
        EXPECT_EQ(Node("models/lost").GetComponent<ModelRendererComponent>(), nullptr);
    }

    TEST_F(SceneControlImportTest, ARefusedCallLeavesNoTrace) {
        SceneNode& spawned = Require(_active->CreateNode("Spawned"_intern));
        WriteFile(Root() / "assets/layouts/broken.glb", "not a layout");
        WriteLayout("assets/layouts/blank.glb", R"("nodes":[{"name":"   "}])");
        const String deepId = [this] {
            SceneNode* parent = &_active->GetRootNode();
            // Room for the layout root and one level of the file, which has two
            for (size_t i = 0; i < SceneNodePathLimits::kMaxSegments - 2; ++i) {
                parent = _active->CreateNode("Deep"_intern, parent).Get();
                parent->SetGenerated(false);
            }
            return Format("{}", parent->GetRuntimeId());
        }();

        ExpectRefused({
            {"{}", "invalid_params"},
            {R"({"file":"assets/layouts/level.png"})", "invalid_params"},
            {R"({"file":"config/level.glb"})", "invalid_params"},
            {R"({"file":"assets/../level.glb"})", "invalid_params"},
            {R"({"file":"/tmp/level.glb"})", "invalid_params"},
            {R"({"file":"assets/layouts/level.glb","name":"  "})", "invalid_params"},
            {R"({"file":"assets/layouts/level.glb","name":7})", "invalid_params"},
            {R"({"file":"assets/layouts/level.glb","parent":true})", "invalid_params"},
            {Format(R"({{"file":"{}","parent":{}}})", kLayoutFile, deepId), "invalid_params"},
            {R"({"file":"assets/layouts/level.glb","parent":"Nope"})", "node_not_found"},
            {Format(R"({{"file":"{}","parent":{}}})", kLayoutFile, spawned.GetRuntimeId()), "generated_node"},
            {R"({"file":"assets/layouts/level.glb","name":"Spawned"})", "generated_node"},
            {R"({"file":"assets/layouts/missing.glb"})", "bad_layout"},
            {R"({"file":"assets/layouts/broken.glb"})", "bad_layout"},
            {R"({"file":"assets/layouts/blank.glb"})", "bad_layout"},
        });
        _active = nullptr;
        EXPECT_EQ(Send("scene_import_layout", kImportLevel).ErrorCode(), "no_scene");
    }

    TEST_F(SceneControlImportTest, OutsideTheAuthoringModeOnlyNamesThePoolHoldsGoIn) {
        const String piece = FreshText("importedPiece");
        WriteLayout("assets/layouts/fresh.glb", Format(R"("nodes":[{{"name":"Props"}},{{"name":"{}"}}])", piece));
        // The root is named after the file: known, so that it is the piece that refuses
        const PoolString root = "fresh"_intern;
        ASSERT_FALSE(root.Empty());
        _authoring = false;

        ExpectRefused({{R"({"file":"assets/layouts/fresh.glb"})", "interning"}});
        EXPECT_FALSE(PoolString::Find(piece).has_value());

        WriteLayout("assets/layouts/known.glb", R"("nodes":[{"name":"Props"}])");
        EXPECT_TRUE(Import(R"({"file":"assets/layouts/known.glb","name":"Props"})").changed);
    }

    TEST_F(SceneControlImportTest, InsideAClientsGroupTheImportJoinsItAndARollbackTakesItBack) {
        const String before = Snapshot();
        ASSERT_TRUE(Send("edit_begin", R"({"label":"Level"})").IsOk());

        EXPECT_TRUE(Import().changed);
        EXPECT_EQ(_history.GetSteps().GetStepCount(), 0u);
        ASSERT_TRUE(Send("edit_rollback").IsOk());

        EXPECT_EQ(Snapshot(), before);
    }

    TEST_F(SceneControlImportTest, ImportingAnEditedFileUpdatesByNameAndKeepsWhatTheEditorAdded) {
        Import();
        Edit("scene_add_component", R"({"node":"level/Floor/crate.001","type":"TextComponent"})");
        Edit("scene_add_node", R"({"name":"Sticker","parent":"level/Floor/crate.002"})");
        Edit("scene_set", R"({"node":"level/Sun","component":"DirectionalLightComponent","path":"castShadow","value":true})");
        Edit("scene_set", R"({"node":"level","component":"TransformComponent","path":"x","value":10})");
        const uint64_t moved = Node("level/Floor/crate.002").GetRuntimeId();
        WriteLayout(kLayoutFile, kEditedLevel);
        const String before = Snapshot();
        const size_t steps = _history.GetSteps().GetStepCount();
        const StructureEventCount events;

        const SceneImportLayoutAnswer answer = Import();

        EXPECT_TRUE(answer.changed);
        EXPECT_EQ(answer.added, Vector<String>{"level/Barrel"});
        EXPECT_EQ(answer.updated, (Vector<String>{"level/crate.002", "level/Floor/crate.001"}));
        EXPECT_EQ(answer.kept, (Vector<String>{"level/crate.002/Sticker", "level/Ghost"}));
        EXPECT_EQ(_history.GetSteps().GetStepCount(), steps + 1);
        EXPECT_EQ(events.count, 1u);

        EXPECT_EQ(Node("level/crate.002").GetRuntimeId(), moved);
        EXPECT_EQ(Component<TransformComponent>("level/Floor/crate.001").GetPosition(), Vec3(4.0f, 0.0f, 0.0f));
        EXPECT_NE(Node("level/Floor/crate.001").GetComponent("TextComponent"), nullptr);
        EXPECT_TRUE(Component<DirectionalLightComponent>("level/Sun")._castShadow);
        EXPECT_EQ(Component<TransformComponent>("level").GetPosition(), Vec3(10.0f, 0.0f, 0.0f));

        const String after = Snapshot();
        ASSERT_EQ(_history.Undo(*_active), EditResult::Applied);
        EXPECT_EQ(Snapshot(), before);
        ASSERT_EQ(_history.Redo(*_active), EditResult::Applied);
        EXPECT_EQ(Snapshot(), after);
    }

    TEST_F(SceneControlImportTest, ImportingAnUnchangedFileRecordsNoStepAndKeepsTheRedoTail) {
        Import();
        Edit("scene_set", R"({"node":"level","component":"TransformComponent","path":"x","value":3})");
        ASSERT_EQ(_history.Undo(*_active), EditResult::Applied);
        const size_t steps = _history.GetSteps().GetStepCount();
        const size_t touches = _service.Touches().Size();
        const StructureEventCount events;

        const SceneImportLayoutAnswer answer = Import();

        EXPECT_FALSE(answer.changed);
        EXPECT_TRUE(answer.added.empty());
        EXPECT_TRUE(answer.updated.empty());
        EXPECT_EQ(_history.GetSteps().GetStepCount(), steps);
        EXPECT_TRUE(_history.GetSteps().CanRedo());
        EXPECT_EQ(_service.Touches().Size(), touches);
        EXPECT_EQ(events.count, 0u);
    }

    TEST_F(SceneControlImportTest, ASavedAndReloadedLevelIsStillMatched) {
        Import();
        Edit("scene_save", {});
        _history.Clear();
        _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), MakeFileSystemNodeLoader(_fileSystem));
        _manager->Initialize();
        _active = _manager->GetSceneByName("Main"_intern);
        ASSERT_NE(_active, nullptr);

        const SceneImportLayoutAnswer answer = Import();

        EXPECT_FALSE(answer.changed);
        EXPECT_TRUE(answer.added.empty());
        EXPECT_TRUE(answer.kept.empty());
        EXPECT_EQ(answer.node, "level");
    }

    TEST_F(SceneControlImportTest, OfNamesakesTheOneUnderTheFilesParentIsMatchedElseTheFirstAndNeverAGeneratedOne) {
        Import();
        const uint64_t original = Node("level/Floor/crate.001").GetRuntimeId();
        // Ahead of the original in a depth first walk, and not under the floor
        Edit("scene_add_node", R"({"name":"crate.001","parent":"level","index":0})");
        const uint64_t stray = Node("level/crate.001").GetRuntimeId();
        Edit("scene_remove_node", R"({"node":"level/Lamp"})");
        Require(_active->CreateNode("Lamp"_intern, &Node("level")));

        const SceneImportLayoutAnswer first = Import();

        EXPECT_EQ(Node("level/Floor/crate.001").GetRuntimeId(), original);
        EXPECT_EQ(first.kept, Vector<String>{"level/crate.001"});
        EXPECT_EQ(first.added, Vector<String>{"level/Lamp[1]"});
        EXPECT_TRUE(first.updated.empty());

        // Neither namesake is under the floor now: the first depth first goes back there
        Edit("scene_move_node", Format(R"({{"node":{},"parent":"level/Eye"}})", original));
        const SceneImportLayoutAnswer second = Import();

        EXPECT_EQ(Node("level/Floor/crate.001").GetRuntimeId(), stray);
        EXPECT_EQ(second.kept, Vector<String>{"level/Eye/crate.001"});
    }

    TEST_F(SceneControlImportTest, AComponentTheFileNoLongerGivesIsKeptAndSaidSo) {
        Import();
        // The floor names no model any more, and the sun became a point light
        WriteLayout(kLayoutFile, R"("extensionsUsed":["KHR_lights_punctual"],
            "nodes":[{"name":"Floor","translation":[0,-1,0]},{"name":"Sun","extensions":{"KHR_lights_punctual":{"light":0}}}],
            "extensions":{"KHR_lights_punctual":{"lights":[{"type":"point"}]}})");

        const SceneImportLayoutAnswer answer = Import();

        EXPECT_EQ(Skips(answer), (Vector<String>{"Floor", "Sun"}));
        EXPECT_NE(Node("level/Floor").GetComponent<ModelRendererComponent>(), nullptr);
        EXPECT_NE(Node("level/Sun").GetComponent<DirectionalLightComponent>(), nullptr);
        EXPECT_NE(Node("level/Sun").GetComponent<PointLightComponent>(), nullptr);
    }

    TEST_F(SceneControlImportTest, AMoveThatWouldTakeWhatTheEditorAddedPastTheDepthOfAPathIsRefused) {
        Import();
        SceneNode* deepest = &Node("level/Floor/crate.001");
        for (size_t depth = 3; depth < SceneNodePathLimits::kMaxSegments; ++depth) {
            deepest = _active->CreateNode("Deep"_intern, deepest).Get();
            deepest->SetGenerated(false);
        }
        WriteLayout(kLayoutFile, R"("scenes":[{"nodes":[0]}],
            "nodes":[{"name":"Floor","children":[1]},{"name":"crate.002","children":[2]},{"name":"crate.001"}])");
        const size_t steps = _history.GetSteps().GetStepCount();

        EXPECT_EQ(Send("scene_import_layout", kImportLevel).ErrorCode(), "invalid_params");

        EXPECT_EQ(_history.GetSteps().GetStepCount(), steps);
        EXPECT_EQ(Node("level/Floor/crate.001").GetParent(), &Node("level/Floor"));
    }

}  // namespace BECore::Tests
