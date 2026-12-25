// The built-in drawers of colours and vectors (Widgets/FieldDrawers), as the inspector draws them, in an ImGui context with no backend.

#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Math/Color.h>
#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4d.h>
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

            /// The visible item whose label holds @p part, the one @p skip of them below the first
            [[nodiscard]] const ImGuiItemRecord* Find(StringView part, size_t skip = 0) const {
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label).find(part) != StringView::npos && skip-- == 0) {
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

            /// A vector of 2 and one of 3 numbers on one row each, dragged by their names, the second within its field's range
            template <typename TVec2, typename TVec3>
            void ExpectNumbersOfVectorsOnOneRowAndDraggedByName() {
                TVec2 position{1, 2};
                TVec3 scale{0.5, 0.5, 0.5};
                _draw = [this, &position, &scale] {
                    ImGuiPropertyVisitor visitor;
                    Field(visitor, {}, position, "position");
                    Field(visitor, {.hasRange = true, .rangeMin = 0.0, .rangeMax = 1.0}, scale, "scale");
                };
                Settle();
                const float row = Require(Find("##0_x")).minY;
                EXPECT_FLOAT_EQ(Require(Find("##0_y")).minY, row);
                const float scaleRow = Require(Find("##1_x")).minY;
                EXPECT_FLOAT_EQ(Require(Find("##1_z")).minY, scaleRow);

                DragItem("y##label_0_y");

                EXPECT_TRUE(_changed);
                EXPECT_GT(position.y, 2.0);
                EXPECT_EQ(position.x, 1.0);

                DragItem("z##label_1_z", kLongDragPixels);
                EXPECT_EQ(scale.z, 1.0);
                EXPECT_EQ(scale.y, 0.5);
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
        ExpectNumbersOfVectorsOnOneRowAndDraggedByName<Vec2, Vec3>();
    }

    TEST_F(FieldDrawersMathTest, TheNumbersOfADoubleVectorStandOnOneRowAndDragByTheirNamesWithinTheFieldsRange) {
        ExpectNumbersOfVectorsOnOneRowAndDraggedByName<Vec2d, Vec3d>();
    }

    TEST_F(FieldDrawersMathTest, TheFourNumbersOfARectStandOnOneRowAndDragByTheirNamesWithAStep) {
        Rect area{0.0f, 0.0f, 10.0f, 10.0f};
        _draw = [this, &area] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.step = 5.0}, area, "area");
        };
        Settle();
        const float row = Require(Find("##0_x")).minY;
        for (const StringView item : {"##0_y", "##0_w", "##0_h"}) {
            EXPECT_FLOAT_EQ(Require(Find(item)).minY, row) << String(item).c_str();
        }

        // With a step and no range a pixel moves the number by one step
        DragItem("w##label_0_w", 8.0f);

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

    TEST_F(FieldDrawersMathTest, AnOptionalAndTheElementsOfAListOfDoubleVectorsGetTheDrawerToo) {
        Optional<Vec2d> offset = Vec2d{};
        Vector<Vec3d> points{Vec3d{1, 2, 3}, Vec3d{1, 2, 3}};
        _draw = [this, &offset, &points] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, offset, "offset");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, points, "points");
        };
        Settle();

        EXPECT_NE(Find("x##label_"), nullptr);
        EXPECT_NE(Find("z##label_"), nullptr) << "the elements of the list stand on one row each";
        DragItem("z##label_");

        EXPECT_GT(At(points, 0).z, 3.0);
        EXPECT_EQ(At(points, 0).x, 1.0);
        EXPECT_EQ(At(points, 1).z, 3.0);
    }

    TEST_F(FieldDrawersMathTest, TheOtherDoubleTypesAreDrawnByTheGenericEditorAndADragChangesOneComponent) {
        Vec4d vector{1, 2, 3, 4};
        Quatd rotation{0.0, 0.0, 0.0, 1.0};
        Mat4d matrix;
        _draw = [this, &vector, &rotation, &matrix] {
            ImGuiPropertyVisitor visitor;
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, vector, "vector");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, rotation, "rotation");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, matrix, "matrix");
        };
        Settle();
        for (const StringView part : {"w##label_", "m00##label_", "m33##label_"}) {
            EXPECT_NE(Find(part), nullptr) << String(part).c_str();
        }
        const Vec4d vectorBefore = vector;
        const Quatd rotationBefore = rotation;
        const Mat4d matrixBefore = matrix;

        DragItem("m12##label_");

        EXPECT_TRUE(_changed);
        EXPECT_GT(matrix(1, 2), matrixBefore(1, 2));
        for (size_t row = 0; row < Mat4d::kDimension; ++row) {
            for (size_t column = 0; column < Mat4d::kDimension; ++column) {
                if (row != 1 || column != 2) {
                    EXPECT_EQ(matrix(row, column), matrixBefore(row, column)) << row << "," << column;
                }
            }
        }
        EXPECT_EQ(vector.x, vectorBefore.x);
        EXPECT_EQ(rotation.w, rotationBefore.w);

        // The first item of that name in the window is the vector's, the quaternion's comes after it
        DragItem("y##label_");
        EXPECT_GT(vector.y, vectorBefore.y);
        EXPECT_EQ(vector.x, vectorBefore.x);
        EXPECT_EQ(vector.z, vectorBefore.z);
        EXPECT_EQ(vector.w, vectorBefore.w);
        EXPECT_EQ(rotation.y, rotationBefore.y);

        const Vec4d vectorAfter = vector;
        const ImGuiItemRecord& second = Require(Find("y##label_", 1));
        Drag({second.CenterX(), second.CenterY()}, kDragPixels);
        EXPECT_GT(rotation.y, rotationBefore.y);
        EXPECT_EQ(rotation.x, rotationBefore.x);
        EXPECT_EQ(rotation.z, rotationBefore.z);
        EXPECT_EQ(rotation.w, rotationBefore.w);
        EXPECT_EQ(vector, vectorAfter);
    }

    TEST_F(FieldDrawersMathTest, ADoubleKeepsItsPrecisionThroughFramesThatEditNothing) {
        const double awkward = 0.1 + 1e-12;
        Vec2d offset{awkward, -1e-17};
        Vec3d position{awkward, 1e300, -1e-17};
        Quatd rotation{awkward, 0.0, 0.0, 1.0};
        _draw = [this, &offset, &position, &rotation] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, offset, "offset");
            Field(visitor, {}, position, "position");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, rotation, "rotation");
        };

        for (int i = 0; i < kManyFrames; ++i) {
            Frame();
        }

        EXPECT_FALSE(_changed);
        EXPECT_EQ(offset, (Vec2d{awkward, -1e-17}));
        EXPECT_EQ(position, (Vec3d{awkward, 1e300, -1e-17}));
        EXPECT_EQ(rotation.x, awkward);
    }

    TEST_F(FieldDrawersMathTest, AReadOnlyColourAndVectorTakeNoDrag) {
        UIColor color = UIColor::FromToken("primary"_intern);
        Vec2 position{1.0f, 2.0f};
        Vec3d point{1.0, 2.0, 3.0};
        _draw = [this, &color, &position, &point] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.readOnly = true}, color, "tint");
            Field(visitor, {.readOnly = true}, position, "position");
            Field(visitor, {.readOnly = true}, point, "point");
        };

        DragItem("##X");
        DragItem("##1_x");
        DragItem("x##label_1_x");
        DragItem("##2_x");
        DragItem("z##label_2_z");

        EXPECT_FALSE(_changed);
        EXPECT_EQ(color.r, 0);
        EXPECT_TRUE(color.HasToken());
        EXPECT_FLOAT_EQ(position.x, 1.0f);
        EXPECT_EQ(point, (Vec3d{1.0, 2.0, 3.0}));
    }

    TEST_F(FieldDrawersMathTest, TheTooltipOfAVectorShowsOnceOverItsRow) {
        Vec2 position;
        _draw = [this, &position] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.tooltip = "where it is"}, position, "position");
        };

        EXPECT_EQ(CountOf(TextOver("##0_x"), "where it is"), 1u) << _text.c_str();
    }

    TEST_F(FieldDrawersMathTest, TheTooltipOfADoubleVectorShowsOnceOverItsRow) {
        Vec3d position;
        _draw = [this, &position] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {.tooltip = "where it is"}, position, "position");
        };

        EXPECT_EQ(CountOf(TextOver("##0_y"), "where it is"), 1u) << _text.c_str();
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
        Vec2d offset;
        Vec3d point;
        Vec4d vector;
        Quatd rotation;
        Mat4d matrix;
        _draw = [&] {
            ImGuiPropertyVisitor visitor;
            Field(visitor, {}, color, "tint");
            Field(visitor, {.tooltip = "where it is"}, position, "position");
            Field(visitor, {}, area, "area");
            Field(visitor, {}, offset, "offset");
            Field(visitor, {}, point, "point");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, vector, "vector");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, rotation, "rotation");
            ImGui::SetNextItemOpen(true);
            Field(visitor, {}, matrix, "matrix");
        };
        _index.Disarm();  // the index copies the labels
        Settle();

        ExpectNoAllocations([this] { Settle(); });
    }

}  // namespace BECore::Tests
