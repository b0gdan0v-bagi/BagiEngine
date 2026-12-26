#include <BECore/Logger/LogEvent.h>
#include <BECore/UI/UICanvasLayout.h>
#include <BECore/UI/UIDrawList.h>
#include <BECore/UI/UITable.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/LogRecorder.h>
#include <Common/Require.h>
#include <Common/UICanvasRoundTrip.h>
#include <Common/UITestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr float kTableX = 10.0f;
        constexpr float kTableY = 20.0f;
        constexpr float kTableWidth = 400.0f;
        constexpr float kTableHeight = 300.0f;
        constexpr float kHeader = 40.0f;
        constexpr float kRow = 50.0f;
        constexpr float kRowGap = 5.0f;
        constexpr float kColumnGap = 2.0f;
        constexpr float kRowPitch = kRow + kRowGap;
        constexpr float kBodyY = kTableY + kHeader + kRowGap;
        constexpr float kBodyHeight = kTableHeight - kHeader - kRowGap;

        /// Writes the index of the row into the text of its first cell
        class RowSource : public UIListSource {
        public:
            uint32_t count = 0;

            [[nodiscard]] uint32_t GetCount() const override {
                return count;
            }
            [[nodiscard]] uint64_t GetVersion() const override {
                return 0;
            }
            void BindItem(uint32_t index, UIElement& item) override {
                if (!item.children.empty()) {
                    if (auto* text = item.children.front()->GetComponent<UITextComponent>()) {
                        text->text = Format("row {}", index);
                    }
                }
            }
        };

        UILayoutContext Output(float width, float height) {
            UILayoutContext context;
            context.outputWidth = width;
            context.outputHeight = height;
            return context;
        }

        const UILayoutContext kOutput = Output(800.0f, 600.0f);

        /// A canvas at scale 1 with one table in it. A column is added with its header cell and the cell of the row template together
        struct TableScreen {
            UICanvasLayout canvas;
            IntrusivePtr<UITable> table = New<UITable>();
            IntrusivePtr<UIElement> header;
            IntrusivePtr<UIElement> row;
            IntrusivePtr<RowSource> source = New<RowSource>();

            explicit TableScreen(uint32_t rows) {
                canvas.params.scaleMode = CanvasScaleMode::ConstantPixelSize;
                table->name = "Scores"_intern;
                table->style.rect.x = UILength::Px(kTableX);
                table->style.rect.y = UILength::Px(kTableY);
                table->style.rect.width = UILength::Px(kTableWidth);
                table->style.rect.height = UILength::Px(kTableHeight);
                table->style.stack.spacing = kRowGap;
                canvas.root->children.push_back(table);
                header = table->AddChild("Header"_intern);
                header->style.rect.height = UILength::Px(kHeader);
                header->style.stack.spacing = kColumnGap;
                row = table->AddChild("Row"_intern);
                row->style.rect.height = UILength::Px(kRow);
                source->count = rows;
                table->SetSource(source);
            }

            /// @return the header cell
            UIElement& AddColumn(PoolString name, UILength width = {}) {
                const IntrusivePtr<UIElement> cell = header->AddChild(name);
                cell->style.rect.width = width;
                const IntrusivePtr<UIElement> rowCell = row->AddChild(name);
                rowCell->AddComponent<UITextComponent>();
                return *cell;
            }

            void Lay(const UILayoutContext& context = kOutput) {
                canvas.Invalidate();
                canvas.Update(context);
            }

            [[nodiscard]] UIElement& Body() const {
                return *table->GetShownChildren()[1];
            }
            [[nodiscard]] size_t Rows() const {
                return Body().GetShownChildren().size();
            }
            [[nodiscard]] UIElement& Row(size_t k) const {
                return *Body().GetShownChildren()[k];
            }
            [[nodiscard]] UIElement& Cell(size_t k, size_t column) const {
                return *Row(k).children[column];
            }
            [[nodiscard]] UIElement& Head(size_t column) const {
                return *header->children[column];
            }
        };

        /// The header cell of a column and its cell in every shown row stand at @p x from the left of the table and are @p width wide
        void ExpectColumn(const TableScreen& screen, size_t column, float x, float width) {
            SCOPED_TRACE(column);
            ExpectRect(screen.Head(column).rect, kTableX + x, kTableY, width, kHeader);
            for (size_t k = 0; k < screen.Rows(); ++k) {
                ExpectRect(screen.Cell(k, column).rect, kTableX + x, kBodyY + static_cast<float>(k) * kRowPitch, width, kRow);
            }
        }

        bool IsFinite(const UIElement& element) {
            const Rect& rect = element.rect;
            bool finite = std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.w) && std::isfinite(rect.h);
            for (const auto& child : element.GetShownChildren()) {
                finite = finite && IsFinite(*child);
            }
            return finite;
        }

    }  // namespace

    class UITableTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
        void TearDown() override {
            CoreManager::GetUIVars().Clear();
        }
    };

    TEST_F(UITableTest, TheHeaderIsOnTopAndEveryCellStandsInItsColumn) {
        TableScreen screen(3);
        screen.AddColumn("name"_intern, UILength::Px(100.0f));
        screen.AddColumn("share"_intern, UILength::Percent(25.0f));
        screen.AddColumn("rest"_intern);
        screen.header->layout = UILayoutKind::Stack;  // the cells are placed by the table all the same
        screen.row->layout = UILayoutKind::Stack;
        screen.row->style.rect.width = UILength::Px(50.0f);
        screen.Lay();

        ASSERT_EQ(screen.Rows(), 3u);
        ExpectRect(screen.header->rect, kTableX, kTableY, kTableWidth, kHeader);
        ExpectRect(screen.Body().rect, kTableX, kBodyY, kTableWidth, kBodyHeight);
        ExpectRect(screen.Row(1).rect, kTableX, kBodyY + kRowPitch, kTableWidth, kRow);
        ExpectColumn(screen, 0, 0.0f, 100.0f);
        ExpectColumn(screen, 1, 100.0f + kColumnGap, 100.0f);
        ExpectColumn(screen, 2, 200.0f + 2.0f * kColumnGap, kTableWidth - 200.0f - 2.0f * kColumnGap);
        EXPECT_EQ(screen.row->rect, Rect{}) << "the row template is never on the screen";
        EXPECT_EQ(screen.row->children.front()->rect, Rect{});
    }

    TEST_F(UITableTest, LimitsAndTheLeastWidthHoldAndWiderColumnsMakeTheContentWider) {
        TableScreen screen(1);
        screen.AddColumn("capped"_intern).style.rect.maxWidth = UILength::Px(60.0f);
        screen.AddColumn("floored"_intern, UILength::Px(1.0f));
        UIElement& narrow = screen.AddColumn("narrow"_intern, UILength::Px(1.0f));
        narrow.style.rect.minWidth = UILength::Px(8.0f);
        screen.AddColumn("wide"_intern).style.rect.minWidth = UILength::Px(500.0f);
        screen.Lay();

        ExpectColumn(screen, 0, 0.0f, 60.0f);
        ExpectColumn(screen, 1, 60.0f + kColumnGap, UITable::kMinColumnWidth);
        ExpectColumn(screen, 2, 60.0f + UITable::kMinColumnWidth + 2.0f * kColumnGap, 8.0f);
        const float wideAt = 68.0f + UITable::kMinColumnWidth + 3.0f * kColumnGap;
        ExpectColumn(screen, 3, wideAt, 500.0f);
        EXPECT_FLOAT_EQ(screen.header->rect.w, wideAt + 500.0f);
        EXPECT_FLOAT_EQ(screen.Row(0).rect.w, wideAt + 500.0f);
        EXPECT_FLOAT_EQ(screen.table->GetContentExtent(), wideAt + 500.0f);
    }

    TEST_F(UITableTest, TheRowsAreAWindowOfALongList) {
        TableScreen screen(1000);
        screen.AddColumn("name"_intern);
        screen.Lay();

        ASSERT_EQ(screen.Rows(), static_cast<size_t>(std::ceil(kBodyHeight / kRowPitch)) + 1);
        UIListView& body = Require(screen.Body().AsListView());
        EXPECT_EQ(body.GetItemCount(), 1000u);
        EXPECT_FLOAT_EQ(body.GetContentExtent(), 1000.0f * kRowPitch - kRowGap);

        body.ScrollTo(100.0f * kRowPitch);
        EXPECT_EQ(body.GetFirstShown(), 100u);
        EXPECT_STREQ(ShownText(screen.Cell(0, 0)).c_str(), "row 100");
        ExpectColumn(screen, 0, 0.0f, kTableWidth);
    }

    TEST_F(UITableTest, TheCellsFollowAVariantThatHidesOrResizesAColumn) {
        TableScreen screen(2);
        screen.AddColumn("first"_intern, UILength::Px(100.0f));
        screen.AddColumn("second"_intern, UILength::Px(100.0f));
        screen.AddColumn("third"_intern);
        screen.row->children[0]->name = "a"_intern;  // the overrides are of the header cells alone
        screen.row->children[1]->name = "b"_intern;

        UIVariant narrow;
        narrow.when.maxWidth = 500.0f;
        UIElementOverride hide;
        hide.element = "first"_intern;
        hide.visible = false;
        UIElementOverride resize;
        resize.element = "second"_intern;
        resize.width = UILength::Px(150.0f);
        narrow.overrides = {hide, resize};
        screen.canvas.variants.push_back(narrow);

        screen.Lay();
        ExpectColumn(screen, 1, 100.0f + kColumnGap, 100.0f);
        UIDrawList drawList;
        drawList.Rebuild(*screen.canvas.root);
        const size_t all = drawList.Entries().size();

        screen.Lay(Output(480.0f, 600.0f));
        EXPECT_EQ(screen.Head(0).rect, Rect{});
        ExpectColumn(screen, 1, 0.0f, 150.0f);
        ExpectColumn(screen, 2, 150.0f + kColumnGap, kTableWidth - 150.0f - kColumnGap);
        for (size_t k = 0; k < screen.Rows(); ++k) {
            EXPECT_FALSE(screen.Cell(k, 0).active.visible) << k;
            EXPECT_EQ(screen.Cell(k, 0).rect, Rect{}) << k;
        }
        drawList.Rebuild(*screen.canvas.root);
        EXPECT_EQ(drawList.Entries().size(), all - 1 - screen.Rows()) << "the hidden column is not drawn, in the header or in a row";

        screen.Lay();
        EXPECT_TRUE(screen.Cell(0, 0).active.visible);
        ExpectColumn(screen, 0, 0.0f, 100.0f);
    }

    TEST_F(UITableTest, TheWidthByPlaceTellsTwoColumnsOfOneNameApart) {
        TableScreen screen(1);
        screen.AddColumn("twin"_intern, UILength::Px(100.0f));
        screen.AddColumn("twin"_intern, UILength::Px(60.0f));
        screen.Lay();

        EXPECT_FLOAT_EQ(screen.table->GetColumnWidthAt(0), 100.0f);
        EXPECT_FLOAT_EQ(screen.table->GetColumnWidthAt(1), 60.0f);
        EXPECT_FLOAT_EQ(screen.table->GetColumnWidthAt(2), 0.0f) << "past the end";
    }

    TEST_F(UITableTest, TheRowsComeFromVariablesAsThoseOfAListDo) {
        TableScreen screen(0);
        screen.AddColumn("name"_intern);
        screen.table->SetSource({});
        screen.table->bind = "scores"_intern;
        screen.row->children[0]->GetComponent<UITextComponent>()->text = "{.name}";
        screen.Lay();
        EXPECT_EQ(screen.Rows(), 0u);

        CoreManager::GetUIVars().Set("scores"_intern, "2");
        CoreManager::GetUIVars().Set("scores.1.name"_intern, "Bob");
        screen.Lay();

        ASSERT_EQ(screen.Rows(), 2u);
        EXPECT_STREQ(ShownText(screen.Cell(1, 0)).c_str(), "Bob");
    }

    TEST_F(UITableTest, HostileWidthsLeaveFiniteRects) {
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        TableScreen screen(3);
        screen.AddColumn("nan"_intern, UILength::Px(kNan));
        screen.AddColumn("huge"_intern, UILength::Px(1.0e38f));
        screen.AddColumn("percent"_intern, UILength::Percent(1.0e38f));
        screen.AddColumn("limited"_intern).style.rect.minWidth = UILength::Px(kNan);
        screen.header->style.stack.spacing = 1.0e38f;
        screen.table->style.stack.spacing = kNan;
        screen.Lay();

        EXPECT_TRUE(IsFinite(*screen.table));
    }

    TEST_F(UITableTest, ARowWithOtherCellsThanTheHeaderShowsWhatItCan) {
        TableScreen screen(2);
        screen.AddColumn("first"_intern, UILength::Px(100.0f));
        screen.AddColumn("second"_intern);
        screen.row->children.pop_back();  // no cell for the second column
        const IntrusivePtr<UIElement> extra = screen.row->AddChild("extra"_intern);
        const IntrusivePtr<UIElement> beyond = screen.row->AddChild("beyond"_intern);
        LogRecorder log;
        screen.Lay();
        screen.Lay();

        ASSERT_EQ(screen.Rows(), 2u);
        ExpectRect(screen.Cell(0, 1).rect, kTableX + 100.0f + kColumnGap, kBodyY, kTableWidth - 100.0f - kColumnGap, kRow);
        EXPECT_EQ(screen.Cell(0, 2).rect, Rect{});
        EXPECT_FALSE(screen.Cell(0, 2).active.visible);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"UITable"}), 1u);
    }

    TEST_F(UITableTest, ATableWithFewerThanTwoChildrenShowsWhatItHas) {
        TableScreen screen(5);
        screen.header->AddChild("alone"_intern);
        screen.table->children.pop_back();  // no row template
        LogRecorder log;
        screen.Lay();
        screen.Lay();

        ExpectRect(screen.Head(0).rect, kTableX, kTableY, kTableWidth, kHeader);
        EXPECT_EQ(screen.Rows(), 0u);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"UITable"}), 1u);

        screen.table->children.clear();
        screen.Lay();
        ASSERT_EQ(screen.table->GetShownChildren().size(), 1u);
        EXPECT_EQ(screen.table->GetShownChildren()[0]->GetShownChildren().size(), 0u);
    }

    TEST_F(UITableTest, AnEditorPicksTheAuthoredElementsOnly) {
        TableScreen screen(3);
        screen.AddColumn("name"_intern).color = kWhite;  // an editor picks what draws
        screen.Lay();

        EXPECT_EQ(screen.canvas.PickElement(kTableX + 5.0f, kTableY + 5.0f), &screen.Head(0));
        EXPECT_EQ(screen.canvas.PickElement(kTableX + 5.0f, kBodyY + 5.0f), screen.table.Get());
    }

    TEST_F(UITableTest, TheBodyAndItsRowsAreNotSaved) {
        TableScreen screen(3);
        screen.AddColumn("name"_intern);
        const String before = ElementToXml(*screen.table);
        screen.Lay();

        ASSERT_EQ(screen.Rows(), 3u);
        EXPECT_STREQ(ElementToXml(*screen.table).c_str(), before.c_str());
    }

}  // namespace BECore::Tests
