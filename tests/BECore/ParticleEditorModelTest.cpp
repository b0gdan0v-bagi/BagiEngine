// The model of the Particle Editor panel: the emitter it follows, the effect as a source, the edits it records as steps, the preview it drives
// (Widgets/ParticleEditor).

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ParticleEditor/ParticleEditorModel.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Fx"><components>
      <component type="TransformComponent" x="10" y="20"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect burstCount="7" maxParticles="32"/></component>
    </components></node>
    <node name="Other"><components>
      <component type="TransformComponent" x="1" y="2"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect burstCount="3"/></component>
    </components></node>
    <node name="Loop"><components>
      <component type="TransformComponent" x="2" y="2"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect looping="true" rate="40" maxParticles="64" seed="3" lifetimeMin="5" lifetimeMax="5"/></component>
    </components></node>
    <node name="Auto"><components>
      <component type="TransformComponent" x="3" y="3"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="true"><effect burstCount="4" maxParticles="16" lifetimeMin="5" lifetimeMax="5"/></component>
    </components></node>
    <node name="Plain"><components><component type="TransformComponent" x="5" y="5"/></components></node>
  </nodes></scene>
  <scene type="Scene" name="Side"><nodes>
    <node name="SideFx"><components>
      <component type="TransformComponent" x="1" y="1"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="false"/>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kSource = "particleEffect";

        /// The engine's preset file of these cases: the real one is not read, so a case does not depend on what the engine ships
        constexpr const char* kPresetFile = R"(<root><presets>
  <preset name="Alpha"><effect burstCount="50" maxParticles="64" seed="9"/></preset>
  <preset name="Beta"><effect looping="true" rate="10" maxParticles="16" seed="4"/></preset>
