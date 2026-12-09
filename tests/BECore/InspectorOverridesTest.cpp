// The overrides of a node file instance in the Scene Editor: the section above the cards and the marks and reset arrows of the cards, drawn by the widget
// and its inspector bar over a scene of this process, in an ImGui context with no backend.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 2400.0f};
        constexpr ImVec2 kEditorSize{1200.0f, 2300.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr int kSteadyFrames = 10;
        /// Longer than the delay of a tooltip at kFrameSeconds a frame
        constexpr int kTooltipFrames = 60;
        constexpr StringView kInspectorAsset = "SceneInspectorPanel";

        constexpr StringView kSection = "##prefab_overrides";
        constexpr StringView kRow = "##revert_override";
        constexpr StringView kRevertAll = "##revert_all_overrides";
        constexpr StringView kArrow = "##reset_";
        constexpr StringView kTransformCard = "TransformComponent##card";
        constexpr StringView kClickableCard = "ClickableComponent##card";
        constexpr StringView kQuadCard = "QuadRendererComponent##card";

        constexpr float kPrefabX = 10.0f;
        constexpr float kPersonX = 33.0f;
        constexpr float kPlainX = 5.0f;
        constexpr Color kPrefabColor{1, 2, 3, 255};
        constexpr Color kPersonColor{200, 2, 3, 255};

        constexpr StringView kBadgeBody = R"(<components>
  <component type="TransformComponent" x="10"/>
  <component type="ClickableComponent"/>
</components><children>
  <node name="Dot"><components><component type="TransformComponent" x="1"/></components></node>
</children>)";
        constexpr StringView kLeafBody = R"(<components><component type="TransformComponent" x="10"/></components>)";
        constexpr StringView kLampBody = R"(<components><component type="QuadRendererComponent"><color r="1" g="2" b="3" a="255"/></component></components>)";

        constexpr StringView kNodes =
            R"(<node ref="nodes/Badge"><components><component type="TransformComponent" x="33"/><component type="ClickableComponent" blocksInput="true"/></components></node>)"
            R"(<node ref="nodes/Leaf"/>)"
            R"(<node ref="nodes/Lamp"><components><component type="QuadRendererComponent"><color r="200" g="2" b="3" a="255"/></component></components></node>)"
            R"(<node name="Plain"><components><component type="TransformComponent" x="5"/></components></node>)";

        /// The nodes the panels that follow the selection were told last
        class SelectionRecorder : public SubscriptionHolder {
        public:
            SelectionRecorder() {
                Subscribe<SceneSelectionChangedEvent, &SelectionRecorder::OnSelection>(this);
            }

            Vector<const SceneNode*> nodes;
            size_t count = 0;

        private:
            void OnSelection(const SceneSelectionChangedEvent& event) {
                nodes.assign(event.nodes.begin(), event.nodes.end());
                ++count;
            }
        };

        class InspectorOverridesTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                History().Clear();
                CoreManager::GetPlaySession().Reset();
                _dir = TestTempDirectory("inspector_overrides");
                MakeEmptyDirectory(_dir);
                MakeDirectory(_dir / "nodes");
                WriteNodeFile("Badge", kBadgeBody);
                WriteNodeFile("Leaf", kLeafBody);
                WriteNodeFile("Lamp", kLampBody);
                const Path panels = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
                WriteFile(_dir / Format("{}.xml", kInspectorAsset), ReadFile(panels / Format("{}.xml", kInspectorAsset)));
                const String sceneText = SceneConfigText(kNodes);
                WriteFile(_dir / "SceneConfig.xml", sceneText);
                ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
                _config.Initialize();
                XmlDocument document;
                ASSERT_TRUE(document.LoadFromString(sceneText.c_str()));
                const NodeFileLoader loader = _images.MakeLoader();
                _manager = LoadSceneManager(document.GetRoot(), loader);
                _manager->Initialize();
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetPlaySession().BeginEditing();

                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());

                _inspector = New<AssetPanelWidget>();
                _inspector->SetConfigManager(_config);
                _inspector->SetAsset(kInspectorAsset);
                const UniquePtr<IDeserializer> barConfig = _config.CreateDeserializer(PoolString::Intern(kInspectorAsset));
                ASSERT_TRUE(barConfig);
                ASSERT_TRUE(_inspector->Initialize(*barConfig));
                _editor = New<SceneEditorWidget>();
                _editor->SetConfigManager(_config);
                _editor->SetNodeFileImages(_images);
                XmlDeserializer widgetConfig;
                ASSERT_TRUE(_editor->Initialize(widgetConfig));
                Frame();
                ImGui::SetWindowSize("Scene Editor", kEditorSize);
                Settle();
            }

            void TearDown() override {
                TouchHighlights::GetInstance().Reset();
                _editor.Reset();
                _inspector.Reset();
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
                CoreManager::GetPlaySession().Reset();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                History().Clear();
                RemoveDirectory(_dir);
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            void WriteNodeFile(StringView name, StringView body) const {
                WriteFile(_dir / "nodes" / Format("{}.xml", name), Format(R"(<node name="{}" contentVersion="{}">{}</node>)", name, kContentVersion, body));
            }

            /// One frame of the inspector bar and the editor; with @p log the text they drew goes into `_text`
            void Frame(bool log = false) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                if (log) {
                    ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
                }
                _inspector->Update();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                _editor->Update();
                if (log) {
                    _text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                    ImGui::LogFinish();
                }
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            [[nodiscard]] const String& Text() {
                Frame(true);
                return _text;
            }

            [[nodiscard]] bool Shows(StringView text) {
                return Text().find(text.data(), 0, text.size()) != String::npos;
            }

            /// The visible item whose label holds @p part
            [[nodiscard]] const ImGuiItemRecord* Find(StringView part) const {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            [[nodiscard]] size_t Count(StringView part) const {
                size_t count = 0;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    count += item.visible && StringView(item.label).find(part) != StringView::npos ? 1u : 0u;
                }
                return count;
            }

            void Hover(StringView part) {
                Settle();
                const ImGuiItemRecord* const item = Find(part);
                ASSERT_NE(item, nullptr) << "no item " << String(part).c_str();
                ImGui::GetIO().AddMousePosEvent(item->CenterX(), item->CenterY());
                Frame();
            }

            void Click(StringView part) {
                Hover(part);
                ImGuiIO& io = ImGui::GetIO();
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMouseButtonEvent(0, false);
                Settle();
            }

            /// The tooltip of the item and everything else the frame drew, once the pointer rested there
            [[nodiscard]] const String& TextWhileHovering(StringView part) {
                Hover(part);
                for (int i = 0; i < kTooltipFrames; ++i) {
                    Frame();
                }
                return Text();
            }

            void Select(const SceneNode& node) {
                SelectSceneNodeRequestEvent::Emit(&ActiveScene(), &node);
                Settle();
            }

            [[nodiscard]] Scene& ActiveScene() {
                return Require(_manager->GetActiveScene());
            }

            [[nodiscard]] SceneNode& Node(StringView name) {
                return Require(FindNodeBelow(ActiveScene().GetRootNode(), name));
            }

            [[nodiscard]] float X(StringView node) {
                return Require(Node(node).GetComponent<TransformComponent>()).GetPosition2D().x;
            }

            [[nodiscard]] bool BlocksInput() {
                return Require(Node("Badge").GetComponent<ClickableComponent>())._blocksInput;
            }

            [[nodiscard]] uint8_t LampRed() {
                return Require(Node("Lamp").GetComponent<QuadRendererComponent>())._color.r;
            }

            [[nodiscard]] static size_t StepCount() {
                return History().GetSteps().GetStepCount();
            }

            void Undo() {
                ASSERT_EQ(History().Undo(ActiveScene()), EditResult::Applied);
                Settle();
            }

            Path _dir;
            FileSystem _fileSystem;
            NodeFileImages _images{_fileSystem};
            ConfigManager _config{_fileSystem};
            IntrusivePtr<SceneManager> _manager;
            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            IntrusivePtr<AssetPanelWidget> _inspector;
            IntrusivePtr<SceneEditorWidget> _editor;
            String _text;
        };

    }  // namespace

    TEST_F(InspectorOverridesTest, AFieldThatDiffersFromThePrefabIsMarkedAndItsArrowGivesThePrefabsValueAsAStep) {
        Select(Node("Badge"));
        Click(kTransformCard);

        // Of the transform only x differs from the node file; it differs from the default as the other fields of the file do not matter
        ASSERT_EQ(Count(kArrow), 1u);
        EXPECT_NE(TextWhileHovering("##reset_x").find("Revert to the prefab: 10"), String::npos) << _text.c_str();

        Click("##reset_x");

        EXPECT_FLOAT_EQ(X("Badge"), kPrefabX);
        EXPECT_EQ(Count(kArrow), 0u);
        EXPECT_EQ(StepCount(), 1u);
        Undo();
        EXPECT_FLOAT_EQ(X("Badge"), kPersonX);
        EXPECT_EQ(Count(kArrow), 1u);
    }

    TEST_F(InspectorOverridesTest, AnUntouchedInstanceMarksNothingThoughItsFieldsDifferFromTheDefaults) {
        Select(Node("Leaf"));
        Click(kTransformCard);

        EXPECT_EQ(Count(kArrow), 0u);
        EXPECT_TRUE(Shows("No overrides")) << _text.c_str();
        EXPECT_TRUE(Shows("nodes/Leaf")) << _text.c_str();
    }

    TEST_F(InspectorOverridesTest, ACustomInspectorListsItsFieldsThatDifferFromThePrefabAndTheOthersAreMarkedInPlace) {
        Require(Node("Badge").GetComponent<ClickableComponent>())._actionName = "open"_intern;
        Select(Node("Badge"));
        Click(kClickableCard);

        EXPECT_TRUE(Shows("actionName differs from the prefab")) << _text.c_str();
        EXPECT_FALSE(Shows("blocksInput differs")) << _text.c_str();
        EXPECT_NE(TextWhileHovering("##reset_blocksInput").find("Revert to the prefab"), String::npos) << _text.c_str();

        Click("##reset_blocksInput");

        EXPECT_FALSE(BlocksInput());
        EXPECT_FLOAT_EQ(X("Badge"), kPersonX) << "the other override stays";
        EXPECT_EQ(StepCount(), 1u);
    }

    TEST_F(InspectorOverridesTest, ANodeUnderNoInstanceAndAnAddedComponentKeepTheDefaultMarks) {
        Select(Node("Plain"));
        Click(kTransformCard);

        EXPECT_EQ(Find(kSection), nullptr);
        EXPECT_NE(TextWhileHovering("##reset_x").find("Reset to 0"), String::npos) << _text.c_str();

        const auto added = New<QuadRendererComponent>();
        added->_color = kPersonColor;
        ASSERT_TRUE(History().AddComponent(ActiveScene(), Node("Leaf"), added));
        Select(Node("Leaf"));
        Click(kQuadCard);

        EXPECT_NE(TextWhileHovering("##reset_color").find("Reset to"), String::npos) << _text.c_str();
        EXPECT_EQ(_text.find("Revert to the prefab: r="), String::npos) << _text.c_str();
    }

    TEST_F(InspectorOverridesTest, TheArrowTakesBackAnOverrideThatADrawShowsAsThePrefabsValue) {
        Select(Node("Lamp"));
        Click(kQuadCard);
        DrawWriteLedger& ledger = CoreManager::GetDrawWriteLedger();
        ledger.BeginDraw(ActiveScene());
        Require(Node("Lamp").GetComponent<QuadRendererComponent>())._color = kPrefabColor;
        ledger.EndDraw(ActiveScene());
        Settle();

        Click("##reset_color");

        EXPECT_EQ(Count(kArrow), 0u) << "the authored value is the prefab's now";
        EXPECT_EQ(StepCount(), 1u);
        Undo();
        EXPECT_EQ(LampRed(), kPersonColor.r) << "the undo brings back what was authored";
    }

    TEST_F(InspectorOverridesTest, ARowOfTheSectionRevertsItsItemAsAStep) {
        Select(Node("Badge"));
        ASSERT_EQ(Count(kRow), 2u);
        EXPECT_TRUE(Shows("TransformComponent.x")) << _text.c_str();
        EXPECT_TRUE(Shows("ClickableComponent.blocksInput")) << _text.c_str();
        EXPECT_NE(TextWhileHovering("##revert_override0").find("Revert to the prefab: 10"), String::npos) << _text.c_str();

        Click("##revert_override0");

        EXPECT_FLOAT_EQ(X("Badge"), kPrefabX);
        EXPECT_TRUE(BlocksInput());
        EXPECT_EQ(Count(kRow), 1u);
        EXPECT_EQ(StepCount(), 1u);
        Undo();
        EXPECT_FLOAT_EQ(X("Badge"), kPersonX);
        EXPECT_EQ(Count(kRow), 2u);
    }

    TEST_F(InspectorOverridesTest, RevertingAnAddedChildThatIsSelectedLetsGoOfIt) {
        SceneNode& badge = Node("Badge");
        ASSERT_TRUE(History().AddNode(ActiveScene(), "Extra"_intern, &badge));
        Select(Node("Extra"));
        const SelectionRecorder told;
        ASSERT_EQ(Count(kRow), 1u);

        Click("##revert_override0");

        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Extra"), nullptr);
        EXPECT_GT(told.count, 0u);
        EXPECT_TRUE(told.nodes.empty());
        EXPECT_EQ(Find(kSection), nullptr);
        Undo();
        EXPECT_NE(FindNodeBelow(ActiveScene().GetRootNode(), "Extra"), nullptr);
    }

    TEST_F(InspectorOverridesTest, RevertAllIsOneStepAndKeepsTheSelection) {
        SceneNode& badge = Node("Badge");
        ASSERT_TRUE(History().RemoveNode(ActiveScene(), Node("Dot")));
        ASSERT_TRUE(History().AddNode(ActiveScene(), "Extra"_intern, &badge));
        Select(badge);
        const SelectionRecorder told;
        const size_t steps = StepCount();

        Click(kRevertAll);

        EXPECT_FLOAT_EQ(X("Badge"), kPrefabX);
        EXPECT_FALSE(BlocksInput());
        EXPECT_FLOAT_EQ(X("Dot"), 1.0f);
        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Extra"), nullptr);
        EXPECT_EQ(StepCount(), steps + 1);
        EXPECT_EQ(told.nodes, Vector<const SceneNode*>{&badge});
        EXPECT_TRUE(Shows("No overrides")) << _text.c_str();
        Undo();
        EXPECT_FLOAT_EQ(X("Badge"), kPersonX);
        EXPECT_NE(FindNodeBelow(ActiveScene().GetRootNode(), "Extra"), nullptr);
        EXPECT_EQ(FindNodeBelow(ActiveScene().GetRootNode(), "Dot"), nullptr);
    }

    TEST_F(InspectorOverridesTest, ALockedNodeTakesNoRevert) {
        Node("Badge").SetEditorFlags(EditorFlags::Locked);
        Select(Node("Badge"));

        Click("##revert_override0");
        Click(kRevertAll);

        EXPECT_FLOAT_EQ(X("Badge"), kPersonX);
        EXPECT_EQ(StepCount(), 0u);
    }

    TEST_F(InspectorOverridesTest, ASettledFrameOfASelectedInstanceAllocatesNothing) {
        Select(Node("Badge"));
        Click(kTransformCard);
        Click(kClickableCard);
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([this] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                Frame();
            }
        });
    }

}  // namespace BECore::Tests
