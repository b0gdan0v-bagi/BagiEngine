#include <Apps/AppText.h>
#include <Apps/IControllableApp.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/UI/UIDropdown.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UITextComponent.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/ScopedContentMount.h>
#include <Demo/DemoGame.h>
#include <Events/InputEvents.h>
#include <Physics/PhysicsSimulation.h>
#include <Stress/Components/StressCrowdComponent.h>
#include <Stress/Components/StressEntitiesComponent.h>
#include <Stress/Components/StressPhysics3DComponent.h>
#include <Stress/Components/StressPhysicsComponent.h>
#include <Stress/Components/StressSpritesComponent.h>
#include <Stress/Components/StressStateComponent.h>
#include <Stress/Components/StressUiComponent.h>
#include <Stress/RmlUi/StressRmlUiComponent.h>
#include <Stress/StressContext.h>
#ifdef STRESS_WITH_RMLUI
#include <RmlUiHost/RmlUiRuntime.h>
#endif
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kSwitcherNode = "SceneSwitcher";
        constexpr const char* kPanelNode = "StressPanel";
        constexpr const char* kFieldNode = "Field";
        constexpr const char* kPlateElement = "StressPlate";
        constexpr int kFramesToBuild = 6;
        constexpr int kFramesAway = 12;

    }  // namespace

    /// The stress scenes of the shipped scene file: each has its state, the dropdown and the panel, builds its field with the small count when it shows
    /// and lets go of what runs outside it when another scene shows. The renderer has a GPU device, so the 3D scenes build
    class DemoStressScenesTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            // The tile of `StressRide` is a node file the world reads while it runs; on the manual clock it reads in the update, so that no read
            // is under way when the layer goes
            _config.emplace(MountPoints::config, DemoRoot() / "config");
            ASSERT_TRUE(_config->IsMounted());
            CoreManager::GetControlService().SetManualClock(true);
            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            _renderer->width = kStressViewWidth;
            _renderer->height = kStressViewHeight;
            if (WithDevice()) {
                GiveDevice();
            }
            // The Puppet of the demo scene binds its sprites at the first update, and these tests load no texture: what that logs is no business of
            // the cases that count the log
            Update();
        }

        /// False in the cases that want the renderer of a build with no 3D
        virtual bool WithDevice() const {
            return true;
        }

        void TearDown() override {
            DemoSceneFixture::TearDown();
            CoreManager::GetUIStrings().Clear();
            CoreManager::GetControlService().SetManualClock(false);
            _config.reset();
        }

        DemoGame& Game() const {
            return BECore::Tests::Require(AppManager::GetInstance().GetActive()->Cast<DemoGame>());
        }

        Scene& SceneNamed(PoolString name) const {
            return BECore::Tests::Require(_manager->GetSceneByName(name));
        }

        void Frames(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
        }

        /// Shows @p name through the game and runs the frames that build its field
        void Show(PoolString name) {
            Game().SwitchScene(name);
            ASSERT_EQ(GetScene().GetName(), name);
            Frames(kFramesToBuild);
        }

        /// What the shown stress scene with a count holds: sprites, nodes, labels, balls, RmlUi documents, the cubes (the instances of a frame drawn now, less the floor)
        /// or the characters or tiles under `Field`, the pieces of the ride
        size_t Built() {
            const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
            const PoolString name = GetScene().GetName();
            if (name == Stress::StressNames::cubes) {
                // The first draw of a frame is every instance into the shadow map: the cubes and the floor
                const size_t first = _device->draws.size();
                Draw();
                return _device->draws.size() > first ? _device->draws[first].instanceCount - 1 : 0;
            }
            if (name == Stress::StressNames::crowd || name == Stress::StressNames::terrain) {
                return field.GetChildren().size();
            }
            if (name == Stress::StressNames::ride) {
                return field.GetComponent<WorldStreamingComponent>()->GetPieces().size();
            }
            if (name == Stress::StressNames::vegetation) {
                size_t plants = 0;
                for (const auto& node : field.GetChildren()) {
                    plants += node->GetComponent<ModelScatterComponent>()->_places.size();
                }
                return plants;
            }
            if (name == Stress::StressNames::sprites) {
                return field.GetComponent<Stress::StressSpritesComponent>()->GetObjectCount();
            }
            if (name == Stress::StressNames::entities) {
                return field.GetComponent<Stress::StressEntitiesComponent>()->GetEntityCount();
            }
            if (name == Stress::StressNames::ui) {
                return field.GetComponent<Stress::StressUiComponent>()->GetLabelCount();
            }
            if (name == Stress::StressNames::rmlui) {
                return field.GetComponent<Stress::StressRmlUiComponent>()->GetDocumentCount();
            }
            if (name == Stress::StressNames::physics3d) {
                return field.GetComponent<Stress::StressPhysics3DComponent>()->GetObjectCount();
            }
            return field.GetComponent<Stress::StressPhysicsComponent>()->GetBallCount();
        }

        UICanvasComponent& PanelCanvas() const {
            return Component<UICanvasComponent>(kPanelNode);
        }

        /// The count the shown stress scene's state holds
        uint32_t StateCount() const {
            return BECore::Tests::Require(Stress::FindStressContext(GetScene())).GetState().GetCount();
        }

        String VariableOf(PoolString name) const {
            return String(CoreManager::GetUIVars().Get(name));
        }

        IControllableApp& Control() const {
            IControllableApp* const control = AppManager::GetInstance().GetActive()->AsControllable();
            EXPECT_NE(control, nullptr);
            return *control;
        }

        String State() const {
            return BECore::Tests::Require(StateText(Control()));
        }

        UICanvasComponent& Switcher() const {
            return Component<UICanvasComponent>(kSwitcherNode);
        }

        /// Opens the dropdown of the shown scene and clicks the option of @p scene, then runs the frame that follows
        void Choose(PoolString scene) {
            ASSERT_NO_FATAL_FAILURE(ClickOn(Switcher(), kSwitcherNode));
            ASSERT_NO_FATAL_FAILURE(ClickOn(Switcher(), scene.CStr()));
            Update();
        }

        Optional<BECore::Tests::ScopedContentLayer> _config;
    };

    TEST_F(DemoStressScenesTest, EveryStressSceneOfTheFileHasItsRowItsStateTheDropdownAndThePanel) {
        size_t stressScenes = 0;
        for (const auto& scene : _manager->GetScenes()) {
            if (!scene->GetName().ToStringView().starts_with("Stress")) {
                continue;
            }
            ++stressScenes;
            const DemoStressScene* const row = DemoStressNames::Find(scene->GetName());
            ASSERT_NE(row, nullptr) << scene->GetName().CStr() << " has no row in DemoStressNames";
            EXPECT_GE(row->cap, row->count);

            const SceneNode* const state = BECore::Tests::FindNodeBelow(scene->GetRootNode(), DemoStressNames::stateNode.View());
            ASSERT_NE(state, nullptr) << scene->GetName().CStr();
            const auto component = state->GetComponent<Stress::StressStateComponent>();
            ASSERT_TRUE(component) << scene->GetName().CStr();
            EXPECT_EQ(component->_count, row->count) << scene->GetName().CStr();
            EXPECT_NE(BECore::Tests::FindNodeBelow(scene->GetRootNode(), kSwitcherNode), nullptr) << scene->GetName().CStr();
            EXPECT_NE(BECore::Tests::FindNodeBelow(scene->GetRootNode(), kPanelNode), nullptr) << scene->GetName().CStr();
        }
        EXPECT_EQ(stressScenes, std::size(DemoStressNames::scenes));
    }

    TEST_F(DemoStressScenesTest, TheGameShowsEachStressSceneWithItsSmallCountAndBackToTheDemo) {
        const BECore::Tests::LogRecorder log;
        for (const DemoStressScene& row : DemoStressNames::scenes) {
            if (!IsOffered(row)) {
                continue;
            }
            SCOPED_TRACE(row.scene.data());
            ASSERT_NO_FATAL_FAILURE(Show(PoolString::Intern(row.scene)));
            if (row.counted) {
                EXPECT_EQ(Built(), row.count);
            }
            ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        }
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u) << "a renderer that draws 3D makes no error";
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
        EXPECT_TRUE(_device->errors.empty());
    }

    TEST_F(DemoStressScenesTest, TheDropdownShowsEachStressSceneWithItsSmallCountAndBack) {
        Update();
        for (const DemoStressScene& row : DemoStressNames::scenes) {
            if (!IsOffered(row)) {
                continue;
            }
            SCOPED_TRACE(row.scene.data());
            const PoolString scene = PoolString::Intern(row.scene);
            ASSERT_NO_FATAL_FAILURE(Choose(scene));
            ASSERT_EQ(GetScene().GetName(), scene);
            Frames(kFramesToBuild);
            if (row.counted) {
                EXPECT_EQ(Built(), row.count);
            }
            ASSERT_NO_FATAL_FAILURE(Choose(DemoNames::scene));
            ASSERT_EQ(GetScene().GetName(), DemoNames::scene);
        }
    }

    TEST_F(DemoStressScenesTest, LeavingTheEntitiesSceneEndsItsTweensAndShowingItBuildsThemAgain) {
        Frames(kFramesToBuild);
        const size_t before = CoreManager::GetTweens().GetActiveCount();

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::entities));
        const size_t entities = Built();
        ASSERT_GT(entities, 0u);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), before + entities);

        ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), before);
        const SceneNode& field = *BECore::Tests::FindNodeBelow(SceneNamed(Stress::StressNames::entities).GetRootNode(), kFieldNode);
        EXPECT_TRUE(field.GetChildren().empty());

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::entities));
        EXPECT_EQ(Built(), entities);
        EXPECT_EQ(CoreManager::GetTweens().GetActiveCount(), before + entities);
    }

    TEST_F(DemoStressScenesTest, TheEntityNodesOfTheDemoCarryAQuadEach) {
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::entities));
        const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
        ASSERT_GT(field.GetChildren().size(), 0u);
        for (const auto& node : field.GetChildren()) {
            EXPECT_TRUE(node->GetComponent<QuadRendererComponent>());
        }
    }

    TEST_F(DemoStressScenesTest, TheOtherStressScenesAreStillWhileAnotherSceneShows) {
        for (const PoolString scene : Vector<PoolString>{Stress::StressNames::sprites, Stress::StressNames::ui, Stress::StressNames::physics, Stress::StressNames::physics3d}) {
            SCOPED_TRACE(scene.CStr());
            ASSERT_NO_FATAL_FAILURE(Show(scene));
            const uint64_t shown = ReflectedHash(SceneNamed(scene));
            ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
            Frames(kFramesAway);
            EXPECT_EQ(ReflectedHash(SceneNamed(scene)), shown) << "the scene moved while it was not shown";
        }
    }

    TEST_F(DemoStressScenesTest, TheStressPhysicsWorldSimulatesWhenShownAfterTheDemoPhysics) {
        ASSERT_NO_FATAL_FAILURE(Show(DemoPhysicsNames::scene));
        Frames(kFramesAway);
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::physics));
        Frames(kFramesAway);

        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        // The balls and the box of the walls and the field's own body
        const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
        EXPECT_GE(report.bodies, static_cast<int32_t>(field.GetChildren().size()));
        const auto firstBall = field.GetChildren().front()->GetComponent<TransformComponent>();
        const Vec2 start = firstBall->GetPosition2D();
        Frames(kFramesAway);
        EXPECT_NE(firstBall->GetPosition2D().y, start.y) << "the balls of the stress scene do not fall";
    }

    TEST_F(DemoStressScenesTest, TheObjectsOfTheStress3DPhysicsSceneFallInTheWorldOfTheDemo) {
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::physics3d));
        const PhysicsSimulationReport report = PhysicsSimulation::GetInstance().MakeReport();
        EXPECT_TRUE(report.built);
        const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
        EXPECT_GE(report.bodies, static_cast<int32_t>(DemoStressNames::Find(Stress::StressNames::physics3d)->count));
        const auto first = field.GetChildren().front()->GetComponent<TransformComponent>();
        const float start = first->GetPosition().y;
        Frames(kFramesAway);
        EXPECT_NE(first->GetPosition().y, start) << "the objects of the 3D stress scene do not move";
    }

    TEST_F(DemoStressScenesTest, ThePanelShowsTheCountAndItsSliderChangesTheBuiltCount) {
        for (const DemoStressScene& row : DemoStressNames::scenes) {
            if (!row.counted || !IsOffered(row)) {
                continue;
            }
            SCOPED_TRACE(row.scene.data());
            ASSERT_NO_FATAL_FAILURE(Show(PoolString::Intern(row.scene)));
            EXPECT_EQ(VariableOf(DemoStressNames::countVar), Format("{}", row.count).c_str());
            const auto& slider = BECore::Tests::Require(ElementOf(PanelCanvas(), DemoStressNames::countElement.View().data()).GetComponent<UISliderComponent>());
            EXPECT_EQ(slider.minValue, 1.0f);
            EXPECT_EQ(slider.maxValue, static_cast<float>(row.cap)) << "the range is the scene's cap";

            // A press in the middle of the slider asks for a count of its own, which the game answers
            ASSERT_NO_FATAL_FAILURE(ClickOn(PanelCanvas(), DemoStressNames::countElement.View().data()));
            Frames(kFramesToBuild);
            const uint32_t asked = StateCount();
            EXPECT_NE(asked, row.count);
            EXPECT_GE(asked, 1u);
            EXPECT_LE(asked, row.cap);
            EXPECT_EQ(Built(), asked);
            EXPECT_EQ(VariableOf(DemoStressNames::countVar), Format("{}", asked).c_str());
            const UITextComponent& label = BECore::Tests::Require(ElementOf(PanelCanvas(), "StressLabel").GetComponent<UITextComponent>());
            EXPECT_EQ(CoreManager::GetUIStrings().Resolve(label.text), "Objects: {demoStressCount}") << "the label names the variable the panel publishes";
            ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        }
    }

    TEST_F(DemoStressScenesTest, TheSlidersActionPastTheCapOrNoNumberKeepsTheCapOrTheCount) {
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::ui));
        const DemoStressScene& row = *DemoStressNames::Find(Stress::StressNames::ui);
        InputEvents::ActionEvent::Emit(DemoStressNames::countAction, "100000"_intern);
        Frames(kFramesToBuild);
        EXPECT_EQ(StateCount(), row.cap);
        EXPECT_EQ(Built(), row.cap);

        InputEvents::ActionEvent::Emit(DemoStressNames::countAction, "many"_intern);
        EXPECT_EQ(StateCount(), row.cap) << "a text that is no number changes nothing";
        InputEvents::ActionEvent::Emit(DemoStressNames::countAction, "-5"_intern);
        EXPECT_EQ(StateCount(), 1u) << "a number below the range is the minimum";
    }

    TEST_F(DemoStressScenesTest, TheControlStateAndActionsFollowTheShownStressScene) {
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::ui));
        EXPECT_EQ(State(), Format(R"({{"count":60,"maxCount":600,"scene":"StressUi","scenes":[{}]}})", ScenesText()));
        const String actions = BECore::Tests::Require(ActionsText(Control()));
        EXPECT_NE(actions.find(R"({"count":30,"type":"set_count"},{"count":120,"type":"set_count"})"), String::npos) << actions.c_str();

        ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        EXPECT_EQ(State().find("count"), String::npos) << "the demo's own scenes keep their state";
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())).find("set_count"), String::npos);
    }

    TEST_F(DemoStressScenesTest, SetCountChangesTheBuiltCountAndMovesTheVersionOnlyWhenTheCountChanges) {
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::sprites));
        const uint64_t before = Control().GetStateVersion();

        EXPECT_EQ(BECore::Tests::Require(PerformActionText(Control(), R"({"count":42,"type":"set_count"})")), R"({"count":42})");
        Frames(kFramesToBuild);
        EXPECT_EQ(Built(), 42u);
        const uint64_t after = Control().GetStateVersion();
        EXPECT_GT(after, before);
        EXPECT_NE(State().find(R"("count":42,)"), String::npos);

        EXPECT_TRUE(PerformActionText(Control(), R"({"count":42,"type":"set_count"})").has_value()) << "the count that shows is accepted";
        EXPECT_EQ(Control().GetStateVersion(), after);

        const uint32_t cap = DemoStressNames::Find(Stress::StressNames::sprites)->cap;
        EXPECT_TRUE(PerformActionText(Control(), Format(R"({{"count":{},"type":"set_count"}})", cap).c_str()).has_value()) << "the cap is accepted";
        EXPECT_EQ(StateCount(), cap);
    }

    TEST_F(DemoStressScenesTest, ASetCountThatIsRefusedChangesNothing) {
        const auto expectRefused = [&](const char* action, StringView code) {
            const auto outcome = PerformActionText(Control(), action);
            ASSERT_FALSE(outcome.has_value()) << action;
            EXPECT_EQ(StringView(outcome.error().code), code) << action;
        };
        expectRefused(R"({"count":5,"type":"set_count"})", AppControlErrors::kIllegalAction);  // the demo's own scene shows

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::physics));
        const uint64_t before = Control().GetStateVersion();
        const uint32_t cap = DemoStressNames::Find(Stress::StressNames::physics)->cap;
        expectRefused(R"({"count":0,"type":"set_count"})", ControlErrors::kInvalidParams);
        expectRefused(R"({"count":-3,"type":"set_count"})", ControlErrors::kInvalidParams);
        expectRefused(Format(R"({{"count":{},"type":"set_count"}})", cap + 1).c_str(), ControlErrors::kInvalidParams);
        expectRefused(R"({"count":2.5,"type":"set_count"})", ControlErrors::kInvalidParams);
        expectRefused(R"({"count":"ten","type":"set_count"})", ControlErrors::kInvalidParams);
        expectRefused(R"({"type":"set_count"})", ControlErrors::kInvalidParams);
        EXPECT_EQ(StateCount(), DemoStressNames::Find(Stress::StressNames::physics)->count);
        EXPECT_EQ(Control().GetStateVersion(), before);
    }

    TEST_F(DemoStressScenesTest, TheSliderAndSetCountChangeTheBuiltCountOfTheScenesIn3D) {
        for (const PoolString scene : Vector<PoolString>{Stress::StressNames::cubes, Stress::StressNames::crowd, Stress::StressNames::physics3d, Stress::StressNames::vegetation,
                                                         Stress::StressNames::terrain, Stress::StressNames::ride}) {
            SCOPED_TRACE(scene.CStr());
            ASSERT_NO_FATAL_FAILURE(Show(scene));
            const DemoStressScene& row = *DemoStressNames::Find(scene);

            EXPECT_EQ(BECore::Tests::Require(PerformActionText(Control(), R"({"count":7,"type":"set_count"})")), R"({"count":7})");
            Frames(kFramesToBuild);
            EXPECT_EQ(Built(), 7u);

            InputEvents::ActionEvent::Emit(DemoStressNames::countAction, "100000"_intern);
            Frames(kFramesToBuild);
            EXPECT_EQ(Built(), row.cap) << "the cap of the row, not the stress app's";
            ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        }
    }

    TEST_F(DemoStressScenesTest, TheSceneOfOneCubeHasNoCountAnywhere) {
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::ui));
        EXPECT_TRUE(ElementOf(PanelCanvas(), kPlateElement).style.visible);

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::cube));
        EXPECT_FALSE(ElementOf(PanelCanvas(), kPlateElement).style.visible) << "no slider for a count that cannot change";
        EXPECT_FALSE(Game().GetStressCount().has_value());
        EXPECT_EQ(State(), Format(R"({{"scene":"StressCube","scenes":[{}]}})", ScenesText()));
        EXPECT_EQ(BECore::Tests::Require(ActionsText(Control())).find("set_count"), String::npos);
        const auto refused = PerformActionText(Control(), R"({"count":1,"type":"set_count"})");
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(StringView(refused.error().code), AppControlErrors::kIllegalAction);

        const uint64_t version = Control().GetStateVersion();
        EXPECT_FALSE(Game().SetStressCount(50));
        InputEvents::ActionEvent::Emit(DemoStressNames::countAction, "50"_intern);
        Frames(kFramesToBuild);
        EXPECT_EQ(StateCount(), 1u);
        EXPECT_EQ(Control().GetStateVersion(), version);
    }

