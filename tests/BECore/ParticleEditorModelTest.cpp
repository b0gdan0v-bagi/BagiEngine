// The model of the Particle Editor panel: the emitter it follows, the effect as a source, the edits it records as steps (Widgets/ParticleEditor).

#include <BECore/Edit/PlayEvents.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/ParticleEditor/ParticleEditorModel.h>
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

        class ParticleEditorModelTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString(kScene));
                _manager = New<SceneManager>();
                _manager->Deserialize(deserializer);
                ASSERT_FALSE(deserializer.HasErrors());
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                ASSERT_EQ(_manager->GetActiveScene(), _scene);
                History().Clear();
                History().Bind(*_scene);
                _model = New<ParticleEditorModel>();
                _model->Initialize();
            }

            void TearDown() override {
                _model.Reset();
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

            [[nodiscard]] static size_t Steps() {
                return History().GetSteps().GetStepCount();
            }

            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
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

}  // namespace BECore::Tests
