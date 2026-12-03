// The built-in drawers of colours and vectors (Widgets/FieldDrawers), as the inspector draws them, in an ImGui context with no backend.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Reflection/PropertyVisitorDispatch.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIElementStyle.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SceneEditor/ComponentInspectors.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <Widgets/SceneEditor/SceneEditorEdits.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr ImVec2 kWindowSize{600.0f, 880.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 3;
        constexpr int kManyFrames = 30;
        /// Longer than the delay of a tooltip at kFrameSeconds a frame
        constexpr int kTooltipFrames = 60;
        constexpr float kDragPixels = 40.0f;
        /// Far enough to leave any range of these cases
        constexpr float kLongDragPixels = 400.0f;
        /// An item of the picker this many frame heights wide and high is its colour square
        constexpr float kSquareInFrames = 6.0f;

        constexpr const char* kQuadScene = R"(
<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Quad"><components><component type="QuadRendererComponent"><color r="200" g="40" b="40" a="255"/></component></components></node>
</nodes></scene></scenes></SceneManager>)";

        size_t CountOf(StringView text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part); at != StringView::npos; at = text.find(part, at + part.size())) {
                ++count;
            }
            return count;
        }

        class FieldDrawersMathTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _fonts = LoadImGuiFonts(io, _buffers);
                SetActiveImGuiFonts(_fonts);
                ApplyImGuiTheme(ImGui::GetStyle(), 1.0f);
                _index.Arm(*ImGui::GetCurrentContext());
            }

            void TearDown() override {
                _index.Disarm();
                ImGui::DestroyContext();
                SetActiveImGuiFonts({});
            }

            /// One frame with what `_draw` draws; with @p log the text of the frame goes into `_text`
            void Frame(bool log = false) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
                ImGui::SetNextWindowSize(kWindowSize);
                ImGui::Begin("Inspector");
                if (log) {
                    ImGui::LogBegin(ImGuiLogFlags_OutputBuffer, 0);
                }
                _draw();
                if (log) {
                    _text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                    ImGui::LogFinish();
                }
                ImGui::End();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            /// One field of the inspector, as the generated walk visits it
            template <typename T>
            void Field(ImGuiPropertyVisitor& visitor, const FieldAttributes& attributes, T& value, StringView name) {
                _changed |= PropVisit::VisitField(visitor, attributes, [&] { return PropVisit::Visit(visitor, value, name); });
            }

            [[nodiscard]] const ImGuiItemRecord* Find(StringView part) const {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos) {
                        return &item;
                    }
                }
                return nullptr;
            }

            /// Presses on @p at, moves the pointer by @p distance to the right over a few frames and lets go
            void Drag(ImVec2 at, float distance) {
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(at.x, at.y);
                Frame();
                io.AddMouseButtonEvent(0, true);
                Frame();
                io.AddMousePosEvent(at.x + distance * 0.5f, at.y);
                Frame();
                io.AddMousePosEvent(at.x + distance, at.y);
                Settle();
                io.AddMouseButtonEvent(0, false);
                Settle();
            }

            void DragItem(StringView part, float distance = kDragPixels) {
                Settle();
                const ImGuiItemRecord* item = Find(part);
                ASSERT_NE(item, nullptr) << "no item " << String(part).c_str();
                Drag({item->CenterX(), item->CenterY()}, distance);
            }

            /// The text of a frame after the pointer rested on the item long enough for a tooltip
            String TextOver(StringView part) {
                Settle();
                const ImGuiItemRecord& item = Require(Find(part));
                ImGui::GetIO().AddMousePosEvent(item.CenterX(), item.CenterY());
                for (int i = 0; i < kTooltipFrames; ++i) {
                    Frame();
                }
                Frame(true);
                return _text;
            }

            /// Clicks the swatch of the only colour drawn, which is after its last channel
            void OpenPicker() {
                Settle();
                const ImGuiItemRecord& alpha = Require(Find("##W"));
                const ImVec2 swatch{alpha.maxX + ImGui::GetStyle().ItemInnerSpacing.x + (alpha.maxY - alpha.minY) * 0.5f, alpha.CenterY()};
                Drag(swatch, 0.0f);
            }

            /// The colour square of the open picker
            [[nodiscard]] const ImGuiItemRecord* PickerSquare() const {
                const float side = kSquareInFrames * ImGui::GetFrameHeight();
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.window).starts_with("##Popup") && item.maxX - item.minX > side && item.maxY - item.minY > side) {
                        return &item;
                    }
                }
                return nullptr;
            }

            ImGuiFontBuffers _buffers;
            ImGuiFonts _fonts;
            ImGuiItemIndex _index;
            MoveOnlyFunction<void()> _draw;
            String _text;
            bool _changed = false;
        };

    }  // namespace

    TEST_F(FieldDrawersMathTest, ADragOfAChannelWritesTheColourAndOnlyAnEditDropsTheThemeToken) {
        const PoolString primary = "primary"_intern;
        UIColor untouched{10, 20, 30, 200};
        untouched.token = primary;
        UIColor color = untouched;
        _draw = [this, &color] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, color, "tint");
        };
        for (int i = 0; i < kManyFrames; ++i) {
            Frame();
        }
        Frame(true);

        EXPECT_FALSE(_changed);
        EXPECT_TRUE(color == untouched);
        EXPECT_NE(_text.find("@primary"), String::npos) << _text.c_str();

        DragItem("##X");

        EXPECT_TRUE(_changed);
        EXPECT_GT(color.r, 10);
        EXPECT_EQ(color.g, 20);
        EXPECT_EQ(color.b, 30);
        EXPECT_EQ(color.a, 200);
        EXPECT_FALSE(color.HasToken());
    }

    TEST_F(FieldDrawersMathTest, TheNumbersOfAVectorStandOnOneRowAndDragByTheirNamesWithinTheFieldsRange) {
        Vec2 position{1.0f, 2.0f};
        Vec3 scale{0.5f, 0.5f, 0.5f};
        Rect area{0.0f, 0.0f, 10.0f, 10.0f};
        _draw = [this, &position, &scale, &area] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, position, "position");
            Field(visitor, {.hasRange = true, .rangeMin = 0.0, .rangeMax = 1.0}, scale, "scale");
            Field(visitor, {.step = 5.0}, area, "area");
        };
        Settle();
        const float row = Require(Find("##2_x")).minY;
        for (const StringView item : {"##2_y", "##2_w", "##2_h"}) {
            EXPECT_FLOAT_EQ(Require(Find(item)).minY, row) << String(item).c_str();
        }

        DragItem("y##label_0_y");

        EXPECT_TRUE(_changed);
        EXPECT_GT(position.y, 2.0f);
        EXPECT_FLOAT_EQ(position.x, 1.0f);

        DragItem("z##label_1_z", kLongDragPixels);
        EXPECT_FLOAT_EQ(scale.z, 1.0f);
        EXPECT_FLOAT_EQ(scale.y, 0.5f);

        // With a step and no range a pixel moves the number by one step
        DragItem("w##label_2_w", 8.0f);
        EXPECT_GT(area.w, 10.0f);
        EXPECT_FLOAT_EQ(std::fmod(area.w, 5.0f), 0.0f);
    }

    TEST_F(FieldDrawersMathTest, AnOptionalAndTheElementsOfAListGetTheDrawerToo) {
        Optional<Vec2> offset = Vec2{};
        Vector<Color> colors{Color{10, 20, 30, 255}, Color{10, 20, 30, 255}};
        _draw = [this, &offset, &colors] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, offset, "offset");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, colors, "colors");
        };
        Settle();

        EXPECT_NE(Find("x##label_"), nullptr);
        // The channels of the first element
        DragItem("##X");

        EXPECT_GT(At(colors, 0).r, 10);
        EXPECT_EQ(At(colors, 1).r, 10);
    }

    TEST_F(FieldDrawersMathTest, AReadOnlyColourAndVectorTakeNoDrag) {
        UIColor color = UIColor::FromToken("primary"_intern);
        Vec2 position{1.0f, 2.0f};
        _draw = [this, &color, &position] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.readOnly = true}, color, "tint");
            Field(visitor, {.readOnly = true}, position, "position");
        };

        DragItem("##X");
        DragItem("##1_x");
        DragItem("x##label_1_x");

        EXPECT_FALSE(_changed);
        EXPECT_EQ(color.r, 0);
        EXPECT_TRUE(color.HasToken());
        EXPECT_FLOAT_EQ(position.x, 1.0f);
    }

    TEST_F(FieldDrawersMathTest, TheTooltipOfAVectorShowsOnceOverItsRow) {
        Vec2 position;
        _draw = [this, &position] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.tooltip = "where it is"}, position, "position");
        };

        EXPECT_EQ(CountOf(TextOver("##0_x"), "where it is"), 1u) << _text.c_str();
    }

    TEST_F(FieldDrawersMathTest, TheAnchorOverridesOfAUIElementStyleGetTheVectorDrawer) {
        UIElementStyle style;
        style.rect.pivot = Vec2{0.5f, 0.5f};
        _draw = [this, &style] {
            ImGuiPropertyVisitor visitor;
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, style, "style");
        };

        DragItem("x##label_");

        EXPECT_GT(Require(style.rect.pivot).x, 0.5f);
        EXPECT_FALSE(style.rect.anchorMin.has_value()) << "an absent value stays absent";
        EXPECT_EQ(Find("pivot##"), nullptr) << "no tree node";
    }

    TEST_F(FieldDrawersMathTest, AGestureInTheColourPickerIsOneUndoStep) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kQuadScene));
        const IntrusivePtr<SceneManager> manager = New<SceneManager>();
        manager->Deserialize(deserializer);
        manager->Initialize();
        Scene& scene = Require(manager->GetSceneByName("Main"_intern));
        SceneNode& node = Require(FindNodeBelow(scene.GetRootNode(), "Quad"));
        QuadRendererComponent& quad = Require(node.GetComponent<QuadRendererComponent>());
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        history.Clear();
        history.Bind(scene);
        SceneEditorEdits edits;
        _draw = [&] {
            // The order of the Scene Editor's frame
            edits.SealFinishedGesture();
            edits.InspectCards(node, 1);
            edits.BeginCard(scene, 0, quad);
            if (RenderComponentInspector(&quad)) {
                edits.CommitCard(scene, 0, quad);
            }
        };
        const Color before = quad._color;

        OpenPicker();
        const ImGuiItemRecord* square = PickerSquare();
        ASSERT_NE(square, nullptr);
        const ImVec2 at{square->CenterX(), square->CenterY()};
        Drag(at, -kDragPixels);

        EXPECT_FALSE(ColorsEqual(quad._color, before));
        EXPECT_EQ(history.GetSteps().GetStepCount(), 1u);

        const Color first = quad._color;
        Drag(at, kDragPixels);
        EXPECT_EQ(history.GetSteps().GetStepCount(), 2u) << "another gesture is another step";

        EXPECT_EQ(history.Undo(scene), EditResult::Applied);
        EXPECT_TRUE(ColorsEqual(quad._color, first));

        edits.Release();
        history.Clear();
    }

    TEST_F(FieldDrawersMathTest, ASettledFrameOfColoursAndVectorsAllocatesNothing) {
        UIColor color = UIColor::FromToken("primary"_intern);
        Vec3 position;
        Rect area;
        _draw = [this, &color, &position, &area] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, color, "tint");
            Field(visitor, {.tooltip = "where it is"}, position, "position");
            Field(visitor, {}, area, "area");
        };
        _index.Disarm();  // the index copies the labels
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

}  // namespace BECore::Tests