#ifdef STRESS_WITH_RMLUI

    /// The scene `StressRmlUi`, which only a build with the RmlUi host shows: its documents are contexts of a runtime that is global to the process
    TEST_F(DemoStressScenesTest, TheRmlUiSceneShowsItsDocumentsByTheGameAndByTheDropdownAndLeavesNoneWhenLeft) {
        const BECore::Tests::LogRecorder log;
        const DemoStressScene& row = *DemoStressNames::Find(Stress::StressNames::rmlui);
        EXPECT_EQ(row.count, 8u);
        EXPECT_EQ(RmlUiRuntime::GetInstance().GetHolderCount(), 0) << "the demo's own scenes hold no document";

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::rmlui));
        EXPECT_EQ(Built(), row.count);
        EXPECT_GE(RmlUiRuntime::GetInstance().GetHolderCount(), static_cast<int>(row.count));
        const SceneNode& field = *BECore::Tests::FindNodeBelow(GetScene().GetRootNode(), kFieldNode);
        ASSERT_EQ(field.GetChildren().size(), 2u) << "the documents and the panel";

        ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        EXPECT_EQ(RmlUiRuntime::GetInstance().GetHolderCount(), 0) << "a scene that is left keeps no context of the global runtime";
        EXPECT_TRUE(field.GetChildren().empty());
        EXPECT_EQ(field.GetComponent<Stress::StressRmlUiComponent>()->GetDocumentCount(), 0u);

        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::rmlui));
        EXPECT_EQ(Built(), row.count) << "coming back builds them again";
        ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));

        Update();
        ASSERT_NO_FATAL_FAILURE(Choose(Stress::StressNames::rmlui));
        ASSERT_EQ(GetScene().GetName(), Stress::StressNames::rmlui);
        Frames(kFramesToBuild);
        EXPECT_EQ(Built(), row.count);
        ASSERT_NO_FATAL_FAILURE(Choose(DemoNames::scene));
        Frames(kFramesToBuild);
        EXPECT_EQ(RmlUiRuntime::GetInstance().GetHolderCount(), 0);

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    TEST_F(DemoStressScenesTest, TheSliderAndSetCountChangeTheDocumentCountUpToTheCap) {
        const BECore::Tests::LogRecorder log;
        const DemoStressScene& row = *DemoStressNames::Find(Stress::StressNames::rmlui);
        ASSERT_NO_FATAL_FAILURE(Show(Stress::StressNames::rmlui));

        EXPECT_EQ(BECore::Tests::Require(PerformActionText(Control(), R"({"count":3,"type":"set_count"})")), R"({"count":3})");
        Frames(kFramesToBuild);
        EXPECT_EQ(Built(), 3u);

        InputEvents::ActionEvent::Emit(DemoStressNames::countAction, "100000"_intern);
        Frames(kFramesToBuild);
        EXPECT_EQ(Built(), row.cap) << "the cap of the row, not the stress app's";
        ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
        EXPECT_EQ(RmlUiRuntime::GetInstance().GetHolderCount(), 0);

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

#endif

    /// The renderer of a build with no 3D (the web page's software path, a headless run): the engine says so once, and the 2D of the scene stays
    class DemoStressNoThreeDTest : public DemoStressScenesTest {
    protected:
        bool WithDevice() const override {
            return false;
        }
    };

    TEST_F(DemoStressNoThreeDTest, EachThreeDSceneIsNamedOnceHoweverOftenItShowsAndNothingElseIsLogged) {
        const BECore::Tests::LogRecorder log;
        for (int visit = 0; visit < 2; ++visit) {
            for (const PoolString scene : Vector<PoolString>{Stress::StressNames::cube, Stress::StressNames::cubes, Stress::StressNames::crowd, Stress::StressNames::physics3d,
                                                             Stress::StressNames::vegetation, Stress::StressNames::terrain, Stress::StressNames::ride}) {
                SCOPED_TRACE(scene.CStr());
                ASSERT_NO_FATAL_FAILURE(Show(scene));
                Draw();
                ASSERT_NO_FATAL_FAILURE(Show(DemoNames::scene));
            }
        }
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"cannot draw in 3D"}), 7u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressCube': cannot draw in 3D"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"StressCubesComponent: cannot draw in 3D"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressCrowd': cannot draw in 3D"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressPhysics3D': cannot draw in 3D"}), 1u) << "its meshes are on in the demo's copy";
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressVegetation': cannot draw in 3D"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressTerrain': cannot draw in 3D"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Scene 'StressRide': cannot draw in 3D"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 7u) << "no other error";
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

}  // namespace BECore::Demo::Tests
