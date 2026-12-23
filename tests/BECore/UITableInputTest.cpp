#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/UIInput.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UIVars.h>
#include <Common/Require.h>
#include <Common/UIInputEvents.h>
#include <Common/UILayoutMatrix.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr double kFrame = 1.0 / 64.0;  // a binary fraction, so the game clock adds it up exactly
        constexpr int kFrameLimit = 1000;
        constexpr float kWidth = 200.0f;
        constexpr float kHeight = 300.0f;
        constexpr float kHeader = 50.0f;
        constexpr float kRow = 100.0f;
        constexpr float kColumns = 450.0f;  // three of 150
        constexpr int kRows = 100;
        constexpr float kMaxAcross = kColumns - kWidth;
        constexpr float kMaxDown = static_cast<float>(kRows) * kRow - (kHeight - kHeader);

        // "Table" at (0, 0, 200 x 300): a header of three columns of 150 over rows of 100, a button in the first and in the last cell of a row
        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
        <elements>
          <element type="UITable" name="Table" bind="tableRows" x="0" y="0" width="200" height="300" scrollBar="Always" scrollAxis="Vertical" snap="Start">
            <children>
              <element type="UIElement" name="Header" height="50">
                <children>
                  <element type="UIElement" name="a" width="150"/>
                  <element type="UIElement" name="b" width="150"/>
                  <element type="UIElement" name="c" width="150"/>
                </children>
              </element>
              <element type="UIElement" name="Row" height="100">
                <children>
                  <element type="UIElement" name="First"><components><component type="UIInputClicker" action="First" value="$index"/></components></element>
                  <element type="UIElement" name="Second" color="40,40,40,255"/>
                  <element type="UIElement" name="Third"><components><component type="UIInputClicker" action="Third" value="$index"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class UITableInputTest : public UISceneFixture {
    protected:
        void SetUp() override {
            UISceneFixture::SetUp();
            CoreManager::GetTime().Reset();
            CoreManager::GetUIVars().Set("tableRows"_intern, kRows);
            ASSERT_NO_FATAL_FAILURE(LoadScene(kSceneXml));
            ASSERT_TRUE(_canvas);
            Frame();
        }

        void TearDown() override {
            UISceneFixture::TearDown();
            CoreManager::GetTime().Reset();
        }

        UITable& Table() const {
            return Get<UITable>("Table");
        }
        UIElement& Header() const {
            return *Table().GetShownChildren()[0];
        }
        UIListView& Body() const {
            return Require(Table().GetShownChildren()[1]->AsListView());
        }
        /// The row of the body at place @p k of the shown ones
        UIElement& Row(size_t k) const {
            return *Body().GetShownChildren()[k];
        }

        void Frame() {
            CoreManager::GetTime().Advance(kFrame);
            Draw();
        }

        /// Frames until neither view moves
        void Settle() {
            for (int frame = 0; frame < kFrameLimit && (Table().GetMotion().IsMoving() || Body().GetMotion().IsMoving()); ++frame) {
                Frame();
            }
            Frame();
        }

        static UIInput& Input() {
            return CoreManager::GetUIInput();
        }

        void Drag(Vec2 from, Vec2 to) {
            Input().DispatchMouseButtonDown(Button(from.x, from.y, true));
            Input().DispatchMouseMotion(Motion(to.x, to.y, SDL_BUTTON_LMASK));
            Frame();
            Input().DispatchMouseButtonUp(Button(to.x, to.y, false));
            Settle();
        }

        static void Click(float x, float y) {
            Input().DispatchMouseButtonDown(Button(x, y, true));
            Input().DispatchMouseButtonUp(Button(x, y, false));
        }

        /// The header is where the columns of the rows are, and at the top of the table
        void ExpectHeaderOverTheColumns() const {
            EXPECT_FLOAT_EQ(Header().rect.x, -Table().GetOffset());
            EXPECT_FLOAT_EQ(Header().rect.y, 0.0f);
            EXPECT_FLOAT_EQ(Row(0).rect.x, Header().rect.x);
            EXPECT_FLOAT_EQ(Row(0).children[2]->rect.x, Header().children[2]->rect.x);
        }
    };

    TEST_F(UITableInputTest, ADragOrAWheelMovesOneAxisAndTheHeaderStaysOnTop) {
        Drag({150.0f, 200.0f}, {50.0f, 195.0f});
        const float across = Table().GetOffset();
        EXPECT_GT(across, 0.0f);
        EXPECT_FLOAT_EQ(Body().GetOffset(), 0.0f);
        ExpectHeaderOverTheColumns();

        Drag({100.0f, 250.0f}, {105.0f, 100.0f});
        const float down = Body().GetOffset();
        EXPECT_GT(down, 0.0f);
        EXPECT_FLOAT_EQ(Table().GetOffset(), across);
        ExpectHeaderOverTheColumns();

        // The header is no part of the rows' view: a vertical drag on it moves nothing
        Drag({100.0f, 40.0f}, {100.0f, 5.0f});
        EXPECT_FLOAT_EQ(Body().GetOffset(), down);
        EXPECT_FLOAT_EQ(Table().GetOffset(), across);

        Input().DispatchMouseWheel(WheelTurn(100.0f, 200.0f, -1.0f, 0.0f));
        Settle();
        EXPECT_LT(Table().GetOffset(), across);
        EXPECT_FLOAT_EQ(Body().GetOffset(), down);
        ExpectHeaderOverTheColumns();

        const float turned = Table().GetOffset();
        Input().DispatchMouseWheel(WheelTurn(100.0f, 200.0f, 0.0f, -1.0f));
        Settle();
        EXPECT_GT(Body().GetOffset(), down);
        EXPECT_FLOAT_EQ(Table().GetOffset(), turned);
        ExpectHeaderOverTheColumns();
    }

    TEST_F(UITableInputTest, TheBarOfTheRowsStaysAtTheVisibleEdgeAndIsDragged) {
        const float edge = kWidth - UIScrollView::kThumbMargin - UIScrollView::kThumbThickness;
        for (const float offset : {0.0f, 100.0f, kMaxAcross}) {
            SCOPED_TRACE(offset);
            Table().ScrollTo(offset);
            EXPECT_FLOAT_EQ(Body().GetThumbRect().x, edge);
        }

        const Rect thumb = Body().GetThumbRect();
        Drag({thumb.x + 1.0f, thumb.y + 2.0f}, {thumb.x + 1.0f, thumb.y + 82.0f});
        EXPECT_GT(Body().GetOffset(), kRow) << "a thumb moves the content faster than the pointer";
        EXPECT_FLOAT_EQ(Table().GetOffset(), kMaxAcross);
    }

    TEST_F(UITableInputTest, TheBarOfTheTableTurnsHeaderAndRowsTogether) {
        const Rect thumb = Table().GetThumbRect();
        ASSERT_FALSE(thumb.IsEmpty());
        Drag({thumb.x + 2.0f, thumb.y + 1.0f}, {thumb.x + 200.0f, thumb.y + 1.0f});

        EXPECT_FLOAT_EQ(Table().GetOffset(), kMaxAcross);
        EXPECT_FLOAT_EQ(Body().GetOffset(), 0.0f);
        ExpectHeaderOverTheColumns();
    }

    TEST_F(UITableInputTest, AButtonOfACellIsPressedWhereItIsShown) {
        ActionLog log;
        const float y = kHeader + kRow * 0.5f;
        Click(350.0f, y);  // the last column is out of the table
        EXPECT_EQ(log.Total(), 0u);

        Table().ScrollTo(kMaxAcross);
        Frame();
        Click(350.0f - kMaxAcross, y);
        ASSERT_EQ(log.Total(), 1u);
        EXPECT_EQ(log.LastAction(), "Third"_intern);
        EXPECT_EQ(log.LastValue(), "0"_intern);

        EXPECT_TRUE(_canvas->GetLayout().VisibleRect(*Row(0).children[0]).IsEmpty()) << "the first column is scrolled out";
    }

    TEST_F(UITableInputTest, ScrollToItemBringsARowUp) {
        Table().ScrollTo(100.0f);
        Table().ScrollToItem(40);
        Frame();

        EXPECT_FLOAT_EQ(Body().GetOffset(), 40.0f * kRow);
        EXPECT_FLOAT_EQ(Table().GetOffset(), 100.0f);
        EXPECT_EQ(Body().GetFirstShown(), 40u);
        EXPECT_FLOAT_EQ(Row(0).rect.y, kHeader);
        ExpectHeaderOverTheColumns();

        Table().ScrollToItem(kRows - 1);
        EXPECT_FLOAT_EQ(Body().GetOffset(), kMaxDown);
    }

    namespace {

        constexpr const char* kScreenSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Hud" layer="10"><components>
      <component type="UICanvasComponent" space="Screen" scaleMode="ScaleWithScreen" referenceWidth="800" referenceHeight="600" minScale="1">
        <elements>
          <element type="UITable" name="Scores" bind="tableRows" anchor="Stretch" spacing="4">
            <children>
              <element type="UIElement" name="Header" height="64" spacing="4">
                <children>
                  <element type="UIElement" name="name" flex="1" minWidth="160"><components><component type="UIInputClicker" action="SortName"/></components></element>
                  <element type="UIElement" name="score" width="30%" minWidth="120"/>
                  <element type="UIElement" name="buy" width="140"/>
                </children>
              </element>
              <element type="UIElement" name="Row" height="64">
                <components><component type="UIInputClicker" action="PickRow" value="$index"/></components>
                <children>
                  <element type="UIElement" name="Name"><components><component type="UITextComponent" text="{.name}"/></components></element>
                  <element type="UIElement" name="Score"/>
                  <element type="UIElement" name="Buy"><components><component type="UIInputClicker" action="Buy" value="$index"/></components></element>
                </children>
              </element>
            </children>
          </element>
        </elements>
      </component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    TEST_F(UITableInputTest, ATableScreenPassesTheSizeMatrix) {
        ASSERT_NO_FATAL_FAILURE(LoadScene(kScreenSceneXml));
        ASSERT_TRUE(_canvas);
        Frame();
        ASSERT_GT(Require(Get<UITable>("Scores").GetShownChildren()[1]->AsListView()).GetShownChildren().size(), 0u);

        const auto failures = ValidateOnMatrix(_canvas->GetLayout());
        EXPECT_TRUE(failures.empty()) << DescribeMatrixFailures(failures).c_str();
    }

}  // namespace BECore::Tests