</presets></root>)";

        String EffectText(const ParticleEffect& effect) {
            XmlSerializer serializer;
            if (serializer.BeginObject("effect")) {
                effect.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        class ParticleEditorModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScene));
                _manager = LoadTestScenes(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                ASSERT_EQ(_manager->GetActiveScene(), _scene);
                History().Clear();
                History().Bind(*_scene);
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
                CoreManager::GetTime().Advance(0.0);
                MakeDirectory(_presetEngine / "config");
                MakeDirectory(_presetGame / "config");
                WriteFile(_presetEngine / "config" / "ParticlePresets.xml", kPresetFile);
                _presetFiles.AddContentRoot(_presetEngine);
                _presetFiles.AddContentRoot(_presetGame);
                _presetFiles.Initialize();
                _model = New<ParticleEditorModel>();
                _model->SetFileSystem(_presetFiles);
                _model->Initialize();
                _model->OnOpenChanged(true);
            }

            void TearDown() override {
                _model.Reset();
                CoreManager::GetPlaySession().Reset();
                History().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            SceneNode& Node(const char* name) {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            ParticleEmitterComponent& Emitter(const char* name) {
                return Require(Node(name).GetComponent<ParticleEmitterComponent>());
            }

            void Select(const char* name) {
                SceneNode* nodes[] = {&Node(name)};
                SceneSelectionChangedEvent::Emit(_scene, Span<SceneNode* const>(nodes));
            }

            void Deselect() {
                SceneSelectionChangedEvent::Emit(_scene, Span<SceneNode* const>());
            }

            /// The panel's part of a frame: the model's `Update`, whatever draws, the model's `EndUpdate`
            template <typename TDraw>
            void Frame(TDraw&& draw) {
                _model->Update();
                draw();
                _model->EndUpdate();
            }

            void Frame() {
                Frame([] {});
            }

            static const ParticleEffect* SourceEffect() {
                const TypedRef source = PanelDataSources::GetInstance().Find(kSource);
                return source ? static_cast<const ParticleEffect*>(source.ConstAddress()) : nullptr;
            }

            void Run(PoolString command) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), {}));
            }

            /// The emitter of @p name is held and has run for a moment of preview
            ParticleEmitterComponent& SelectAndPreview(const char* name) {
                Select(name);
                _model->Update();
                ParticleEmitterComponent& emitter = Emitter(name);
                _model->Advance(0.1f);
                return emitter;
            }

            /// What a preview that ended leaves: the state `OnAttached` leaves, so a later scene update (a Play) fires a one-shot as an untouched scene does
            void ExpectBackAsAttached(ParticleEmitterComponent& emitter) {
                EXPECT_EQ(emitter.GetLiveCount(), 0u);
                EXPECT_EQ(emitter.IsEmitting(), emitter._playOnStart);
                CoreManager::GetTime().Advance(0.1);
                _manager->UpdateAll();
                EXPECT_EQ(emitter.GetLiveCount(), emitter._playOnStart ? 4u : 0u);
                emitter.ResetPreview();
            }

            [[nodiscard]] static size_t Steps() {
                return History().GetSteps().GetStepCount();
            }

            [[nodiscard]] Path GameFile() const {
                return _presetGame / "config" / "AppParticlePresets.xml";
            }

            /// The text of the panel's input
            void TypeName(StringView name) {
                static_cast<ParticleEditorView*>(_model->GetObject().Address())->presetName.assign(name.data(), name.size());
            }

            void RunWith(PoolString command, StringView argument) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            }

            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            TestTempFolder _folder{"ParticleEditorModel"};
            Path _presetEngine{_folder.PathOf("engine")};
            Path _presetGame{_folder.PathOf("game")};
            FileSystem _presetFiles;
            IntrusivePtr<ParticleEditorModel> _model;
        };

    }  // namespace

    TEST_F(ParticleEditorModelTest, ASelectedNodeWithAnEmitterGivesItsLiveEffectAsTheSource) {
        Select("Fx");
        _model->Update();
        EXPECT_TRUE(_model->GetView().hasEmitter);
        EXPECT_FALSE(_model->GetView().noEmitter);
        EXPECT_EQ(_model->GetView().nodeName, "Fx");

        ParticleEmitterComponent& emitter = Emitter("Fx");
        EXPECT_EQ(_model->GetEmitter(), &emitter);
        ASSERT_EQ(SourceEffect(), &emitter._effect) << "the object of the component, not a copy";
        EXPECT_EQ(SourceEffect()->burstCount, 7);

        emitter._effect.burstCount = 9;
        EXPECT_EQ(SourceEffect()->burstCount, 9);
        const_cast<ParticleEffect*>(SourceEffect())->burstCount = 11;
        EXPECT_EQ(emitter._effect.burstCount, 11) << "a write through the source is a write of the component";
    }

    TEST_F(ParticleEditorModelTest, ANodeWithoutAnEmitterAnEmptySelectionAndADeselectGiveNoEmitter) {
        Select("Plain");
        _model->Update();
        EXPECT_FALSE(_model->GetView().hasEmitter);
        EXPECT_TRUE(_model->GetView().noEmitter);
        EXPECT_TRUE(_model->GetView().nodeName.empty());
        EXPECT_EQ(SourceEffect(), nullptr);

        Select("Fx");
        _model->Update();
        ASSERT_NE(SourceEffect(), nullptr);
        Deselect();
        _model->Update();
        EXPECT_TRUE(_model->GetView().noEmitter);
        EXPECT_EQ(SourceEffect(), nullptr);
        EXPECT_EQ(_model->GetEmitter(), nullptr);
    }

    TEST_F(ParticleEditorModelTest, TheLastSelectedNodeIsThePrimaryOne) {
        SceneNode* nodes[] = {&Node("Fx"), &Node("Other")};
        SceneSelectionChangedEvent::Emit(_scene, Span<SceneNode* const>(nodes));
        _model->Update();
        EXPECT_EQ(_model->GetEmitter(), &Emitter("Other"));
        EXPECT_EQ(_model->GetView().nodeName, "Other");
    }

    TEST_F(ParticleEditorModelTest, ASelectionOfAnotherSceneThanTheActiveOneGivesNoEmitter) {
        Scene& side = Require(_manager->GetSceneByName("Side"_intern));
        SceneNode* nodes[] = {&Require(FindNodeBelow(side.GetRootNode(), "SideFx"))};
        SceneSelectionChangedEvent::Emit(&side, Span<SceneNode* const>(nodes));
        _model->Update();
        EXPECT_EQ(_model->GetEmitter(), nullptr);
        EXPECT_EQ(SourceEffect(), nullptr);
    }

    TEST_F(ParticleEditorModelTest, AWriteBetweenUpdateAndEndUpdateIsOneStepThatAnUndoAndARedoTakeBackAndBring) {
        Select("Fx");
        ParticleEmitterComponent& emitter = Emitter("Fx");
        Frame([&] { emitter._effect.burstCount = 40; });
        ASSERT_EQ(Steps(), 1u);
        EXPECT_EQ(History().GetSteps().GetLabel(0), "Edit particle effect");
        EXPECT_TRUE(History().IsDirty());

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Emitter("Fx")._effect.burstCount, 7);
        ASSERT_EQ(History().Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Emitter("Fx")._effect.burstCount, 40);
    }

    TEST_F(ParticleEditorModelTest, AFrameWithNoWriteRecordsNothing) {
        Select("Fx");
        Frame();
        Frame();
        EXPECT_EQ(Steps(), 0u);
        EXPECT_FALSE(History().IsDirty());
    }

    TEST_F(ParticleEditorModelTest, WritesOfSeveralFramesAreOneStepUntilTheStepIsSealed) {
        Select("Fx");
        ParticleEmitterComponent& emitter = Emitter("Fx");
        Frame([&] { emitter._effect.burstCount = 10; });
        Frame([&] { emitter._effect.burstCount = 11; });
        Frame([&] { emitter._effect.burstCount = 12; });
        EXPECT_EQ(Steps(), 1u);

        History().SealStep();
        Frame([&] { emitter._effect.burstCount = 13; });
        EXPECT_EQ(Steps(), 2u);

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Emitter("Fx")._effect.burstCount, 12);
        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Emitter("Fx")._effect.burstCount, 7);
    }

    TEST_F(ParticleEditorModelTest, AWriteBySomethingElseBetweenTheFramesIsNoStepOfTheModel) {
        Select("Fx");
        ParticleEmitterComponent& emitter = Emitter("Fx");
        Frame();
        emitter._effect.burstCount = 50;  // the inspector's or a script's write, after EndUpdate
        Frame();
        EXPECT_EQ(Steps(), 0u);
    }

    TEST_F(ParticleEditorModelTest, AnUndoBetweenUpdateAndEndUpdateIsNoStepOfTheModel) {
        Select("Fx");
        ParticleEmitterComponent& emitter = Emitter("Fx");
        Frame([&] { emitter._effect.burstCount = 40; });
        ASSERT_EQ(Steps(), 1u);
        Frame([&] { ASSERT_EQ(History().Undo(*_scene), EditResult::Applied); });
        EXPECT_EQ(Steps(), 1u);
        EXPECT_TRUE(History().GetSteps().CanRedo()) << "the redo tail is still there";
    }

    TEST_F(ParticleEditorModelTest, ANodeRemovedByTheHistoryDropsTheEmitterAndLaterFramesDoNotTouchIt) {
        Select("Fx");
        _model->Update();
        _model->EndUpdate();
        IntrusivePtr<ParticleEmitterComponent> held(&Emitter("Fx"));
        const int32_t counted = held.GetRefCount();
        ASSERT_GT(counted, 1);

        ASSERT_TRUE(History().RemoveNode(*_scene, Node("Fx")));
        const size_t steps = Steps();
        held->_effect.burstCount = 60;
        Frame();
        Frame();
        EXPECT_EQ(_model->GetEmitter(), nullptr);
        EXPECT_TRUE(_model->GetView().noEmitter);
        EXPECT_EQ(SourceEffect(), nullptr);
        EXPECT_EQ(Steps(), steps) << "the removed component's write is no step";
        EXPECT_LT(held.GetRefCount(), counted) << "the model and its capture let go of it";
    }

    TEST_F(ParticleEditorModelTest, TheEmitterIsDroppedAtAPlayAndAtARestoreAndFoundAgainByIdAtTheNextUpdate) {
        Select("Fx");
        _model->Update();
        ASSERT_NE(_model->GetEmitter(), nullptr);

        ScenesCapturedEvent::Emit();
        EXPECT_EQ(_model->GetEmitter(), nullptr);
        EXPECT_EQ(SourceEffect(), nullptr);
        _model->Update();
        EXPECT_EQ(_model->GetEmitter(), &Emitter("Fx"));

        ScenesWillRestoreEvent::Emit();
        EXPECT_EQ(_model->GetEmitter(), nullptr);
        EXPECT_FALSE(_model->GetView().hasEmitter);
    }

    TEST_F(ParticleEditorModelTest, ACloseOfThePanelDropsTheEmitterAndItsCapture) {
        Select("Fx");
        IntrusivePtr<ParticleEmitterComponent> held(&Emitter("Fx"));
        Frame();
        const int32_t counted = held.GetRefCount();

        _model->OnOpenChanged(false);
        EXPECT_EQ(_model->GetEmitter(), nullptr);
        EXPECT_LT(held.GetRefCount(), counted);
        _model->EndUpdate();
        EXPECT_EQ(Steps(), 0u);

        _model->OnOpenChanged(true);
        _model->Update();
        EXPECT_EQ(_model->GetEmitter(), held.Get()) << "the selection is still there when the panel opens again";
    }

    TEST_F(ParticleEditorModelTest, AModelThatNeverHadASelectionRecordsNothing) {
        Frame();
        Frame();
        EXPECT_EQ(Steps(), 0u);
        EXPECT_FALSE(_model->GetView().hasEmitter);
        EXPECT_EQ(SourceEffect(), nullptr);
        EXPECT_FALSE(_model->RunCommand("particles.unknown", {}));
    }

    TEST_F(ParticleEditorModelTest, AnAssetFindsTheModelByItsClassName) {
        EXPECT_TRUE(IsKnownPanelModel("ParticleEditorModel"));
        EXPECT_TRUE(CreatePanelModel("ParticleEditorModel"));
    }

    TEST_F(ParticleEditorModelTest, TheSourceIsGoneWithTheModel) {
        Select("Fx");
        _model->Update();
        ASSERT_NE(SourceEffect(), nullptr);
        _model.Reset();
        EXPECT_EQ(SourceEffect(), nullptr);
    }

    TEST_F(ParticleEditorModelTest, ANewlySelectedEmitterStartsPlayingAndAdvancesMakeLiveParticlesUntilAPauseFreezesThem) {
        Select("Loop");
        _model->Update();
        ParticleEmitterComponent& loop = Emitter("Loop");
        EXPECT_TRUE(loop.IsEmitting()) << "its `playOnStart` is false: the panel starts the preview";
        EXPECT_FALSE(_model->GetView().paused);

        _model->Advance(0.25f);
        const size_t live = loop.GetLiveCount();
        EXPECT_GT(live, 0u);

        Run(EditorCommandIds::kParticlesPause);
        EXPECT_TRUE(_model->GetView().paused);
        _model->Advance(0.25f);
        EXPECT_EQ(loop.GetLiveCount(), live) << "the particles stay and are frozen";

        Run(EditorCommandIds::kParticlesPause);
        EXPECT_FALSE(_model->GetView().paused);
        _model->Advance(0.25f);
        EXPECT_GT(loop.GetLiveCount(), live);
    }

    TEST_F(ParticleEditorModelTest, UpdateAdvancesByTheFrameTimeOnlyWhileTheScenesAreEdited) {
        CoreManager::GetPlaySession().Reset();  // a session that plays: the game drives the emitters
        Select("Loop");
        CoreManager::GetTime().Advance(0.2);
        _model->Update();
        ParticleEmitterComponent& loop = Emitter("Loop");
        EXPECT_EQ(loop.GetLiveCount(), 0u);
        EXPECT_FALSE(loop.IsEmitting()) << "a game's emitter is not started by the panel";

        CoreManager::GetPlaySession().BeginEditing();
        Select("Other");
        Select("Loop");
        _model->Update();
        EXPECT_GT(loop.GetLiveCount(), 0u);
        EXPECT_NEAR(loop.GetSimulation().GetTime(), 0.2, 1e-6) << "the frame time of the clock";
    }

    TEST_F(ParticleEditorModelTest, ARestartGivesTheSameLiveCountAfterTheSameAdvancesAndResumes) {
        ParticleEmitterComponent& loop = SelectAndPreview("Loop");
        _model->Advance(0.3f);
        const size_t live = loop.GetLiveCount();
        ASSERT_GT(live, 0u);

        Run(EditorCommandIds::kParticlesPause);
        Run(EditorCommandIds::kParticlesRestart);
        EXPECT_FALSE(_model->GetView().paused);
        EXPECT_EQ(loop.GetLiveCount(), 0u);
        _model->Advance(0.1f);
        _model->Advance(0.3f);
        EXPECT_EQ(loop.GetLiveCount(), live);
    }

    TEST_F(ParticleEditorModelTest, AFinishedOneShotStaysFinishedUntilARestartAndABurstAddsTheBurstCount) {
        ParticleEmitterComponent& fx = SelectAndPreview("Fx");
        EXPECT_EQ(fx.GetLiveCount(), 7u);
        _model->Advance(0.1f);
        EXPECT_EQ(fx.GetLiveCount(), 7u);

        Run(EditorCommandIds::kParticlesBurst);
        EXPECT_EQ(fx.GetLiveCount(), 14u);

        Run(EditorCommandIds::kParticlesRestart);
        _model->Advance(0.1f);
        EXPECT_EQ(fx.GetLiveCount(), 7u);
    }

    TEST_F(ParticleEditorModelTest, AnEditOfTheEffectWhilePlayingTakesEffectWithNoRestart) {
        ParticleEmitterComponent& loop = SelectAndPreview("Loop");
        const size_t before = loop.GetLiveCount();
        loop._effect.rate = 400.0f;
        _model->Advance(0.1f);
        EXPECT_GT(loop.GetLiveCount(), before + 10u);
    }

    TEST_F(ParticleEditorModelTest, EveryEndOfThePreviewPutsTheEmitterBackAsAttached) {
        {
            SCOPED_TRACE("a deselect");
            ParticleEmitterComponent& emitter = SelectAndPreview("Auto");
            ASSERT_EQ(emitter.GetLiveCount(), 4u);
            Deselect();
            ExpectBackAsAttached(emitter);
        }
        {
            SCOPED_TRACE("another node");
            ParticleEmitterComponent& emitter = SelectAndPreview("Auto");
            ASSERT_EQ(emitter.GetLiveCount(), 4u);
            Select("Other");
            _model->Update();
            ExpectBackAsAttached(emitter);
            EXPECT_EQ(Emitter("Other").GetLiveCount(), 3u) << "the second one is the preview now, its one-shot fired in that update";
        }
        {
            SCOPED_TRACE("a close");
            ParticleEmitterComponent& emitter = SelectAndPreview("Auto");
            ASSERT_EQ(emitter.GetLiveCount(), 4u);
            _model->OnOpenChanged(false);
            ExpectBackAsAttached(emitter);
            _model->OnOpenChanged(true);
        }
        {
            SCOPED_TRACE("the start of a Play");
            ParticleEmitterComponent& emitter = SelectAndPreview("Auto");
            ASSERT_EQ(emitter.GetLiveCount(), 4u);
            ScenesCapturedEvent::Emit();
            ExpectBackAsAttached(emitter);
        }
        {
            SCOPED_TRACE("a restore");
            ParticleEmitterComponent& emitter = SelectAndPreview("Auto");
            ASSERT_EQ(emitter.GetLiveCount(), 4u);
            ScenesWillRestoreEvent::Emit();
            ExpectBackAsAttached(emitter);
        }
        {
            SCOPED_TRACE("the model going away");
            ParticleEmitterComponent& emitter = SelectAndPreview("Auto");
            ASSERT_EQ(emitter.GetLiveCount(), 4u);
            _model.Reset();
            ExpectBackAsAttached(emitter);
        }
    }

    TEST_F(ParticleEditorModelTest, EveryEndOfTheSelectionInAPlayLeavesTheGamesEmitterAlone) {
        CoreManager::GetPlaySession().Reset();  // a session that plays: the game drives the emitters
        Select("Auto");
        _model->Update();
        CoreManager::GetTime().Advance(0.1);
        _manager->UpdateAll();
        ParticleEmitterComponent& emitter = Emitter("Auto");
        const size_t live = emitter.GetLiveCount();
        const bool emitting = emitter.IsEmitting();
        ASSERT_GT(live, 0u) << "the game's own update made particles";

        Deselect();
        Select("Auto");
        _model->Update();
        _model->OnOpenChanged(false);
        EXPECT_EQ(emitter.GetLiveCount(), live);
        EXPECT_EQ(emitter.IsEmitting(), emitting);
        _model->OnOpenChanged(true);
    }

    TEST_F(ParticleEditorModelTest, ASelectionWhileThePanelIsClosedStartsNoPreview) {
        _model->OnOpenChanged(false);
        Select("Loop");
        EXPECT_EQ(_model->GetEmitter(), nullptr);
        EXPECT_FALSE(Emitter("Loop").IsEmitting());
        _model->OnOpenChanged(true);
        _model->Update();
        EXPECT_TRUE(Emitter("Loop").IsEmitting());
    }

    TEST_F(ParticleEditorModelTest, ACommandWithNoEmitterChangesNothing) {
        Select("Plain");
        _model->Update();
        const bool wasPaused = _model->GetView().paused;
        Run(EditorCommandIds::kParticlesPause);
        Run(EditorCommandIds::kParticlesRestart);
        Run(EditorCommandIds::kParticlesBurst);
        EXPECT_EQ(_model->GetView().paused, wasPaused);
        EXPECT_FALSE(_model->GetView().hasEmitter);
        EXPECT_EQ(Emitter("Fx").GetLiveCount(), 0u);
        EXPECT_FALSE(_model->RunCommand(EditorCommandIds::kViewParticleEditor.View(), {})) << "the toggle of the panel is the widget's";
    }

    TEST_F(ParticleEditorModelTest, TheOpenPanelListsThePresetsWithTheirOrigin) {
        _model->Update();
        const Vector<ParticlePresetRow>& rows = _model->GetView().presets;
        ASSERT_EQ(rows.size(), 2u);
        EXPECT_EQ(rows[0].name, "Alpha");
        EXPECT_EQ(rows[0].origin, "Engine");
        EXPECT_EQ(rows[1].name, "Beta");
    }

    TEST_F(ParticleEditorModelTest, ApplyingAPresetIsOneStepThatAnUndoTakesBackAndARedoBringsAndTheEmitterRestarts) {
        Select("Fx");
        _model->Update();
        ParticleEmitterComponent& emitter = Emitter("Fx");
        _model->Advance(0.1f);
        ASSERT_EQ(emitter.GetLiveCount(), 7u);
        const String original = EffectText(emitter._effect);

        Frame([&] { RunWith(EditorCommandIds::kParticlesApplyPreset, "Alpha"); });
        ASSERT_EQ(Steps(), 1u);
        EXPECT_EQ(History().GetSteps().GetLabel(0), "Apply particle preset Alpha");
        EXPECT_EQ(emitter._effect.burstCount, 50);
        EXPECT_EQ(emitter._effect.maxParticles, 64);
        EXPECT_EQ(emitter._effect.seed, 9u) << "the whole effect is replaced, the seed too";
        EXPECT_EQ(emitter.GetLiveCount(), 0u) << "restarted";
        _model->Advance(0.01f);
        EXPECT_EQ(emitter.GetLiveCount(), 50u);
        EXPECT_NE(_model->GetView().presetStatus.find("Alpha"), String::npos);

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(EffectText(Emitter("Fx")._effect), original);
        ASSERT_EQ(History().Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Emitter("Fx")._effect.burstCount, 50);
    }

    TEST_F(ParticleEditorModelTest, ACommandInsideAFrameKeepsTheWritesBeforeAndAfterItInStepsOfTheirOwn) {
        Select("Fx");
        ParticleEmitterComponent& emitter = Emitter("Fx");
        Frame([&] {
            emitter._effect.gravityY = 5.0f;
            RunWith(EditorCommandIds::kParticlesApplyPreset, "Beta");
            emitter._effect.gravityX = 3.0f;
        });
        ASSERT_EQ(Steps(), 3u);
        EXPECT_EQ(History().GetSteps().GetLabel(0), "Edit particle effect");
        EXPECT_EQ(History().GetSteps().GetLabel(1), "Apply particle preset Beta");
        EXPECT_EQ(History().GetSteps().GetLabel(2), "Edit particle effect");

        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_FLOAT_EQ(Emitter("Fx")._effect.gravityX, 0.0f);
        EXPECT_TRUE(Emitter("Fx")._effect.looping);
        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_FALSE(Emitter("Fx")._effect.looping);
        EXPECT_FLOAT_EQ(Emitter("Fx")._effect.gravityY, 5.0f);
    }

    TEST_F(ParticleEditorModelTest, ApplyingWithNoEmitterAnUnknownNameOrALockedNodeChangesNothingAndSaysSo) {
        Select("Plain");
        Frame();
        RunWith(EditorCommandIds::kParticlesApplyPreset, "Alpha");
        EXPECT_FALSE(_model->GetView().presetStatus.empty());
        EXPECT_EQ(Steps(), 0u);

        Select("Fx");
        Frame();
        const String before = EffectText(Emitter("Fx")._effect);
        _model->Update();
        RunWith(EditorCommandIds::kParticlesApplyPreset, "NoSuchPreset");
        EXPECT_NE(_model->GetView().presetStatus.find("NoSuchPreset"), String::npos);
        EXPECT_EQ(Steps(), 0u);
        EXPECT_EQ(EffectText(Emitter("Fx")._effect), before);

        Node("Fx").SetEditorFlags(EditorFlags::Locked);
        _model->Update();
        RunWith(EditorCommandIds::kParticlesApplyPreset, "Alpha");
        EXPECT_NE(_model->GetView().presetStatus.find("locked"), String::npos);
        EXPECT_EQ(Steps(), 0u);
        EXPECT_EQ(EffectText(Emitter("Fx")._effect), before);
        Node("Fx").SetEditorFlags(EditorFlags::None);
    }

    TEST_F(ParticleEditorModelTest, ANodeMadeAtRunTimeIsNotEditedAndTakesNoPreset) {
        Select("Fx");
        Frame();
        const String before = EffectText(Emitter("Fx")._effect);
        Node("Fx").SetGenerated(true);
        _model->Update();
        EXPECT_TRUE(_model->GetView().locked);
        EXPECT_FALSE(_model->GetView().canEdit);

        RunWith(EditorCommandIds::kParticlesApplyPreset, "Alpha");

        EXPECT_EQ(EffectText(Emitter("Fx")._effect), before);
        EXPECT_EQ(Steps(), 0u);
        EXPECT_EQ(StringView(_model->GetView().presetStatus), HierarchyModel::EditRefusal(Node("Fx")));
        EXPECT_EQ(StringView(_model->GetView().lockedText), HierarchyModel::EditRefusal(Node("Fx")));
    }

    TEST_F(ParticleEditorModelTest, ASavedPresetIsListedAndASecondSaveOfTheNameReplacesIt) {
        Select("Fx");
        ParticleEmitterComponent& emitter = Emitter("Fx");
        emitter._effect.seed = 31;
        TypeName("Mine");
        _model->Update();
        EXPECT_TRUE(_model->GetView().saveAsValid);
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_NE(_model->GetView().presetStatus.find("Saved"), String::npos);
        EXPECT_TRUE(PathExists(GameFile()));
        EXPECT_EQ(Steps(), 0u) << "a save is no edit of the scene";

        _model->Update();
        const Vector<ParticlePresetRow>& rows = _model->GetView().presets;
        ASSERT_EQ(rows.size(), 3u);
        EXPECT_EQ(rows[2].name, "Mine");
        EXPECT_EQ(rows[2].origin, "App");
        ASSERT_NE(_model->GetPresets().Find("Mine"), nullptr);
        EXPECT_EQ(_model->GetPresets().Find("Mine")->seed, 31u);

        emitter._effect.seed = 32;
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_NE(_model->GetView().presetStatus.find("Replaced"), String::npos);
        _model->Update();
        EXPECT_EQ(_model->GetView().presets.size(), 3u);
        EXPECT_EQ(_model->GetPresets().Find("Mine")->seed, 32u);

        // A name of an engine preset gets a game entry that wins
        TypeName("Alpha");
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_NE(_model->GetView().presetStatus.find("wins over the engine"), String::npos);
        EXPECT_EQ(_model->GetPresets().OriginOf("Alpha"), ParticlePresetOrigin::App);
    }

    TEST_F(ParticleEditorModelTest, ASaveWithAnInvalidNameWithNoEmitterOrOnALockedNodeWritesNothing) {
        Select("Fx");
        TypeName("bad/name");
        _model->Update();
        EXPECT_FALSE(_model->GetView().saveAsValid);
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_NE(_model->GetView().presetStatus.find("not a preset name"), String::npos);
        EXPECT_FALSE(PathExists(GameFile()));

        TypeName("Fine");
        Node("Fx").SetEditorFlags(EditorFlags::Locked);
        _model->Update();
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_NE(_model->GetView().presetStatus.find("locked"), String::npos);
        Node("Fx").SetEditorFlags(EditorFlags::None);

        Select("Plain");
        _model->Update();
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_FALSE(PathExists(GameFile()));
    }

    TEST_F(ParticleEditorModelTest, ASaveIsRefusedWhileAnotherEditorHoldsUnsavedEditsOfTheAppsFile) {
        Select("Fx");
        TypeName("Mine");
        _model->Update();
        bool dirty = true;
        const EditorDocumentsHandle other = CoreManager::GetEditorDocuments().Add([&dirty](Vector<EditorDocumentState>& out) {
            EditorDocumentState state;
            state.id = "config:AppParticlePresets";
            state.path = "config/AppParticlePresets.xml";
            state.dirty = dirty;
            out.push_back(std::move(state));
        });

        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_NE(_model->GetView().presetStatus.find("unsaved edits"), String::npos) << _model->GetView().presetStatus.c_str();
        EXPECT_FALSE(PathExists(GameFile()));

        dirty = false;
        RunWith(EditorCommandIds::kParticlesSavePreset, {});
        EXPECT_TRUE(PathExists(GameFile()));
    }

}  // namespace BECore::Tests
