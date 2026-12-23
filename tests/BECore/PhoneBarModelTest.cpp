#include <BECore/EditorLayoutHostProbe.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/PhoneBarModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class FakePanel : public IEditorPanel {
        public:
            explicit FakePanel(bool open) : isOpen(open) {}

            [[nodiscard]] bool IsOpen() const override {
                return isOpen;
            }

            void SetOpen(bool open) override {
                isOpen = open;
            }

            bool isOpen;
        };

        constexpr auto kViewport = "Viewport"_intern;
        constexpr auto kConsole = "Console"_intern;
        constexpr auto kGenerate = "Generate"_intern;
        constexpr auto kGameOwn = "GameOwnPanel"_intern;

        StringView Id(const String& text) {
            return StringView(text.data(), text.size());
        }

    }  // namespace

    /// The Phone bar's model over a fake host and a few panels in the registry, with no ImGui
    class PhoneBarModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("PhoneBarModel");
            MakeEmptyDirectory(_directory);
            _host.emplace(_directory);
            _handle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            _viewportHandle = EditorPanelRegistry::GetInstance().Register(kViewport, _viewport);
            _consoleHandle = EditorPanelRegistry::GetInstance().Register(kConsole, _console);
            _generateHandle = EditorPanelRegistry::GetInstance().Register(kGenerate, _generate);
            _gameHandle = EditorPanelRegistry::GetInstance().Register(kGameOwn, _game);
            _model = New<PhoneBarModel>();
        }

        void TearDown() override {
            _model.Reset();
            _gameHandle.Reset();
            _generateHandle.Reset();
            _consoleHandle.Reset();
            _viewportHandle.Reset();
            _handle.Reset();
            _host.reset();
            RemoveDirectory(_directory);
        }

        const PhonePagesView& Updated() {
            _model->Update();
            return _model->GetView();
        }

        Path _directory;
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _handle;
        FakePanel _viewport{true};
        FakePanel _console{false};
        FakePanel _generate{false};
        FakePanel _game{false};
        EditorPanelHandle _viewportHandle;
        EditorPanelHandle _consoleHandle;
        EditorPanelHandle _generateHandle;
        EditorPanelHandle _gameHandle;
        IntrusivePtr<PhoneBarModel> _model;
    };

    TEST_F(PhoneBarModelTest, TheListHasTheOpenAndTheClosedPanelsButNeverAHiddenOne) {
        const PhonePagesView& view = Updated();
        ASSERT_EQ(view.pages.size(), 3u);
        EXPECT_EQ(Id(view.pages[0].id), "Viewport");
        EXPECT_EQ(Id(view.pages[1].id), "Console");
        EXPECT_EQ(Id(view.pages[2].id), "GameOwnPanel") << "a panel the table lacks comes after the table's";
    }

    TEST_F(PhoneBarModelTest, AnUpdateOfAnUnchangedEditorAllocatesNothing) {
        _model->Update();
        ExpectNoAllocations([&] { _model->Update(); });
    }

    TEST_F(PhoneBarModelTest, APanelThatAppearsIsListedAndItsLongNameCostsNoAllocationInASettledFrame) {
        _model->Update();
        // Longer than a String holds in place, so a row made again would allocate
        FakePanel added{false};
        const EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register("AGamePanelWithAVeryLongNameOfItsOwn"_intern, added);
        ASSERT_EQ(Updated().pages.size(), 4u);
        EXPECT_EQ(Id(Updated().pages[3].id), "AGamePanelWithAVeryLongNameOfItsOwn");

        ExpectNoAllocations([&] { _model->Update(); });
    }

    TEST_F(PhoneBarModelTest, TheViewFollowsTheCurrentPageOfTheLayoutModel) {
        _host->phonePages.SetOpenPanels(Array<PoolString, 2>{kViewport, kConsole});
        EXPECT_TRUE(Updated().pages[0].current);
        EXPECT_EQ(Id(Updated().title), "Viewport");

        _host->phonePages.Open(kConsole);
        EXPECT_FALSE(Updated().pages[0].current);
        EXPECT_TRUE(Updated().pages[1].current);
        EXPECT_EQ(Id(Updated().title), "Console");
    }

    TEST_F(PhoneBarModelTest, OpeningAClosedPanelOpensItAndMakesItTheCurrentPage) {
        EXPECT_TRUE(_model->RunCommand(EditorCommandIds::kPhoneOpen.View(), "Console"));
        EXPECT_TRUE(_console.isOpen);
        EXPECT_EQ(_host->phonePages.GetCurrent(), kConsole);
    }

    TEST_F(PhoneBarModelTest, AHiddenOrUnknownPanelIsRefusedAndNothingOpens) {
        EXPECT_TRUE(_model->RunCommand(EditorCommandIds::kPhoneOpen.View(), "Generate"));
        EXPECT_TRUE(_model->RunCommand(EditorCommandIds::kPhoneOpen.View(), "NoSuchPanel"));
        EXPECT_FALSE(_generate.isOpen);
        EXPECT_EQ(_host->phonePages.GetCurrent(), kViewport);
    }

    TEST_F(PhoneBarModelTest, ACommandOfAnotherModelIsNotHandled) {
        EXPECT_FALSE(_model->RunCommand(EditorCommandIds::kPlayPlay.View(), ""));
    }

    TEST_F(PhoneBarModelTest, WithNoHostTheListIsEmptyAndTheCommandDoesNothing) {
        _handle.Reset();
        EXPECT_TRUE(Updated().pages.empty());
        EXPECT_TRUE(_model->RunCommand(EditorCommandIds::kPhoneOpen.View(), "Console"));
        EXPECT_FALSE(_console.isOpen);
    }

}  // namespace BECore::Tests
