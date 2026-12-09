// The shipped ParticleEditorPanel.xml hosted by a real AssetPanelWidget over ParticleEditorModel, in an ImGui context with no backend.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/ParticleEditorTestModel.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/Time.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/EngineEnvironment.h>
#include <Common/NullPropertyVisitor.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/ParticleEditorTestModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScene = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Fx"><components>
      <component type="TransformComponent" x="10" y="20"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect burstCount="7" maxParticles="32" lifetimeMin="9" lifetimeMax="9"/></component>
    </components></node>
    <node name="Loop"><components>
      <component type="TransformComponent" x="2" y="2"/>
      <component type="RectComponent" width="8" height="4"/>
      <component type="ParticleEmitterComponent" playOnStart="false"><effect looping="true" rate="40" maxParticles="64" lifetimeMin="9" lifetimeMax="9"/></component>
    </components></node>
    <node name="Plain"><components><component type="TransformComponent" x="5" y="5"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr ImVec2 kDisplaySize{1280.0f, 1400.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr double kPreviewStep = 0.01;  ///< short, so the particles of the one-shot outlive the frames of a case
        constexpr int kSettleFrames = 4;
        constexpr StringView kPanelConfigName = "ParticleEditorPanel";
        constexpr StringView kShippedModel = "model=\"ParticleEditorModel\"";
        constexpr StringView kTestModel = "model=\"ParticleEditorTestModel\"";

        bool HasFieldRow(const Vector<IntrusivePtr<PanelElement>>& elements, StringView bind) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                const PanelField* field = element->Cast<PanelField>();
                if ((field != nullptr && StringView(field->bind) == bind) || HasFieldRow(element->elements, bind)) {
                    return true;
                }
            }
            return false;
        }

        /// The names of the top-level fields of the emitter's `_effect`: what an inspector shows one level inside the `effect` group
        class EffectFieldNames : public NullPropertyVisitor {
        public:
            bool VisitEnum(StringView name, const StringView*, size_t, size_t&) override {
                Note(name);
                return false;
            }
            bool BeginCompound(StringView name) override {
                Note(name);
                ++_depth;
                return true;
            }
            void EndCompound() override {
                --_depth;
            }

            Vector<String> names;

        protected:
            bool VisitValue(StringView name) override {
                Note(name);
                return false;
            }

        private:
            void Note(StringView name) {
                if (_depth == 1) {
                    names.emplace_back(name.data(), name.size());
                }
            }

            int _depth = 0;
        };

        class ParticleEditorPanelAssetTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer scenes;
                ASSERT_TRUE(scenes.LoadFromString(kScene));
                _manager = New<SceneManager>();
                _manager->Deserialize(scenes);
                ASSERT_FALSE(scenes.HasErrors());
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                History().Clear();
                History().Bind(*_scene);
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();

                // The shipped asset over the model of the test, and presets read from the engine's file but saved into a folder of the test
                String asset = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "ParticleEditorPanel.xml");
                const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
                ASSERT_NE(at, String::npos);
                asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
                MakeDirectory(_panelFolder);
                MakeDirectory(_presetGame / "config");
                WriteFile(_panelFolder / "ParticleEditorPanel.xml", asset);
                ASSERT_TRUE(_configFiles.Mount(MountPoints::config, AbsoluteNormalPath(_panelFolder)));
                _presetFiles.AddContentRoot(AbsoluteNormalPath(Path(__FILE__).Parent().Parent().Parent()));
                _presetFiles.AddContentRoot(_presetGame);
                _presetFiles.Initialize();
                ParticleEditorTestModel::files = &_presetFiles;
                _configs.Initialize();
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                ImGui::GetPlatformIO().Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) { Clipboard() = text; };
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                _widget = New<AssetPanelWidget>();
                _widget->SetConfigManager(_configs);
                _widget->SetAsset(kPanelConfigName);
                const UniquePtr<IDeserializer> deserializer = _configs.CreateDeserializer(PoolString::Intern(kPanelConfigName));
                ASSERT_TRUE(deserializer);
                ASSERT_TRUE(_widget->Initialize(*deserializer));
                ASSERT_TRUE(_widget->GetHolder().Issues().empty());
                EditorCommandEvent::Emit(EditorCommandIds::kViewParticleEditor);
                Settle();
            }

            void TearDown() override {
                _widget.Reset();
                ParticleEditorTestModel::files = nullptr;
                ParticleEditorTestModel::made = nullptr;
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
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

            void Frame() {
                CoreManager::GetTime().Advance(kPreviewStep);
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                _widget->Update();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            const ImGuiItemRecord* Find(StringView part) const {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            void Click(StringView part) {
                const ImGuiItemRecord* item = Find(part);
                ASSERT_NE(item, nullptr) << "no item " << String(part).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                Frame();
            }

            /// The text the panel's window draws in one frame
            String DrawnText() {
                Clipboard().clear();
                CoreManager::GetTime().Advance(kPreviewStep);
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                // The log ends with the first window that ends, which is the panel's
                ImGui::LogToClipboard();
                _widget->Update();
                ImGui::Render();
                return Clipboard();
            }

            static String& Clipboard() {
                static String text;
                return text;
            }

            [[nodiscard]] Path GameFile() const {
                return _presetGame / "config" / "GameParticlePresets.xml";
            }

            TestTempFolder _folder{"ParticleEditorPanel"};
            Path _panelFolder{_folder.PathOf("panels")};
            Path _presetGame{_folder.PathOf("game")};
            FileSystem _presetFiles;
            FileSystem _configFiles;
            ConfigManager _configs{_configFiles};
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _widget;
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
        };

    }  // namespace

    TEST_F(ParticleEditorPanelAssetTest, WithNoEmitterSelectedOnlyTheEmptyStateIsDrawn) {
        Select("Plain");
        Settle();
        EXPECT_NE(DrawnText().find("Select a node with a ParticleEmitterComponent"), String::npos);
        for (const char* const part : {"Pause", "Restart", "Burst", "Emission", "rate"}) {
            EXPECT_EQ(Find(part), nullptr) << part;
        }
    }

    TEST_F(ParticleEditorPanelAssetTest, WithAnEmitterSelectedTheButtonsAndTheEffectRowsAreDrawn) {
        Select("Loop");
        Settle();
        const String shown = DrawnText();
        EXPECT_EQ(shown.find("Select a node with"), String::npos);
        EXPECT_NE(shown.find("Loop"), String::npos) << "the node's name";
        for (const char* const part : {"Pause", "Restart", "Burst", "Emission###emission", "rate##label", "seed##label"}) {
            EXPECT_NE(Find(part), nullptr) << part;
        }
    }

    TEST_F(ParticleEditorPanelAssetTest, EveryTopLevelFieldOfTheEffectHasARowSoANewFieldIsNotLeftOutOfThePanel) {
        const PanelAsset* asset = _widget->GetHolder().Current().Get();
        ASSERT_NE(asset, nullptr);
        EffectFieldNames fields;
        Emitter("Loop").AcceptPropertyVisitor(fields);
        ASSERT_GT(fields.names.size(), 20u) << "the visitor reached the effect's fields";
        for (const String& name : fields.names) {
            const String bind = "particleEffect.{}"_format(name);
            EXPECT_TRUE(HasFieldRow(asset->elements, bind)) << bind.c_str();
        }
    }

    TEST_F(ParticleEditorPanelAssetTest, ThePauseButtonFreezesThePreviewAndAnotherClickResumesIt) {
        Select("Loop");
        for (int i = 0; i < 10; ++i) {
            Frame();
        }
        ParticleEmitterComponent& loop = Emitter("Loop");
        ASSERT_GT(loop.GetLiveCount(), 0u);

        ASSERT_NO_FATAL_FAILURE(Click("Pause"));
        const size_t frozen = loop.GetLiveCount();
        Settle();
        EXPECT_EQ(loop.GetLiveCount(), frozen);

        ASSERT_NO_FATAL_FAILURE(Click("Pause"));
        Settle();
        EXPECT_GT(loop.GetLiveCount(), frozen);
    }

    TEST_F(ParticleEditorPanelAssetTest, TheBurstAndRestartButtonsReachTheModel) {
        Select("Fx");
        Settle();
        ParticleEmitterComponent& fx = Emitter("Fx");
        ASSERT_EQ(fx.GetLiveCount(), 7u) << "the one-shot of the preview";

        ASSERT_NO_FATAL_FAILURE(Click("Burst"));
        EXPECT_EQ(fx.GetLiveCount(), 14u);

        ASSERT_NO_FATAL_FAILURE(Click("Restart"));
        Settle();
        EXPECT_EQ(fx.GetLiveCount(), 7u) << "cleared and fired again";
    }

    TEST_F(ParticleEditorPanelAssetTest, AWriteThroughARowLandsInTheComponentAsOneHistoryStep) {
        Select("Loop");
        Settle();
        ParticleEmitterComponent& loop = Emitter("Loop");
        ASSERT_TRUE(loop._effect.looping);
        ASSERT_EQ(History().GetSteps().GetStepCount(), 0u) << "a frame of the preview records nothing";

        ASSERT_NO_FATAL_FAILURE(Click("looping##"));
        Settle();

        EXPECT_FALSE(loop._effect.looping);
        EXPECT_EQ(History().GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_TRUE(loop._effect.looping);
    }

    TEST_F(ParticleEditorPanelAssetTest, ALockedNodeShowsNoEffectRowToWriteAndKeepsThePreviewButtons) {
        Node("Loop").SetEditorFlags(EditorFlags::Locked);
        Select("Loop");
        Settle();
        EXPECT_NE(DrawnText().find("Locked in the editor"), String::npos);
        EXPECT_EQ(Find("looping"), nullptr);
        EXPECT_EQ(Find("Emission"), nullptr);
        EXPECT_NE(Find("Pause"), nullptr);

        Node("Loop").SetEditorFlags(EditorFlags::None);
        Settle();
        EXPECT_NE(Find("looping"), nullptr) << "unlocked again";
    }

    TEST_F(ParticleEditorPanelAssetTest, ThePresetsAreListedForAnEmitterAndHiddenForALockedNode) {
        Select("Loop");
        Settle();
        EXPECT_NE(Find("Presets###presets"), nullptr);
        EXPECT_NE(Find("##apply"), nullptr);
        EXPECT_NE(DrawnText().find("Sparks"), String::npos);
        EXPECT_NE(Find("Save as preset"), nullptr);

        Node("Loop").SetEditorFlags(EditorFlags::Locked);
        Settle();
        EXPECT_EQ(Find("Presets###presets"), nullptr);
        EXPECT_EQ(Find("##apply"), nullptr);
        Node("Loop").SetEditorFlags(EditorFlags::None);
    }

    TEST_F(ParticleEditorPanelAssetTest, AnApplyButtonOfARowReachesTheModelAsOneHistoryStep) {
        Select("Fx");
        Settle();
        ParticleEmitterComponent& fx = Emitter("Fx");
        ASSERT_EQ(History().GetSteps().GetStepCount(), 0u);

        // The first row is the first name in order: Confetti, a burst of 80
        ASSERT_NO_FATAL_FAILURE(Click("##apply"));
        Settle();
        EXPECT_EQ(fx._effect.burstCount, 80);
        ASSERT_EQ(History().GetSteps().GetStepCount(), 1u);
        EXPECT_EQ(History().GetSteps().GetLabel(0), "Apply particle preset Confetti");
        ASSERT_EQ(History().Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Emitter("Fx")._effect.burstCount, 7);
    }

    TEST_F(ParticleEditorPanelAssetTest, TheSaveButtonIsDisabledForABadNameAndWritesTheGameFileForAGoodOne) {
        Select("Fx");
        Settle();
        ASSERT_NE(ParticleEditorTestModel::made, nullptr);

        ParticleEditorTestModel::made->View().presetName = "bad/name";
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("Save as preset"));
        EXPECT_FALSE(PathExists(GameFile()));

        ParticleEditorTestModel::made->View().presetName = "Mine";
        Settle();
        ASSERT_NO_FATAL_FAILURE(Click("Save as preset"));
        Settle();
        EXPECT_TRUE(PathExists(GameFile()));
        EXPECT_NE(ParticleEditorTestModel::made->GetPresets().Find("Mine"), nullptr);
        EXPECT_NE(DrawnText().find("Mine"), String::npos) << "listed in the table and in the status";
        EXPECT_EQ(History().GetSteps().GetStepCount(), 0u);
    }

}  // namespace BECore::Tests
