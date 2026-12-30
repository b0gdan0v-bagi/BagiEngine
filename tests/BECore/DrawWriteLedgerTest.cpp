// What a draw of an edited scene writes is no edit: a save and a copy leave it out, and whatever was written outside a draw is kept.

#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/DrawWriteLedgerTypes.h>
#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIImageComponent.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Generated/DrawWriteLedgerTypes.gen.hpp>
#include <Widgets/Viewport/ViewportGizmos.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<?xml version="1.0" encoding="UTF-8"?>
<SceneManager>
  <scenes>
    <scene type="Scene" name="Main">
      <nodes>
        <node ref="nodes/Screen" />
        <node name="Driver">
          <components>
            <component type="TransformComponent" x="10" />
            <component type="QuadRendererComponent" />
            <component type="DrawWriteTestComponent" />
          </components>
        </node>
      </nodes>
    </scene>
  </scenes>
</SceneManager>
)";

        // The screen of a game as its node file keeps it: hidden until a component shows it in its draw
        constexpr const char* kScreenFile = R"(<node name="Screen" contentVersion="{}"><components>
  <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize" visible="false">
    <elements>
      <element type="UIElement" name="Plate" width="200" height="100">
        <children>
          <element type="UIElement" name="Seat" width="10" height="10"/>
          <element type="UIElement" name="Picture" width="10" height="10"><components><component type="UIImageComponent" sprite="DrawProbeAuthored"/></components></element>
        </children>
      </element>
    </elements>
  </component>
