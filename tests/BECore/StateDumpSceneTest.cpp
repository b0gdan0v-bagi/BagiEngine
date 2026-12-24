// The scenes of a state dump: what a load brings back, the nodes made at run time included, and that a dump it cannot take whole changes nothing (Dump/SceneDump).

#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/RunDump.h>
#include <BECore/Dump/SceneDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ChangeToRandomColorDebugComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/RunStateNotes.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/StateDumpSceneTest.h>
#include <BECore/UI/UIVars.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <EASTL/algorithm.h>
#include <Events/InputEvents.h>
#include <Events/SceneEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Fuzz/FuzzSeeds.h>
#include <Fuzz/FuzzTargets.h>
#include <Generated/StateDumpSceneTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    void DumpMakerTestComponent::OnAttached() {
        for (int32_t i = 0; i < count; ++i) {
            const IntrusivePtr<SceneNode> part = GetNode().AddChild(PoolString::Intern(Format("Part{}", i).c_str()));
            part->AddComponent(New<TransformComponent>());
            part->AddComponent(New<DumpMakerTestComponent>());
            parts.push_back(part);
        }
        if (!removes.Empty()) {
            SceneNode& root = Require(GetNode().TryGetScene()).GetRootNode();
            root.RemoveChild(FindNodeBelow(root, removes.CStr()));
        }
    }

    void DumpSpawnerTestComponent::OnAttached() {
        SubscribeInScene<SceneEvents::SceneUpdateEvent, &DumpSpawnerTestComponent::OnUpdate>(this);
    }

    void DumpSpawnerTestComponent::OnUpdate(const SceneEvents::SceneUpdateEvent& /*event*/) {
        while (static_cast<int32_t>(made.size()) < shots) {
            made.push_back(GetNode().AddChild("Shot"_intern));
        }
    }

    void DumpSpawnerTestComponent::SaveRunState(ISerializer& serializer, RunStateNotes& notes) {
        serializer.WriteAttribute("made", static_cast<int32_t>(made.size()));
        serializer.WriteAttribute("charges", charges);
        if (holdsAHandle) {
            notes.CannotSave("the handle", "it names something of this run");
        }
    }

    bool DumpSpawnerTestComponent::ReadRunState(IDeserializer& deserializer) {
        const bool hasShots = deserializer.ReadAttribute("made", _dumpedShots);
        const bool hasCharges = deserializer.ReadAttribute("charges", charges);
        return hasShots && hasCharges && _dumpedShots >= 0;
    }

    void DumpSpawnerTestComponent::ApplyRunState(const IComponent& dumped) {
        const DumpSpawnerTestComponent& kept = static_cast<const DumpSpawnerTestComponent&>(dumped);
        charges = kept.charges;
        made.clear();
        for (const IntrusivePtr<SceneNode>& child : GetNode().GetChildren()) {
            if (static_cast<int32_t>(made.size()) < kept._dumpedShots && child->GetName() == "Shot"_intern) {
                made.push_back(child);
            }
        }
    }

    namespace {

        constexpr const char* kScenes = R"(<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="A" layer="2"><components><component type="TransformComponent" x="1" y="2"/></components></node>
    <node name="Maker"><components><component type="DumpMakerTestComponent" count="2"/></components></node>
    <node name="B"><children><node name="B1"/><node name="B2"/></children></node>
  </nodes></scene>
  <scene type="Scene" name="Other"><nodes>
    <node name="Foreign"><components><component type="TransformComponent" x="9"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        struct RestoreListener : SubscriptionHolder {
            RestoreListener() {
                Subscribe<ScenesWillRestoreEvent, &RestoreListener::OnWillRestore>(this);
            }
            void OnWillRestore() {
                ++restores;
                restarting = session != nullptr && session->IsRestarting();
            }
            const PlaySession* session = nullptr;
            int32_t restores = 0;
            bool restarting = false;
        };

        /// @p text with the first @p from in it replaced by @p to
        String Replaced(String text, const String& from, const String& to) {
            const size_t at = text.find(from);
            EXPECT_NE(at, String::npos) << from.c_str() << " is not in " << text.c_str();
            if (at != String::npos) {
                text.replace(at, from.size(), to);
            }
            return text;
        }

    }  // namespace

    class StateDumpSceneTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kScenes));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
            CoreManager::GetSceneEditHistory().Clear();
        }

        void TearDown() override {
            _session.Reset();
            CoreManager::GetSceneEditHistory().Clear();
            CoreManager::GetUIVars().Clear();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        /// The dump of the scenes as the text of a file
        String Dump() {
            const auto text = SerializeStateDump(CaptureStateDump("TestApp", *_manager));
            EXPECT_TRUE(text.has_value());
            return text.value_or(String{});
        }

        std::expected<Vector<StateDumpUnsaved>, StateDumpError> TryLoad(const String& text) {
            const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
            if (!dump) {
                return std::unexpected(dump.error());
            }
            return LoadStateDump(*dump, _session);
        }

        void Load(const String& text) {
            const auto loaded = TryLoad(text);
            ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        }

        Scene& Main() {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        SceneNode& Node(const char* name, PoolString scene = "Main"_intern) {
            SceneNode* node = FindNodeBelow(Require(_manager->GetSceneByName(scene)).GetRootNode(), name);
            EXPECT_NE(node, nullptr) << name;
            return Require(node);
        }

        TransformComponent& Transform(const char* name, PoolString scene = "Main"_intern) {
            return Require(Node(name, scene).GetComponent<TransformComponent>());
        }

        DumpMakerTestComponent& Maker(const char* name = "Maker") {
            return Require(Node(name).GetComponent<DumpMakerTestComponent>());
        }

        float X(const char* name, PoolString scene = "Main"_intern) {
            return Transform(name, scene).GetPosition2D().x;
        }

        DumpSpawnerTestComponent& AddSpawner(const char* name, int32_t shots) {
            const IntrusivePtr<DumpSpawnerTestComponent> spawner = New<DumpSpawnerTestComponent>();
            spawner->shots = shots;
            Node(name).AddComponent(spawner);
            return *spawner;
        }

        DumpSpawnerTestComponent& Spawner(const char* name) {
            return Require(Node(name).GetComponent<DumpSpawnerTestComponent>());
        }

        PlaySession _session;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(StateDumpSceneTest, TheValuesOfEverySceneAndTheActiveOneComeBack) {
        _manager->SetActiveScene("Other"_intern);
        MoveToX(Transform("A"), 50.0f);
        Node("A").SetLayer(7);
        Maker().hits = 5;
        Maker().SetEnabled(false);
        MoveToX(Transform("Foreign", "Other"_intern), 33.0f);
        // What a load of content makes of a component type the build does not have
        Node("B1").AddComponent(New<IComponent>());
        const String dumped = Dump();

        MoveToX(Transform("A"), -1.0f);
        Node("A").SetLayer(0);
        Maker().hits = 99;
        Maker().SetEnabled(true);
        MoveToX(Transform("Foreign", "Other"_intern), 0.0f);
        _manager->SetActiveScene("Main"_intern);
        Load(dumped);

        EXPECT_FLOAT_EQ(X("A"), 50.0f);
        EXPECT_EQ(Node("A").GetLayer(), 7);
        EXPECT_EQ(Maker().hits, 5);
        EXPECT_FALSE(Maker().IsEnabled());
        EXPECT_FLOAT_EQ(X("Foreign", "Other"_intern), 33.0f);
        EXPECT_EQ(Require(_manager->GetActiveScene()).GetName(), "Other"_intern);
        EXPECT_EQ(Dump(), dumped);
    }

    TEST_F(StateDumpSceneTest, ANodeMadeWithAddChildComesBackOnce) {
        const IntrusivePtr<SceneNode> shot = Node("A").AddChild("Shot"_intern);
        shot->AddComponent(New<TransformComponent>());
        (void)shot->AddChild("Trail"_intern);
        MoveToX(Require(shot->GetComponent<TransformComponent>()), 4.0f);
        const String dumped = Dump();

        MoveToX(Require(shot->GetComponent<TransformComponent>()), 8.0f);
        (void)Node("A").AddChild("Shot"_intern);
        Load(dumped);
        Load(dumped);

        ASSERT_EQ(Node("A").GetChildren().size(), 1u);
        EXPECT_EQ(TreeOf(Node("Shot")), String("Trail"));
        EXPECT_TRUE(Node("Shot").IsGenerated());
        EXPECT_FLOAT_EQ(X("Shot"), 4.0f);
    }

    TEST_F(StateDumpSceneTest, TheNodesAComponentMakesAreMatchedNotDoubled) {
        DumpMakerTestComponent& first = Maker("Part0");
        first.hits = 3;
        first.SetEnabled(false);
        MoveToX(Transform("Part1"), 40.0f);
        Node("Part1").AddComponent(New<RectComponent>());
        (void)Node("Maker").AddChild("Spawned"_intern);
        const String dumped = Dump();

        Load(dumped);

        ASSERT_EQ(Node("Maker").GetChildren().size(), 3u);
        const DumpMakerTestComponent& maker = Maker();
        ASSERT_EQ(maker.parts.size(), 2u);
        EXPECT_EQ(maker.parts[0].Get(), &Node("Part0")) << "what the maker holds is the node in the tree";
        EXPECT_EQ(maker.parts[1].Get(), &Node("Part1"));
        EXPECT_FLOAT_EQ(X("Part1"), 40.0f);
        EXPECT_TRUE(Node("Part1").GetComponent<RectComponent>());
        const DumpMakerTestComponent& restored = Maker("Part0");
        EXPECT_EQ(restored.hits, 3);
        EXPECT_FALSE(restored.IsEnabled());
        EXPECT_EQ(restored.written, (Vector<String>{"hits", "enabled"}));
        EXPECT_TRUE(Maker("Part1").written.empty()) << "a component that holds its values already is not written";
        EXPECT_EQ(Dump(), dumped);
    }

    TEST_F(StateDumpSceneTest, WhatWasRemovedOfAMakersNodesStaysRemoved) {
        Node("Maker").RemoveChild(&Node("Part0"));
        Node("Part1").RemoveComponent("TransformComponent"_intern);
        const String dumped = Dump();

        Load(dumped);

        ASSERT_EQ(Node("Maker").GetChildren().size(), 1u);
        EXPECT_EQ(Node("Maker").GetChildren().front()->GetName(), "Part1"_intern);
        EXPECT_FALSE(Node("Part1").GetComponent<TransformComponent>());
    }

    TEST_F(StateDumpSceneTest, VisibilityDrawKeyFlagsAndSiblingOrderComeBack) {
        SceneNode& root = Main().GetRootNode();
        Node("B1").SetVisible(false);
        Node("B2").SetDrawKey(3);
        Node("A").SetEditorFlags(EditorFlags::Locked);
        Node("B").SetSourceRef("nodes/Panel"_intern);
        ASSERT_TRUE(Main().MoveNode(Node("B2"), &Node("B"), 0));
        ASSERT_TRUE(Main().MoveNode(Node("Part1"), &Node("Maker"), 0));
        const IntrusivePtr<SceneNode> front = Main().CreateNode("Front"_intern);
        ASSERT_TRUE(Main().MoveNode(*front, &root, 0));
        const String tree = TreeOf(root);
        const String dumped = Dump();

        Node("B1").SetVisible(true);
        Node("B2").SetDrawKey(0);
        Node("A").SetEditorFlags(EditorFlags::None);
        Node("B").SetSourceRef({});
        ASSERT_TRUE(Main().MoveNode(*front, &root));
        Load(dumped);

        EXPECT_EQ(TreeOf(Main().GetRootNode()), tree);
        EXPECT_FALSE(Node("B1").IsVisible());
        EXPECT_EQ(Node("B2").GetDrawKey(), 3);
        EXPECT_EQ(Node("A").GetEditorFlags(), EditorFlags::Locked);
        EXPECT_EQ(Node("B").GetSourceRef(), "nodes/Panel"_intern);
    }

    TEST_F(StateDumpSceneTest, WhatWasRemovedStaysRemovedAndWhatWasAddedIsThere) {
        Node("B").RemoveChild(&Node("B1"));
        Node("A").RemoveComponent("TransformComponent"_intern);
        Node("B2").AddComponent(New<RectComponent>());
        Main().RemoveNodeLater(Node("Maker"));
        const String dumped = Dump();

        Load(dumped);

        EXPECT_EQ(TreeOf(Main().GetRootNode()), String("A B B2."));
        EXPECT_FALSE(Node("A").GetComponent<TransformComponent>());
        EXPECT_TRUE(Node("B2").GetComponent<RectComponent>());
    }

    TEST_F(StateDumpSceneTest, ADumpThatCannotBeTakenWholeChangesNothing) {
        const String dumped = Dump();
        MoveToX(Transform("A"), 70.0f);
        const IntrusivePtr<SceneNode> kept(&Node("A"));
        const RestoreListener listener;

        const auto refused = [&](const String& text, StringView said) {
            const auto loaded = TryLoad(text);
            ASSERT_FALSE(loaded.has_value()) << "expected: " << said.data();
            EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid);
            EXPECT_NE(loaded.error().detail.find(said.data(), 0, said.size()), String::npos) << loaded.error().detail.c_str();
        };
        // Every fault is in the second scene, after a whole first one
        const size_t other = dumped.find("<scene name=\"Other\"");
        ASSERT_NE(other, String::npos);
        const auto spoiled = [&](const String& from, const String& to) { return dumped.substr(0, other) + Replaced(dumped.substr(other), from, to); };
        refused(spoiled("type=\"TransformComponent\"", "type=\"NoSuchComponent\""), "unknown type 'NoSuchComponent'");
        refused(spoiled("x=\"9\"", "x=\"nine\""), "Foreign");
        refused(spoiled("name=\"Foreign\"", "name=\"Foreign\" run-drawKey=\"first\""), "run value");
        refused(spoiled("name=\"Foreign\"", "name=\"Foreign\" type=\"NoSuchNode\""), "Foreign");
        refused(spoiled("<components>", "<components><other/>"), "something but <component>");
        refused(spoiled("<components>", "<components at=\"1\">"), "has an attribute");
        refused(spoiled("<components>", "<component2/><components>"), "component2");
        refused(spoiled("x=\"9\"", "x=\"9\" xPos=\"55\""), "xPos");
        refused(spoiled("name=\"Foreign\"", "name=\"Foreign\" run-visble=\"false\""), "run-visble");
        refused(spoiled("<scene name=\"Other\"", "<scene name=\"Absent\""), "'Absent' of the dump is not loaded");
        refused(spoiled("</scene>", "</scene><scene name=\"Main\"><node name=\"Root\"/></scene>"), "twice");
        refused(Replaced(dumped, "active=\"Main\"", "active=\"None\""), "active scene");
        refused(Replaced(Replaced(dumped, "<scenes ", "<!-- "), "</scenes>", " -->"), "no <scenes>");

        EXPECT_EQ(listener.restores, 0);
        EXPECT_EQ(kept.Get(), &Node("A"));
        EXPECT_FLOAT_EQ(X("A"), 70.0f);
    }

    TEST_F(StateDumpSceneTest, AValueOutsideItsRangeComesBack) {
        Maker().share = 2.0f;
        const String dumped = Dump();
        Maker().share = 0.5f;

        Load(dumped);

        EXPECT_FLOAT_EQ(Maker().share, 2.0f);
    }

    TEST_F(StateDumpSceneTest, WhatAComponentKeepsOutsideItsFieldsComesBackAndWhatItCannotKeepIsARow) {
        DumpSpawnerTestComponent& spawner = AddSpawner("B2", 0);
        spawner.charges = 3;
        spawner.holdsAHandle = true;
        const StateDump captured = CaptureStateDump("TestApp", *_manager);
        const String dumped = Dump();

        spawner.charges = 9;
        Load(dumped);

        EXPECT_EQ(Spawner("B2").charges, 3);
        const auto row =
            eastl::find_if(captured.unsaved.begin(), captured.unsaved.end(), [](const StateDumpUnsaved& unsaved) { return unsaved.what == "the handle (DumpSpawnerTestComponent on 'Main/B/B2')"; });
        ASSERT_NE(row, captured.unsaved.end());
        EXPECT_EQ(row->why, String("it names something of this run"));
    }

    TEST_F(StateDumpSceneTest, TheNodesAComponentTakesBackAreNotMadeASecondTime) {
        AddSpawner("B2", 2);
        _manager->UpdateAll();
        ASSERT_EQ(Node("B2").GetChildren().size(), 2u);
        const String dumped = Dump();

        for (int32_t load = 0; load < 2; ++load) {
            Load(dumped);
            _manager->UpdateAll();
            _manager->UpdateAll();

            EXPECT_EQ(Node("B2").GetChildren().size(), 2u);
            ASSERT_EQ(Spawner("B2").made.size(), 2u);
            EXPECT_EQ(Spawner("B2").made[0].Get(), Node("B2").GetChildren().front().Get());
            EXPECT_EQ(Dump(), dumped);
        }
    }

    TEST_F(StateDumpSceneTest, ARunStateThatCannotBeTakenRefusesTheDumpAndChangesNothing) {
        AddSpawner("B2", 0).charges = 3;
        const String dumped = Dump();
        Spawner("B2").charges = 9;
        const IntrusivePtr<SceneNode> kept(&Node("B2"));
        const RestoreListener listener;

        const auto refused = [&](const String& from, const String& to, StringView said) {
            const auto loaded = TryLoad(Replaced(dumped, from, to));
            ASSERT_FALSE(loaded.has_value()) << "expected: " << said.data();
            EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid);
            EXPECT_NE(loaded.error().detail.find(said.data(), 0, said.size()), String::npos) << loaded.error().detail.c_str();
        };
        const String state = "<component type=\"DumpSpawnerTestComponent\" made=";
        refused("charges=\"3\"", "charges=\"three\"", "cannot be read");
        refused("charges=\"3\"", "charges=\"3\" extra=\"1\"", "extra");
        refused("charges=\"3\"", "", "not one the component takes");
        refused(state, "<component type=\"NoSuchComponent\" made=", "which it does not have");
        refused(state, "<component type=\"TransformComponent\" made=", "which it does not have");
        refused(state, "<other/>" + state, "something but <component>");
        refused(state, "<component type=\"DumpSpawnerTestComponent\" made=\"0\" charges=\"1\"/>" + state, "two run states");
        refused("<runState>", "<runState at=\"1\">", "has an attribute");
        refused("<runState>", "<runState/><runState>", "more than one <runState>");
        // A component with no run state of its own takes none
        refused("<node name=\"B1\" />", "<node name=\"B1\"><components><component type=\"RectComponent\"/></components><runState><component type=\"RectComponent\"/></runState></node>",
                "not one the component takes");

        EXPECT_EQ(listener.restores, 0);
        EXPECT_EQ(kept.Get(), &Node("B2"));
        EXPECT_EQ(Spawner("B2").charges, 9);
    }

    TEST_F(StateDumpSceneTest, AGeneratorDrawsAfterALoadWhatItDrewAfterTheDump) {
        Node("A").AddComponent(New<QuadRendererComponent>());
        Node("A").AddComponent(New<ChangeToRandomColorDebugComponent>());
        const auto paint = [&] {
            InputEvents::ActionEvent::Emit("Paint"_intern);
            const Color color = Require(Node("A").GetComponent<QuadRendererComponent>())._color;
            return Format("{} {} {}", color.r, color.g, color.b);
        };
        const String first = paint();
        const String dumped = Dump();
        const String next = paint();
        ASSERT_NE(next, first);
        (void)paint();

        Load(dumped);

        EXPECT_EQ(paint(), next);
    }

    TEST_F(StateDumpSceneTest, ANodeThatCannotBeMadeIsNamedByTheLoad) {
        const IntrusivePtr<SceneNode> late = Node("A").AddChild("Late"_intern);
        late->AddComponent(New<DumpMakerTestComponent>());
        (void)Node("B").AddChild("Later"_intern);
        // `Late` is made again before `Later`, and its component then takes `B` out: `Later` has nowhere to go
        const String whole = Dump();
        const size_t at = whole.find("name=\"Late\"");
        ASSERT_NE(at, String::npos);
        const String dumped = whole.substr(0, at) + Replaced(whole.substr(at), "removes=\"\"", "removes=\"B\"");
        MoveToX(Transform("A"), 70.0f);

        const auto lost = TryLoad(dumped);

        ASSERT_TRUE(lost.has_value()) << lost.error().detail.c_str();
        ASSERT_EQ(lost->size(), 1u);
        EXPECT_EQ((*lost)[0].what, String("nodes"));
        EXPECT_FLOAT_EQ(X("A"), 1.0f);
    }

    // The reader refuses what nothing reads, so what a component writes and does not read back would make every dump of it unloadable
    TEST_F(StateDumpSceneTest, TheDumpOfEveryComponentTypeReads) {
        AbstractFactory<IComponent>& factory = AbstractFactory<IComponent>::GetInstance();
        for (const ClassMeta& meta : factory.GetRegisteredTypes()) {
            const IntrusivePtr<IComponent> component = factory.Create(meta);
            ASSERT_TRUE(component) << meta.typeName.data();
            pugi::xml_document body;
            pugi::xml_node scenes = body.append_child(kStateDumpScenesPart);
            scenes.append_attribute("active").set_value("");
            pugi::xml_node scene = scenes.append_child("scene");
            scene.append_attribute("name").set_value("Main");
            AppendComponentElement(scene.append_child("node").append_child("components"), *component, NodeWriteOptions{.keepUnsavedFields = true});

            const auto read = SceneDump::Read(body);

            EXPECT_TRUE(read.has_value()) << meta.typeName.data() << ": " << read.error().detail.c_str();
        }
    }

    TEST_F(StateDumpSceneTest, AStopAfterALoadReturnsTheAuthoredScenes) {
        _session.BeginEditing();
        _session.Play(false);
        MoveToX(Transform("A"), 50.0f);
        const String dumped = Dump();
        MoveToX(Transform("A"), 60.0f);
        RestoreListener listener;
        listener.session = &_session;

        Load(dumped);
        EXPECT_TRUE(listener.restarting) << "a holder of pointers into the scenes is told as by a restart of the run";
        EXPECT_EQ(_session.GetState(), PlayState::Play);
        EXPECT_FLOAT_EQ(X("A"), 50.0f);
        _session.Stop();

        EXPECT_FLOAT_EQ(X("A"), 1.0f);
    }

    // A seed that is refused would leave the fuzzer in front of the scene reader
    TEST_F(StateDumpSceneTest, TheFuzzSeedsThatShouldReadAreReadWhole) {
        size_t read = 0;
        for (const Fuzz::FuzzSeedFile& seed : Fuzz::MakeGeneratedSeeds()) {
            if (StringView{seed.name}.substr(0, 5) != "dump-") {
                continue;
            }
            const Vector<uint8_t> bytes = Fuzz::WithBuildDumpStamps(seed.bytes.data(), seed.bytes.size());
            const auto dump = ParseStateDump({bytes.data(), bytes.size()}, Fuzz::kFuzzDumpApp);
            ASSERT_TRUE(dump.has_value()) << seed.name.c_str() << ": " << dump.error().detail.c_str();
            const auto scenes = SceneDump::Read(dump->body);
            EXPECT_TRUE(scenes.has_value()) << seed.name.c_str() << ": " << scenes.error().detail.c_str();
            const auto run = RunDump::Read(dump->body);
            EXPECT_TRUE(run.has_value()) << seed.name.c_str() << ": " << run.error().detail.c_str();
            ++read;
        }
        EXPECT_GT(read, 0u);
    }

}  // namespace BECore::Tests
