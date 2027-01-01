// The Sheet panel: its model over the sheets of a project, and the shipped SheetPanel.xml in an ImGui context with no backend.

#include <BECore/RefCounted/New.h>
#include <BECore/SheetPanelTestModel.h>
#include <BECore/UI/UIVars.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <Common/AllocCheck.h>
#include <Common/ConfigReloadSupport.h>
#include <Common/ImGuiHarness.h>
#include <Common/TestText.h>
#include <Events/SubscriptionHolder.h>
#include <Generated/SheetPanelTestModel.gen.hpp>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SheetPanel/SheetPanelSlots.h>
#include <gtest/gtest.h>
#include <imgui.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPress = R"(<Sheet>
  <inputs><input name="force" value="6" unit="kN" title="Force" max="5"/><input name="arm" value="2" unit="mm"/></inputs>
  <formulas><formula name="torque" unit="N*m" expr="force * arm" max="20"/></formulas>
</Sheet>)";
        constexpr StringView kBad = R"(<Sheet>
  <inputs><input name="a" value="1"/></inputs>
  <formulas><formula name="b" expr="a + missing"/></formulas>
</Sheet>)";
        constexpr StringView kTemplate = "force {{Press.force}}\n";

        /// Records the arguments of one command
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            Vector<String> selected;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                if (event.commandId == EditorCommandIds::kConfigEditorSelect) {
                    selected.push_back(event.argument);
                }
            }
        };

        class SheetPanelFixture : public ConfigReloadFixture {
        protected:
            const char* TempPrefix() const override {
                return "sheet_panel";
            }

            void WriteConfigFiles() override {
                WriteFile(_dir / "Press.xml", kPress);
            }

            void SetUp() override {
                ConfigReloadFixture::SetUp();
                _sheets.Initialize();
                MakeDirectory(_dir / "root" / "assets" / "reports" / "out");
                WriteFile(_dir / "root" / "assets" / "reports" / "press.md", kTemplate);
                WriteFile(_dir / "root" / "assets" / "reports" / "out" / "old.md", "");
                _files.AddContentRoot(_dir / "root");
                _files.Initialize();
            }

            Path Report(StringView path) const {
                return _dir / "root" / "assets" / "reports" / path;
            }

            UIVars _variables;
            SheetLibrary _sheets{_manager, &_variables};
            FileSystem _files;
        };

        class SheetPanelModelTest : public SheetPanelFixture {
        protected:
            void SetUp() override {
                SheetPanelFixture::SetUp();
                _model = New<SheetPanelModel>();
                _model->SetSources(_sheets, _files);
                _model->SetCopier([this](StringView text) {
                    _copied = String(text);
                    return true;
                });
                _model->OnOpenChanged(true);
                _model->Update();
            }

            const SheetPanelView& View() const {
                return _model->GetView();
            }

            void Run(PoolString command, StringView argument = {}) {
                EXPECT_TRUE(_model->RunCommand(command.ToStringView(), argument));
            }

            /// Saves the sheet @p name as @p text and lets the library and the model see it
            void Save(StringView name, StringView text) {
                const Path file = _dir / Format("{}.xml", name);
                WriteFile(file, text);
                PostAndSettle(file);
                _model->Update();
            }

            IntrusivePtr<SheetPanelModel> _model;
            String _copied;
        };

    }  // namespace

    TEST_F(SheetPanelModelTest, TheRowsOfTheChosenSheetSayTheirValuesAndLimits) {
        ASSERT_EQ(View().sheets.size(), 1u);
        EXPECT_EQ(View().sheets[0].state, "1 limit broken");
        EXPECT_TRUE(View().sheets[0].selected);
        ASSERT_EQ(View().rows.size(), 3u);
        EXPECT_EQ(View().rows[0].title, "Force");
        EXPECT_EQ(View().rows[0].value, "6 kN");
        EXPECT_EQ(View().rows[0].limit, "max 5 kN broken, margin -1");
        EXPECT_EQ(View().rows[0].limitStyle, PanelTextStyle::Error);
        EXPECT_EQ(View().rows[2].title, "torque");
        EXPECT_EQ(View().rows[2].value, "12 N*m");
        EXPECT_EQ(View().rows[2].limit, "max 20 N*m, margin 8");
        ASSERT_EQ(View().templates.size(), 1u);
        EXPECT_EQ(View().templates[0].path, "assets/reports/press.md");
    }

    TEST_F(SheetPanelModelTest, ASavedFileIsSeenAndAnErrorStandsAtItsRow) {
        StartOnFake();
        Save("Press", R"(<Sheet><inputs><input name="force" value="4" unit="kN"/></inputs></Sheet>)");
        ASSERT_EQ(View().rows.size(), 1u);
        EXPECT_EQ(View().rows[0].value, "4 kN");
        EXPECT_EQ(View().sheets[0].state, "ok");

        Save("Press", kBad);
        EXPECT_EQ(View().sheets[0].state, "errors");
        EXPECT_FALSE(View().canExport);
        ASSERT_EQ(View().rows.size(), 2u);
        EXPECT_TRUE(View().rows[0].error.empty());
        EXPECT_TRUE(Contains(View().rows[1].error, "missing")) << View().rows[1].error.c_str();
        EXPECT_TRUE(View().rows[1].value.empty());

        Run(EditorCommandIds::kSheetExportLatex);
        EXPECT_TRUE(Contains(View().refusal, "has no values")) << View().refusal.c_str();
        EXPECT_FALSE(PathExists(Report("Press.tex")));
    }

    TEST_F(SheetPanelModelTest, ExportCopyAndFillWriteWhatTheyAnswer) {
        Run(EditorCommandIds::kSheetCopyLatex);
        EXPECT_TRUE(Contains(_copied, "\\documentclass")) << _copied.c_str();

        Run(EditorCommandIds::kSheetExportLatex);
        EXPECT_EQ(View().answer, "Written assets/reports/Press.tex");
        EXPECT_TRUE(StringView(ReadFile(Report("Press.tex"))).starts_with(_copied));
        EXPECT_EQ(View().templates.size(), 1u) << "an export is no template";

        Run(EditorCommandIds::kSheetFill, "assets/reports/press.md");
        EXPECT_EQ(View().answer, "Written assets/reports/out/press.md");
        EXPECT_EQ(ReadFile(Report("out/press.md")), "force 6\n<!-- Written by sheet_export: the next export replaces this file -->\n");

        Run(EditorCommandIds::kSheetFill, "assets/reports/out/old.md");
        EXPECT_FALSE(View().refusal.empty());
        EXPECT_TRUE(View().answer.empty());
    }

    TEST_F(SheetPanelModelTest, TheExportLeavesATemplateNamedAfterItsSheetAsItIs) {
        constexpr StringView kOwn = "\\section{Press} {{Press.force}}\n";
        WriteFile(Report("Press.tex"), kOwn);
        _model->OnFocusGained();
        ASSERT_EQ(View().templates.size(), 2u) << "a person's file is a template whatever its name";

        Run(EditorCommandIds::kSheetExportLatex);
        EXPECT_TRUE(Contains(View().refusal, "no earlier export")) << View().refusal.c_str();
        EXPECT_TRUE(View().answer.empty());
        EXPECT_EQ(ReadFile(Report("Press.tex")), kOwn);
    }

    TEST_F(SheetPanelModelTest, EditAsksTheConfigEditorForTheChosenSheet) {
        const CommandRecorder recorder;
        Run(EditorCommandIds::kSheetEdit);
        EXPECT_EQ(recorder.selected, (Vector<String>{"Press"}));
    }

    TEST_F(SheetPanelModelTest, AFrameWithNothingNewAllocatesNothing) {
        ExpectNoAllocations([&] { _model->Update(); });
    }

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 900.0f};
        constexpr StringView kPanelConfigName = "SheetPanel";
        constexpr StringView kShippedModel = "model=\"SheetPanelModel\"";
        constexpr StringView kTestModel = "model=\"SheetPanelTestModel\"";

        /// The shipped asset hosted by a real `AssetPanelWidget`, which is what ties its buttons and bindings to the model
        class SheetPanelAssetTest : public SheetPanelFixture, public ImGuiHarness {
        protected:
            void WriteConfigFiles() override {
                SheetPanelFixture::WriteConfigFiles();
                String asset = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "SheetPanel.xml");
                const size_t at = asset.find(kShippedModel.data(), 0, kShippedModel.size());
                ASSERT_NE(at, String::npos);
                asset.replace(at, kShippedModel.size(), kTestModel.data(), kTestModel.size());
                WriteFile(_dir / "SheetPanel.xml", asset);
            }

            void SetUp() override {
                SheetPanelFixture::SetUp();
                SheetPanelTestModel::sheets = &_sheets;
                SheetPanelTestModel::files = &_files;
                StartImGui({.displaySize = kDisplaySize});

                _widget = New<AssetPanelWidget>();
                _widget->SetConfigManager(_manager);
                _widget->SetAsset(kPanelConfigName);
                const UniquePtr<IDeserializer> deserializer = _manager.CreateDeserializer(PoolString::Intern(kPanelConfigName));
                ASSERT_TRUE(deserializer);
                ASSERT_TRUE(_widget->Initialize(*deserializer));
                ASSERT_TRUE(_widget->GetHolder().Issues().empty());
                ASSERT_NE(SheetPanelTestModel::made, nullptr);
                EditorCommandEvent::Emit(EditorCommandIds::kViewSheet);
                Settle();
            }

            void TearDown() override {
                _widget.Reset();
                StopImGui();
                SheetPanelTestModel::sheets = nullptr;
                SheetPanelTestModel::files = nullptr;
                SheetPanelTestModel::made = nullptr;
                SheetPanelFixture::TearDown();
            }

            void OnDraw() override {
                _widget->Update();
            }

            IntrusivePtr<AssetPanelWidget> _widget;
        };

    }  // namespace

    TEST_F(SheetPanelAssetTest, ItShowsTheSheetAndItsButtonsWriteTheFiles) {
        ASSERT_NO_FATAL_FAILURE(Click("Export LaTeX"));
        EXPECT_TRUE(PathExists(Report("Press.tex")));
        ASSERT_NO_FATAL_FAILURE(Click("Fill"));
        EXPECT_TRUE(StringView(ReadFile(Report("out/press.md"))).starts_with("force 6\n"));

        ASSERT_NO_FATAL_FAILURE(Click("Values"));
        String shown;
        Frame(&shown);
        for (const char* const part : {"Press", "1 limit broken", "12 N*m", "max 20 N*m, margin 8", "press.md"}) {
            EXPECT_TRUE(Contains(shown, part)) << part << " in: " << shown.c_str();
        }
    }

    namespace {

        /// The equations' drawer over a model, in a window of its own
        class SheetPanelSlotsTest : public SheetPanelFixture, public ImGuiHarness {
        protected:
            void SetUp() override {
                SheetPanelFixture::SetUp();
                _model = New<SheetPanelModel>();
                _model->SetSources(_sheets, _files);
                _model->Update();
                _slots = MakeUnique<SheetPanelSlots>(*_model);
                StartImGui({.displaySize = kDisplaySize});
                Settle();
            }

            void TearDown() override {
                StopImGui();
                _slots.reset();
                _model.Reset();
                SheetPanelFixture::TearDown();
            }

            void OnDraw() override {
                _model->Update();
                ImGui::SetNextWindowSize(ImVec2(700.0f, 800.0f));
                if (ImGui::Begin("equations")) {
                    _slots->Draw();
                }
                ImGui::End();
            }

            /// Saves the sheet `Press` as @p text and draws it
            String Show(StringView text) {
                const Path file = _dir / "Press.xml";
                WriteFile(file, text);
                PostAndSettle(file);
                Settle();
                String shown;
                Frame(&shown);
                return shown;
            }

            IntrusivePtr<SheetPanelModel> _model;
            UniquePtr<SheetPanelSlots> _slots;
        };

    }  // namespace

    TEST_F(SheetPanelSlotsTest, TheRowsOfTheScrewSheetAreTypesetAndALongSheetSubmitsOnlyThoseInView) {
        StartOnFake();
        const String shown = Show(R"(<Sheet>
  <inputs>
    <input name="force" symbol="F" value="1" unit="kN" title="Force on the screw"/>
    <input name="d" value="10.5" unit="mm"/>
  </inputs>
  <formulas><formula name="torque" symbol="M" unit="N*m" expr="force * d / 2" max="11" title="Torque on the screw"/></formulas>
</Sheet>)");
        EXPECT_EQ(_slots->GetDrawnRows(), 3u);
        EXPECT_GT(_slots->GetDrawnTexts(), 10u);
        EXPECT_EQ(_slots->GetDrawnErrors(), 0u);
        EXPECT_TRUE(Contains(shown, "Torque on the screw")) << shown.c_str();

        String many = "<Sheet><inputs>";
        constexpr int kRows = 100;
        for (int i = 0; i < kRows; ++i) {
            many += Format("<input name=\"a{}\" value=\"1\"/>", i);
        }
        many += "</inputs></Sheet>";
        static_cast<void>(Show(many));
        EXPECT_GT(_slots->GetDrawnRows(), 0u);
        EXPECT_LT(_slots->GetDrawnRows(), static_cast<size_t>(kRows));
    }

    TEST_F(SheetPanelSlotsTest, ABrokenSheetDrawsItsErrorsUnderTheirRow) {
        StartOnFake();
        const String shown = Show(kBad);
        EXPECT_EQ(_slots->GetDrawnRows(), 2u);
        EXPECT_EQ(_slots->GetDrawnErrors(), 1u);
        EXPECT_TRUE(Contains(shown, "missing")) << shown.c_str();
    }

    TEST_F(SheetPanelSlotsTest, AFrameWithNothingNewAllocatesNothing) {
        Settle();
        ExpectNoAllocations([&] { Frame(); });
    }

}  // namespace BECore::Tests