</components></node>)";

        constexpr const char* kBareReference = R"(<node ref="nodes/Screen" />)";

        constexpr float kAuthoredX = 10.0f;
        constexpr float kDrawnX = 50.0f;
        constexpr float kPersonX = 70.0f;
        constexpr float kOtherDrawnX = 30.0f;
        constexpr float kSeatWidth = 10.0f;
        constexpr float kDraggedWidth = 20.0f;
        constexpr float kDrawnWidth = 15.0f;
        constexpr float kAnimatedFontSize = 41.0f;
        constexpr float kWrittenWidth = 12.0f;
        constexpr float kFirstDragX = 21.0f;
        constexpr float kLastDragX = 23.0f;
        constexpr int32_t kDragFrames = 3;
        constexpr int32_t kSettlingDraws = 3;

        PoolString AuthoredSprite() {
            return "DrawProbeAuthored"_intern;
        }

        PoolString DrawnSprite() {
            return "DrawProbeDrawn"_intern;
        }

        class DrawWriteLedgerTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _folder = TestTempDirectory("BagiEngineDrawWriteLedgerTest");
                RemoveDirectory(_folder);
                WriteFile(ConfigFile(), kSceneConfig);
                WriteFile(_folder / "root" / "config" / "nodes" / "Screen.xml", Format(kScreenFile, kContentVersion));
                _fileSystem.AddContentRoot(_folder / "root");
                _fileSystem.Initialize();
                _configs.Initialize();
                const NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
                _manager = LoadSceneManager(_configs.GetConfig(ConfigNames::scene), loader);
                _manager->Initialize();
                _scene = _manager->GetSceneByName("Main"_intern);
                ASSERT_NE(_scene, nullptr);
                EngineEnvironment::UseSceneManager(_manager);
                CoreManager::GetSceneEditHistory().Clear();
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetPlaySession().BeginEditing();
            }

            void TearDown() override {
                CoreManager::GetPlaySession().Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                _manager.Reset();
                RemoveDirectory(_folder);
            }

            Path ConfigFile() const {
                return _folder / "root" / "config" / "SceneConfig.xml";
            }

            /// The text of the scene file after a save of the live scene
            String Save() {
                const auto saved = SaveSceneToConfig(_configs, *_scene);
                EXPECT_TRUE(saved.has_value());
                return ReadFile(ConfigFile());
            }

            SceneNode& Node(StringView name) const {
                return Require(FindNodeBelow(_scene->GetRootNode(), name));
            }

            UICanvasComponent& Canvas(StringView node = "Screen") const {
                return Require(Node(node).GetComponent<UICanvasComponent>());
            }

            UIElement& Element(PoolString name, StringView node = "Screen") const {
                return Require(Canvas(node).GetRoot().FindByName(name));
            }

            UIImageComponent& Image(StringView node = "Screen") const {
                return Require(Element("Picture"_intern, node).GetComponent<UIImageComponent>());
            }

            TransformComponent& DriverTransform() const {
                return Require(Node("Driver").GetComponent<TransformComponent>());
            }

            DrawWriteTestComponent& Probe() const {
                return Require(Node("Driver").GetComponent<DrawWriteTestComponent>());
            }

            /// What the component of the case writes: the visibility of a canvas and of an element, and a sprite by a plain assignment
            void WriteTheScreen() {
                EXPECT_TRUE(UICanvasComponent::SetVisibleByName(*_scene, "Screen"_intern, true));
                EXPECT_TRUE(UICanvasComponent::SetElementVisibleByName(*_scene, "Seat"_intern, false));
                Image().sprite = DrawnSprite();
            }

            void ExpectTheScreenDrawn(StringView node = "Screen") const {
                EXPECT_TRUE(Canvas(node)._visible);
                EXPECT_FALSE(Element("Seat"_intern, node).style.visible);
                EXPECT_EQ(Image(node).sprite, DrawnSprite());
            }

            void ExpectTheScreenAuthored(StringView node = "Screen") const {
                EXPECT_FALSE(Canvas(node)._visible);
                EXPECT_TRUE(Element("Seat"_intern, node).style.visible);
                EXPECT_EQ(Image(node).sprite, AuthoredSprite());
            }

            /// One draw that makes @p write, and none after it
            template <typename TWrite>
            void DrawOnce(TWrite&& write) {
                Probe().onDraw = eastl::forward<TWrite>(write);
                _scene->Draw();
                Probe().onDraw = {};
            }

            void DrawDriverX(float x) {
                DrawOnce([this, x] { MoveToX(DriverTransform(), x); });
            }

            /// An edit of the x of the driver as an inspector makes one: a step of the history
            void EditDriverX(float x) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                IComponent* const edited[] = {&DriverTransform()};
                history.BeginEdit(*_scene, _capture, edited);
                MoveToX(DriverTransform(), x);
                EXPECT_TRUE(history.CommitEdit(*_scene, _capture, "Move"));
            }

            /// The same for the style of the element the draws hide
            template <typename TWrite>
            void EditSeat(TWrite&& write, StringView mergeTarget = {}) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                IComponent* const edited[] = {&Canvas()};
                history.BeginEdit(*_scene, _capture, edited);
                write(Element("Seat"_intern).style);
                EXPECT_TRUE(history.CommitEdit(*_scene, _capture, "Edit the seat", mergeTarget));
            }

            void HideTheSeat() {
                DrawOnce([this] { EXPECT_TRUE(UICanvasComponent::SetElementVisibleByName(*_scene, "Seat"_intern, false)); });
            }

            /// A drag of the drawn x and of the partly drawn seat, open with its writes seen by a draw
            void BeginDragOverDrawnValues() {
                DrawDriverX(kDrawnX);
                HideTheSeat();
                IComponent* const dragged[] = {&DriverTransform(), &Canvas()};
                CoreManager::GetSceneEditHistory().BeginEdit(*_scene, _capture, dragged);
                MoveToX(DriverTransform(), kPersonX);
                Element("Seat"_intern).style.rect.width = UILength::Px(kDraggedWidth);
                _scene->Draw();
            }

            /// A draw that writes another font size each frame, and with @p width the width too
            void AnimateTheSeat(int32_t frame, bool width = false) {
                DrawOnce([this, frame, width] {
                    UIElementStyle& style = Element("Seat"_intern).style;
                    style.fontSize = kAnimatedFontSize + static_cast<float>(frame);
                    if (width) {
                        style.rect.width = UILength::Px(kDrawnWidth);
                    }
                });
            }

            /// Opens a drag of the seat's width and moves it over some frames, a draw of @p draw after each move
            template <typename TDraw>
            void DragTheSeat(TDraw&& draw) {
                IComponent* const dragged[] = {&Canvas()};
                CoreManager::GetSceneEditHistory().BeginEdit(*_scene, _capture, dragged);
                for (int32_t frame = 1; frame <= kDragFrames; ++frame) {
                    Element("Seat"_intern).style.rect.width = UILength::Px(kDraggedWidth + static_cast<float>(frame));
                    draw(frame);
                }
            }

            /// As a viewport drag ends on Escape: the editor writes its start rect back, then the history is told
            void AbortTheSeatDrag(const UIRectSpec& start) {
                Element("Seat"_intern).style.rect = start;
                CoreManager::GetSceneEditHistory().CancelEdit(*_scene, _capture);
            }

            /// As the rect tool of the viewport writes: the whole rect it read at the press, with another x
            void WriteTheSeatRect(UIRectSpec start, float x) {
                start.x = UILength::Px(x);
                Element("Seat"_intern).style.rect = start;
            }

            void DrawSeatWidth(float width) {
                DrawOnce([this, width] { Element("Seat"_intern).style.rect.width = UILength::Px(width); });
            }

            /// A drag of the seat's x over a width drawn ahead of the press, which the later draws change each frame with @p animates and else leave alone, with
            /// @p undos steps undone under it, then the release
            void ExpectARectDragWithUndosUnderItToSaveNoDrawnWidth(int32_t undos, bool animates) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                const String authored = Save();
                for (int32_t i = 1; i <= undos; ++i) {
                    ASSERT_TRUE(history.SetNodeLayer(*_scene, Node("Driver"), i));
                }
                DrawSeatWidth(kDrawnWidth);
                float width = kDrawnWidth;
                const auto draw = [&] {
                    if (animates) {
                        DrawSeatWidth(width += 1.0f);
                    } else {
                        _scene->Draw();
                    }
                };
                const UIRectSpec start = Element("Seat"_intern).style.rect;
                IComponent* const dragged[] = {&Canvas()};
                history.BeginEdit(*_scene, _capture, dragged);
                WriteTheSeatRect(start, kFirstDragX);
                draw();

                for (int32_t i = 0; i < undos; ++i) {
                    history.SuspendEdit(*_scene, _capture);
                    ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
                    history.RebaseEdit(*_scene, _capture);
                    draw();
                    WriteTheSeatRect(start, kLastDragX + static_cast<float>(i - undos + 1));
                    draw();
                }
                ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

                {
                    const AuthoredView view(*_scene);
                    EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kSeatWidth));
                    EXPECT_EQ(Element("Seat"_intern).style.rect.x, UILength::Px(kLastDragX));
                }
                ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
                EXPECT_EQ(Save(), authored);
            }

            /// The commit of a drag of the seat under @p draw, its save and the undo of it
            template <typename TDraw>
            void ExpectADragToSaveOnlyTheWidth(const String& authored, TDraw&& draw) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                DragTheSeat(draw);

                ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

                const String dragged = Save();
                EXPECT_NE(dragged.find(R"(width="23")"), String::npos) << dragged.c_str();
                EXPECT_EQ(dragged.find("fontSize"), String::npos) << dragged.c_str();
                EXPECT_EQ(dragged.find(R"(visible="false" width)"), String::npos) << dragged.c_str();
                ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
                EXPECT_EQ(Save(), authored);
            }

            /// A drag over a drawn x that a draw of @p secondDraw writes over, then an undo of an earlier step under it and the release
            void ExpectADragToKeepItsValueThroughAnUndo(float secondDraw) {
                SceneEditHistory& history = CoreManager::GetSceneEditHistory();
                ASSERT_TRUE(history.SetNodeLayer(*_scene, Node("Driver"), 2));
                DrawDriverX(kDrawnX);
                IComponent* const dragged[] = {&DriverTransform()};
                history.BeginEdit(*_scene, _capture, dragged);
                MoveToX(DriverTransform(), kPersonX);
                DrawDriverX(secondDraw);

                history.SuspendEdit(*_scene, _capture);
                ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
                history.RebaseEdit(*_scene, _capture);
                ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

                const String saved = Save();
                EXPECT_NE(saved.find(R"(x="70")"), String::npos) << saved.c_str();
                ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
                const String undone = Save();
                EXPECT_NE(undone.find(R"(x="10")"), String::npos) << undone.c_str();
            }

            /// The undo of an edit over a drawn value, with a draw of @p secondDraw between the two
            void ExpectUndoToGiveTheAuthoredXBack(float secondDraw) {
                const String authored = Save();
                DrawDriverX(kDrawnX);
                EditDriverX(kPersonX);
                DrawDriverX(secondDraw);

                ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);

                EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kAuthoredX);
                EXPECT_EQ(Save(), authored);
            }

            static const FieldDesc* FindField(const TypedRef& object, StringView name) {
                for (const FieldRef& field : TypeRegistry::GetInstance().AllFields(*object.type)) {
                    if (field.field->name == name) {
                        return field.field;
                    }
                }
                return nullptr;
            }

            Path _folder;
            FileSystem _fileSystem;
            ConfigManager _configs{_fileSystem};
            IntrusivePtr<SceneManager> _manager;
            Scene* _scene = nullptr;
            SceneEditCapture _capture;
        };

    }  // namespace

    TEST_F(DrawWriteLedgerTest, ASaveLeavesOutWhatADrawWroteIntoAnInstance) {
        const String authored = Save();
        ASSERT_NE(authored.find(kBareReference), String::npos) << authored.c_str();
        Probe().onDraw = [this] { WriteTheScreen(); };

        _scene->Draw();

        EXPECT_EQ(Save(), authored);
        ExpectTheScreenDrawn();
        _scene->Draw();
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ASaveLeavesOutWhatADrawWroteIntoAnInlineNode) {
        const String authored = Save();
        QuadRendererComponent& quad = Require(Node("Driver").GetComponent<QuadRendererComponent>());

        DrawOnce([this, &quad] {
            MoveToX(DriverTransform(), kDrawnX);
            quad.SetEnabled(false);
        });

        EXPECT_EQ(Save(), authored);
        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kDrawnX);
        EXPECT_FALSE(quad.IsEnabled());
    }

    TEST_F(DrawWriteLedgerTest, AValueSetByHandAfterADrawIsSaved) {
        DrawDriverX(kDrawnX);
        EditDriverX(kPersonX);
        _scene->Draw();

        const String saved = Save();

        EXPECT_NE(saved.find(R"(x="70")"), String::npos) << saved.c_str();
    }

    TEST_F(DrawWriteLedgerTest, ADrawThatWritesEveryFrameOverAnEditLeavesTheEditToBeSaved) {
        Probe().onDraw = [this] { MoveToX(DriverTransform(), kDrawnX); };
        _scene->Draw();
        EditDriverX(kPersonX);
        _scene->Draw();

        const String saved = Save();

        EXPECT_NE(saved.find(R"(x="70")"), String::npos) << saved.c_str();
        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kDrawnX);
    }

    TEST_F(DrawWriteLedgerTest, AnUndoOfAnEditOverADrawnValueGivesTheAuthoredValueBack) {
        const String authored = Save();
        DrawDriverX(kDrawnX);
        EditDriverX(kPersonX);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);

        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kAuthoredX);
        EXPECT_EQ(Save(), authored);
        ASSERT_EQ(history.Redo(*_scene), EditResult::Applied);
        EXPECT_NE(Save().find(R"(x="70")"), String::npos);
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        DrawDriverX(kDrawnX);
        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kDrawnX);
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, AnUndoAfterTheSameDrawOverAnEditGivesTheAuthoredValueBack) {
        ExpectUndoToGiveTheAuthoredXBack(kDrawnX);
    }

    TEST_F(DrawWriteLedgerTest, AnUndoAfterAnotherDrawOverAnEditGivesTheAuthoredValueBack) {
        ExpectUndoToGiveTheAuthoredXBack(kOtherDrawnX);
    }

    TEST_F(DrawWriteLedgerTest, AGestureOverAPartlyDrawnValueIsOneStepOfAuthoredValues) {
        const String authored = Save();
        HideTheSeat();
        EditSeat([](UIElementStyle& style) { style.rect.width = UILength::Px(20.0f); }, "width");
        EditSeat([](UIElementStyle& style) { style.rect.width = UILength::Px(30.0f); }, "width");
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const String edited = Save();

        EXPECT_NE(edited.find(R"(width="30")"), String::npos) << edited.c_str();
        EXPECT_EQ(edited.find(R"(visible="false" width)"), String::npos) << edited.c_str();
        EXPECT_FALSE(Element("Seat"_intern).style.visible);
        EXPECT_EQ(history.GetSteps().GetStepCount(), 1u);
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Save(), authored);
        ASSERT_EQ(history.Redo(*_scene), EditResult::Applied);
        EXPECT_EQ(Save(), edited);
    }

    TEST_F(DrawWriteLedgerTest, ADrawThatTakesItsPartBackOutOfAnEditedValueEndsTheRecord) {
        HideTheSeat();
        // An attribute the authored style did not hold, which a merge puts at the end
        EditSeat([](UIElementStyle& style) { style.rect.x = UILength::Px(5.0f); });

        DrawOnce([this] { EXPECT_TRUE(UICanvasComponent::SetElementVisibleByName(*_scene, "Seat"_intern, true)); });

        UIElement& seat = Element("Seat"_intern);
        const FieldDesc& style = Require(FindField(TypedRef::Of(seat), "style"));
        EXPECT_EQ(CoreManager::GetDrawWriteLedger().FindAuthoredText(Canvas(), &seat, nullptr, style), nullptr);
    }

    TEST_F(DrawWriteLedgerTest, AStepOnAnElementThatADrawRenamedIsStillUndone) {
        const String authored = Save();
        EditSeat([](UIElementStyle& style) { style.rect.width = UILength::Px(kDraggedWidth); });
        UIElement& seat = Element("Seat"_intern);
        DrawOnce([&seat] { seat.name = "Taken"_intern; });

        ASSERT_EQ(CoreManager::GetSceneEditHistory().Undo(*_scene), EditResult::Applied);

        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ADrawUnderAnOpenEditPutsNothingOfItIntoTheStep) {
        const String authored = Save();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        IComponent* const edited[] = {&DriverTransform()};
        history.BeginEdit(*_scene, _capture, edited);
        MoveToY(DriverTransform(), kPersonX);
        DrawDriverX(kDrawnX);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Move"));

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);

        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kDrawnX);
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, AnAbortedDragOverDrawnValuesLeavesTheSaveAsItWas) {
        const String authored = Save();
        BeginDragOverDrawnValues();

        MoveToX(DriverTransform(), kDrawnX);
        Element("Seat"_intern).style.rect.width = UILength::Px(kSeatWidth);
        CoreManager::GetSceneEditHistory().CancelEdit(*_scene, _capture);

        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ADragOverDrawnValuesWithAnUndoUnderItRecordsAuthoredValues) {
        const String authored = Save();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.SetNodeLayer(*_scene, Node("Driver"), 2));
        BeginDragOverDrawnValues();

        history.SuspendEdit(*_scene, _capture);
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        history.RebaseEdit(*_scene, _capture);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));
        const String dragged = Save();
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);

        EXPECT_NE(dragged.find(R"(width="20")"), String::npos) << dragged.c_str();
        EXPECT_EQ(dragged.find(R"(visible="false" width)"), String::npos) << dragged.c_str();
        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kAuthoredX);
        EXPECT_TRUE(Element("Seat"_intern).style.visible);
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ADragUnderADrawThatAnimatesAnotherPartSavesOnlyTheDraggedPart) {
        const String authored = Save();
        AnimateTheSeat(0);

        ExpectADragToSaveOnlyTheWidth(authored, [this](int32_t frame) { AnimateTheSeat(frame); });
    }

    TEST_F(DrawWriteLedgerTest, ADragOfAnElementThatADrawHidesMeanwhileSavesItVisible) {
        const String authored = Save();

        ExpectADragToSaveOnlyTheWidth(authored, [this](int32_t) { HideTheSeat(); });
    }

    TEST_F(DrawWriteLedgerTest, AnAbortedDragUnderAnAnimatingDrawLeavesTheSaveAsItWas) {
        const String authored = Save();
        for (const bool drawsTheWidth : {false, true}) {
            SCOPED_TRACE(drawsTheWidth);
            AnimateTheSeat(0, drawsTheWidth);
            const UIRectSpec start = Element("Seat"_intern).style.rect;
            DragTheSeat([this, drawsTheWidth](int32_t frame) { AnimateTheSeat(frame, drawsTheWidth); });

            AbortTheSeatDrag(start);

            EXPECT_EQ(Save(), authored);
        }
    }

    TEST_F(DrawWriteLedgerTest, AnAbortedDragOfAnElementThatADrawHidMeanwhileLeavesTheSaveAsItWas) {
        const String authored = Save();
        const UIRectSpec start = Element("Seat"_intern).style.rect;
        DragTheSeat([this](int32_t) { HideTheSeat(); });

        AbortTheSeatDrag(start);

        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ADragThatADrawPutsBackKeepsWhatThePersonDragged) {
        const String authored = Save();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        IComponent* const dragged[] = {&DriverTransform()};
        history.BeginEdit(*_scene, _capture, dragged);
        MoveToX(DriverTransform(), kPersonX);
        DrawDriverX(kDrawnX);
        DrawDriverX(kAuthoredX);

        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        const String saved = Save();
        EXPECT_NE(saved.find(R"(x="70")"), String::npos) << saved.c_str();
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ADragThatADrawWroteOverKeepsItsValueThroughAnUndoUnderIt) {
        for (const float secondDraw : {kOtherDrawnX, kDrawnX}) {
            SCOPED_TRACE(secondDraw);
            CoreManager::GetSceneEditHistory().Clear();
            CoreManager::GetDrawWriteLedger().Clear();
            MoveToX(DriverTransform(), kAuthoredX);

            ExpectADragToKeepItsValueThroughAnUndo(secondDraw);
        }
    }

    TEST_F(DrawWriteLedgerTest, AnUndoUnderADragOfAnElementThatADrawRenamedHolds) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        UIElement& seat = Element("Seat"_intern);
        DrawOnce([&seat] { seat.name = "Taken"_intern; });
        IComponent* const edited[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, edited);
        seat.style.rect.width = UILength::Px(kDraggedWidth);
        SceneEditCapture other;
        history.BeginEdit(*_scene, other, edited);
        seat.opacity = 0.25f;
        ASSERT_TRUE(history.CommitEdit(*_scene, other, "Fade"));

        history.SuspendEdit(*_scene, _capture);
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        history.RebaseEdit(*_scene, _capture);

        EXPECT_FLOAT_EQ(seat.opacity, 1.0f);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));
        const String saved = Save();
        EXPECT_EQ(saved.find(R"(opacity="0.25")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(width="20")"), String::npos) << saved.c_str();
    }

    TEST_F(DrawWriteLedgerTest, AnUndoUnderADragThatWritesTheWholeRectSavesNoDrawnWidth) {
        ExpectARectDragWithUndosUnderItToSaveNoDrawnWidth(1, false);
    }

    TEST_F(DrawWriteLedgerTest, AnUndoUnderADragThatWritesTheWholeRectSavesNoAnimatedWidth) {
        ExpectARectDragWithUndosUnderItToSaveNoDrawnWidth(1, true);
    }

    TEST_F(DrawWriteLedgerTest, TwoUndosUnderADragThatWritesTheWholeRectSaveNoDrawnWidth) {
        for (const bool animates : {false, true}) {
            SCOPED_TRACE(animates);
            CoreManager::GetSceneEditHistory().Clear();
            CoreManager::GetDrawWriteLedger().Clear();
            Element("Seat"_intern).style.rect = {.width = UILength::Px(kSeatWidth), .height = UILength::Px(kSeatWidth)};

            ExpectARectDragWithUndosUnderItToSaveNoDrawnWidth(2, animates);
        }
    }

    TEST_F(DrawWriteLedgerTest, AValueWrittenIntoADrawnPartUnderADragStays) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        DrawSeatWidth(kDrawnWidth);
        const UIRectSpec start = Element("Seat"_intern).style.rect;
        IComponent* const dragged[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, dragged);
        WriteTheSeatRect(start, kFirstDragX);

        history.SuspendEdit(*_scene, _capture);
        SceneEditCapture client;
        history.BeginEdit(*_scene, client, dragged);
        Element("Seat"_intern).style.rect.width = UILength::Px(kWrittenWidth);
        ASSERT_TRUE(history.CommitEdit(*_scene, client, "Write"));
        history.RebaseEdit(*_scene, _capture);
        WriteTheSeatRect(start, kLastDragX);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        const AuthoredView view(*_scene);
        EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kWrittenWidth));
        EXPECT_EQ(Element("Seat"_intern).style.rect.x, UILength::Px(kLastDragX));
    }

    TEST_F(DrawWriteLedgerTest, AnUndoUnderAGizmoDragSavesNoDrawnPosition) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const String authored = Save();
        for (const bool animates : {false, true}) {
            SCOPED_TRACE(animates);
            history.Clear();
            CoreManager::GetDrawWriteLedger().Clear();
            DriverTransform().SetPosition2D({kAuthoredX, 0.0f});
            ASSERT_TRUE(history.SetNodeLayer(*_scene, Node("Driver"), 2));
            float y = kDrawnX;
            const auto drawY = [&] { DrawOnce([this, &y] { MoveToY(DriverTransform(), y); }); };
            drawY();
            SceneNode* const nodes[] = {&Node("Driver")};
            const Gizmo::Item items[] = {ItemOf(Node("Driver"))};
            GizmoEditSession session;
            const Vec2 press{kAuthoredX, kDrawnX};
            ASSERT_TRUE(session.Begin(*_scene, nodes, items, Gizmo::Tool::Translate, Gizmo::Space::World, Gizmo::Handle::Free, press, {}));
            IComponent* const dragged[] = {&DriverTransform()};
            history.BeginEdit(*_scene, _capture, dragged);
            const auto frame = [&](float x) {
                session.Update(*_scene, {x, kDrawnX}, false, false);
                if (animates) {
                    y += 1.0f;
                    drawY();
                } else {
                    _scene->Draw();
                }
            };
            frame(kOtherDrawnX);

            history.SuspendEdit(*_scene, _capture);
            ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
            history.RebaseEdit(*_scene, _capture);
            // The pointer stands still, so the session writes nothing
            frame(kOtherDrawnX);
            frame(kPersonX);
            frame(kPersonX);
            session.Finish(*_scene);
            ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

            {
                const AuthoredView view(*_scene);
                EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kPersonX);
                EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().y, 0.0f);
            }
            ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
            EXPECT_EQ(Save(), authored);
        }
    }

    TEST_F(DrawWriteLedgerTest, BeginningAnEditOverDrawnValuesAgainAllocatesNothing) {
        DrawDriverX(kDrawnX);
        HideTheSeat();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        IComponent* const edited[] = {&DriverTransform(), &Canvas()};
        history.BeginEdit(*_scene, _capture, edited);

        ExpectNoAllocations([&] { history.BeginEdit(*_scene, _capture, edited); });
    }

    TEST_F(DrawWriteLedgerTest, TheDrawnValueSetByHandStaysAnEditThroughTheUndoOfSomethingElse) {
        DrawDriverX(kDrawnX);
        EditDriverX(kPersonX);
        _scene->Draw();
        EditDriverX(kDrawnX);
        _scene->Draw();
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.SetNodeLayer(*_scene, Node("Driver"), 2));

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);

        const String saved = Save();
        EXPECT_NE(saved.find(R"(x="50")"), String::npos) << saved.c_str();
    }

    TEST_F(DrawWriteLedgerTest, ADrawThatWritesTheAuthoredValueBackLeavesNoRecord) {
        DrawWriteLedger& ledger = CoreManager::GetDrawWriteLedger();
        const FieldDesc& x = Require(FindField(TypedRef::Of(DriverTransform()), "x"));
        DrawDriverX(kDrawnX);
        const String* const authored = ledger.FindAuthoredText(DriverTransform(), nullptr, nullptr, x);
        ASSERT_NE(authored, nullptr);
        EXPECT_NE(authored->find("10"), String::npos) << authored->c_str();

        DrawDriverX(kAuthoredX);

        EXPECT_EQ(ledger.FindAuthoredText(DriverTransform(), nullptr, nullptr, x), nullptr);
    }

    TEST_F(DrawWriteLedgerTest, AnElementInsertedAboveADrawnOneLeavesNoOverrideOfIt) {
        const String authored = Save();
        DrawOnce([this] { EXPECT_TRUE(UICanvasComponent::SetElementVisibleByName(*_scene, "Seat"_intern, false)); });

        ASSERT_TRUE(CoreManager::GetSceneEditHistory().InsertListElement(*_scene, Canvas(), "elements[0].children", 0, "UIElement").has_value());
        _scene->Draw();
        const String saved = Save();

        EXPECT_NE(saved, authored) << "the inserted element is saved";
        EXPECT_EQ(saved.find(R"(visible="false")"), String::npos) << saved.c_str();
        EXPECT_FALSE(Element("Seat"_intern).style.visible);
    }

    TEST_F(DrawWriteLedgerTest, ADuplicateOfAnInstanceCopiesTheAuthoredValues) {
        DrawOnce([this] { WriteTheScreen(); });

        const IntrusivePtr<SceneNode> copy = CoreManager::GetSceneEditHistory().DuplicateNode(*_scene, Node("Screen"));

        ASSERT_TRUE(copy);
        ExpectTheScreenAuthored(copy->GetName().ToStringView());
        ExpectTheScreenDrawn();
    }

    TEST_F(DrawWriteLedgerTest, TheRecordsLastThroughAPlayAndItsStop) {
        const String authored = Save();
        DrawOnce([this] { WriteTheScreen(); });
        PlaySession& session = CoreManager::GetPlaySession();

        session.Play(true);
        session.Stop();

        ExpectTheScreenDrawn();
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ARemovedNodeThatAnUndoBringsBackStillLeavesTheDrawOut) {
        const String authored = Save();
        DrawOnce([this] { WriteTheScreen(); });
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.RemoveNode(*_scene, Node("Screen")));
        _scene->Draw();

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);

        ExpectTheScreenDrawn();
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ARemovedComponentThatAnUndoBringsBackHoldsTheAuthoredValues) {
        const String authored = Save();
        DrawOnce([this] { WriteTheScreen(); });
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.RemoveComponent(*_scene, Node("Screen"), Canvas()));
        _scene->Draw();

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        _scene->Draw();

        ExpectTheScreenAuthored();
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, AReplacedComponentThatAnUndoBringsBackHoldsTheAuthoredValues) {
        const String authored = Save();
        DrawDriverX(kDrawnX);
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.AddComponent(*_scene, Node("Driver"), New<TransformComponent>()));
        _scene->Draw();

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        _scene->Draw();

        EXPECT_FLOAT_EQ(DriverTransform().GetPosition2D().x, kAuthoredX);
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, ARemovedElementThatAnUndoBringsBackHoldsTheAuthoredValues) {
        const String authored = Save();
        DrawOnce([this] { WriteTheScreen(); });
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        ASSERT_TRUE(history.RemoveListElement(*_scene, Canvas(), "elements[0].children", 1).has_value());
        _scene->Draw();

        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        _scene->Draw();
        EXPECT_EQ(Image().sprite, AuthoredSprite());
        EXPECT_EQ(Save(), authored);

        // A redo removes it through the command of the step
        DrawOnce([this] { WriteTheScreen(); });
        ASSERT_EQ(history.Redo(*_scene), EditResult::Applied);
        _scene->Draw();
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        _scene->Draw();

        EXPECT_EQ(Image().sprite, AuthoredSprite());
        EXPECT_EQ(Save(), authored);
    }

    TEST_F(DrawWriteLedgerTest, OutsideTheEditStateWhatADrawWroteIsSaved) {
        const String authored = Save();
        DrawOnce([this] { WriteTheScreen(); });
        // The Play mode runs the scenes as they are
        CoreManager::GetPlaySession().Play(false);
        DrawDriverX(kDrawnX);

        const String saved = Save();

        EXPECT_EQ(saved.find(kBareReference), String::npos) << saved.c_str();
        EXPECT_NE(saved.find(R"(x="50")"), String::npos) << saved.c_str();
        ExpectTheScreenDrawn();
    }

    TEST_F(DrawWriteLedgerTest, AuthoredViewsNestAndGiveTheDrawnValuesBack) {
        DrawOnce([this] { WriteTheScreen(); });

        {
            const AuthoredView outer(*_scene);
            ExpectTheScreenAuthored();
            {
                const AuthoredView inner(*_scene);
                ExpectTheScreenAuthored();
            }
            ExpectTheScreenAuthored();
        }

        ExpectTheScreenDrawn();
    }

    TEST_F(DrawWriteLedgerTest, SettledDrawsOfAnEditedSceneAllocateNothing) {
        // One record a person's value supersedes, and those the draws go on writing
        DrawDriverX(kDrawnX);
        MoveToX(DriverTransform(), kPersonX);
        Probe().onDraw = [this] {
            UICanvasComponent::SetVisibleByName(*_scene, "Screen"_intern, true);
            UICanvasComponent::SetElementVisibleByName(*_scene, "Seat"_intern, false);
            Image().sprite = DrawnSprite();
        };
        for (int32_t i = 0; i < kSettlingDraws; ++i) {
            _scene->Draw();
        }

        ExpectNoAllocations([this] {
            _scene->Draw();
            _scene->Draw();
        });
    }

    TEST_F(DrawWriteLedgerTest, AnUndoUnderADragIsNotTakenBackByTheWholeRectItWrites) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        EditSeat([](UIElementStyle& style) { style.rect.width = UILength::Px(kWrittenWidth); });
        const UIRectSpec start = Element("Seat"_intern).style.rect;
        IComponent* const dragged[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, dragged);
        WriteTheSeatRect(start, kFirstDragX);

        history.SuspendEdit(*_scene, _capture);
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        history.RebaseEdit(*_scene, _capture);
        WriteTheSeatRect(start, kLastDragX);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kSeatWidth));
        EXPECT_EQ(Element("Seat"_intern).style.rect.x, UILength::Px(kLastDragX));
        ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
        EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kSeatWidth));
    }

    TEST_F(DrawWriteLedgerTest, AnUndoUnderADragHoldsThroughTheNextSuspend) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        EditSeat([](UIElementStyle& style) { style.rect.width = UILength::Px(kWrittenWidth); });
        EditSeat([](UIElementStyle& style) { style.rect.width = UILength::Px(kDraggedWidth); });
        const UIRectSpec start = Element("Seat"_intern).style.rect;
        IComponent* const dragged[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, dragged);
        for (const float x : {kFirstDragX, kLastDragX}) {
            WriteTheSeatRect(start, x);
            history.SuspendEdit(*_scene, _capture);
            ASSERT_EQ(history.Undo(*_scene), EditResult::Applied);
            history.RebaseEdit(*_scene, _capture);
        }
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kSeatWidth));
        EXPECT_EQ(Element("Seat"_intern).style.rect.x, UILength::Px(kLastDragX));
    }

    TEST_F(DrawWriteLedgerTest, AStepRecordedUnderADragIsNotTakenBackByTheWholeRectItWrites) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        const UIRectSpec start = Element("Seat"_intern).style.rect;
        IComponent* const dragged[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, dragged);
        WriteTheSeatRect(start, kFirstDragX);

        SceneEditCapture other;
        history.BeginEdit(*_scene, other, dragged);
        Element("Seat"_intern).style.rect.width = UILength::Px(kWrittenWidth);
        ASSERT_TRUE(history.CommitEdit(*_scene, other, "Write"));
        WriteTheSeatRect(start, kLastDragX);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kWrittenWidth));
        EXPECT_EQ(Element("Seat"_intern).style.rect.x, UILength::Px(kLastDragX));
    }

    TEST_F(DrawWriteLedgerTest, AfterAReleaseTheElementShowsWhatWasWrittenOverADrawnPart) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        DrawSeatWidth(kDrawnWidth);
        const UIRectSpec start = Element("Seat"_intern).style.rect;
        IComponent* const dragged[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, dragged);
        WriteTheSeatRect(start, kFirstDragX);

        history.SuspendEdit(*_scene, _capture);
        SceneEditCapture client;
        history.BeginEdit(*_scene, client, dragged);
        Element("Seat"_intern).style.rect.width = UILength::Px(kWrittenWidth);
        ASSERT_TRUE(history.CommitEdit(*_scene, client, "Write"));
        history.RebaseEdit(*_scene, _capture);
        WriteTheSeatRect(start, kLastDragX);
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        EXPECT_EQ(Element("Seat"_intern).style.rect.width, UILength::Px(kWrittenWidth));
    }

    TEST_F(DrawWriteLedgerTest, ADragOfAnElementThatAnInsertMovedKeepsWhatItWrites) {
        SceneEditHistory& history = CoreManager::GetSceneEditHistory();
        UIElement& seat = Element("Seat"_intern);
        const UIRectSpec start = seat.style.rect;
        IComponent* const dragged[] = {&Canvas()};
        history.BeginEdit(*_scene, _capture, dragged);
        WriteTheSeatRect(start, kFirstDragX);

        history.SuspendEdit(*_scene, _capture);
        ASSERT_TRUE(history.InsertListElement(*_scene, Canvas(), "elements[0].children", 0, "UIElement").has_value());
        history.RebaseEdit(*_scene, _capture);
        UIRectSpec moved = start;
        moved.x = UILength::Px(kLastDragX);
        seat.style.rect = moved;
        ASSERT_TRUE(history.CommitEdit(*_scene, _capture, "Drag"));

        EXPECT_EQ(seat.style.rect.x, UILength::Px(kLastDragX));
    }

}  // namespace BECore::Tests
