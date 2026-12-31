#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Demo/Documents/DemoMap.h>
#include <gtest/gtest.h>

#if BE_WITH_EDITOR
#include <BECore/Control/ControlJobs.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/RecordingRenderer.h>
#include <Demo/Documents/DemoMapDocument.h>
#include <Demo/Documents/DemoMapPanelModel.h>
#include <Events/RenderEvents.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/IAppDocumentTool.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#endif

namespace BECore::Demo::Tests {

    namespace {

        Path DemoFolder() {
            return Path(BagiContentRoots::kEngine) / "tools" / "demo";
        }

    }  // namespace

    TEST(DemoMapTest, AMapIsWrittenAsTheRowsItWasReadFrom) {
        const std::expected<DemoMap, String> map = ParseDemoMap("#.~\r\n...\r\n");

        ASSERT_TRUE(map) << map.error().c_str();
        EXPECT_EQ(map->width, 3u);
        EXPECT_EQ(map->GetHeight(), 2u);
        EXPECT_EQ(FormatDemoMap(*map), "#.~\n...\n");
    }

    TEST(DemoMapTest, ATextThatIsNoMapIsRefused) {
        const String wide(DemoMap::kMaxSide + 1, '.');
        for (const StringView text : {StringView(""), StringView("..\n.\n"), StringView("..\n\n..\n"), StringView(".x\n"), StringView(wide)}) {
            EXPECT_FALSE(ParseDemoMap(text)) << String(text).c_str();
        }
    }

    TEST(DemoMapTest, TheShippedMapsOpen) {
        FileSystem files;
        ASSERT_TRUE(files.Mount(MountPoints::assets, DemoFolder() / "assets"));

        const Vector<String> names = ListDemoMaps(files);

        ASSERT_FALSE(names.empty());
        for (const String& name : names) {
            const std::expected<DemoMap, String> map = LoadDemoMap(files, name);
            EXPECT_TRUE(map) << map.error().c_str();
        }
    }

    TEST(DemoMapTest, ANameThatCouldLeaveTheFolderIsNone) {
        for (const StringView name : {StringView(""), StringView(".."), StringView("../pond"), StringView("a/b"), StringView("Pond")}) {
            EXPECT_FALSE(IsDemoMapName(name)) << String(name).c_str();
        }
        EXPECT_TRUE(IsDemoMapName("pond_2"));
    }

    TEST(DemoMapTest, TheGridLiesInsideTheTargetAndAPointNamesItsTile) {
        const std::expected<DemoMap, String> map = ParseDemoMap("....\n....\n");
        ASSERT_TRUE(map) << map.error().c_str();
        constexpr Vec2 target{400.0f, 800.0f};

        const DemoMapFit fit = FitDemoMap(*map, target);

        ASSERT_GT(fit.tileSize, 0.0f);
        EXPECT_GT(fit.origin.x, 0.0f);
        EXPECT_GT(fit.origin.y, 0.0f);
        EXPECT_FLOAT_EQ(fit.origin.x * 2.0f + fit.tileSize * 4.0f, target.x) << "centred";
        EXPECT_FLOAT_EQ(fit.origin.y * 2.0f + fit.tileSize * 2.0f, target.y) << "centred";
        EXPECT_EQ(FindDemoTile(*map, fit.ToTiles(fit.origin + Vec2{1.5f, 1.5f} * fit.tileSize)), Optional<size_t>(5));
        EXPECT_FALSE(FindDemoTile(*map, fit.ToTiles(fit.origin - Vec2{1.0f, 1.0f})));
        EXPECT_FALSE(FindDemoTile(*map, fit.ToTiles(fit.origin + Vec2{4.5f, 0.5f} * fit.tileSize)));
        EXPECT_FALSE(FindDemoTile(*map, FitDemoMap(*map, {}).ToTiles({}))) << "no target, no tile";
    }

#if BE_WITH_EDITOR

    namespace {

        constexpr StringView kSmall = "..\n..\n";
        constexpr StringView kSmallWater = "~~\n~~\n";
        constexpr StringView kStrip = "....\n";
        constexpr StringView kField = ".....\n.....\n.....\n";
        constexpr Vec2 kTarget{640.0f, 480.0f};

        class DemoMapDocumentTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                BECore::Tests::EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _maps = _folder / "assets" / "maps";
                BECore::Tests::MakeDirectory(_maps);
                BECore::Tests::WriteFile(_maps / "small.txt", String(kSmall));
                BECore::Tests::WriteFile(_maps / "strip.txt", String(kStrip));
                BECore::Tests::WriteFile(_maps / "field.txt", String(kField));
                ASSERT_TRUE(_files.Mount(MountPoints::assets, _folder / "assets"));
                IntrusivePtr<DemoMapDocument> document = New<DemoMapDocument>(_files);
                _document = document.Get();
                ASSERT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
            }

            void TearDown() override {
                AppDocuments::DestroyInstance();
                BECore::Tests::RemoveDirectory(_folder);
            }

            /// The command as a button or an agent runs it
            static AppDocumentResult Run(StringView id, StringView argument = {}) {
                AppDocuments& documents = AppDocuments::GetInstance();
                AppDocumentCommandEntry* const command = documents.FindCommand(id);
                return command != nullptr ? documents.Run(*command, argument) : std::unexpected(String("no such command"));
            }

            /// What `editor_command` follows as the job of `demomap.scatter`
            static IControlJobKind& Scatter() {
                return *AppDocuments::GetInstance().FindCommand("demomap.scatter")->job;
            }

            static void Frame() {
                RenderEvents::NewFrameEvent::Emit();
            }

            static ControlJobReading Read(IControlJobKind& operation) {
                ControlJobReading reading;
                operation.Read(reading);
                return reading;
            }

            String Rows() const {
                return FormatDemoMap(_document->GetMap());
            }

            /// The pointer over the middle of a tile of the first row, as the Viewport tells the tool
            void Point(AppDocumentPointerPhase phase, int column, AppDocumentPointerButton button = AppDocumentPointerButton::Left) {
                const DemoMapFit fit = FitDemoMap(_document->GetMap(), kTarget);
                AppDocumentPointerEvent event;
                event.phase = phase;
                event.button = button;
                event.targetSize = kTarget;
                event.target = fit.origin + Vec2{static_cast<float>(column) + 0.5f, 0.5f} * fit.tileSize;
                _document->GetViewportTool()->OnPointer(event);
            }

            Path _folder = BECore::Tests::TestTempDirectory("demo_map");
            Path _maps;
            FileSystem _files;
            DemoMapDocument* _document = nullptr;
        };

    }  // namespace

    TEST_F(DemoMapDocumentTest, ASavedMapOpensAsItWasLeft) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestNew(*_document, "island"));
        EXPECT_TRUE(_document->IsDirty()) << "no file holds a new map";
        ASSERT_TRUE(Run("demomap.brush", "water"));
        ASSERT_TRUE(Run("demomap.fill"));
        const String painted = Rows();

        ASSERT_TRUE(documents.Save());

        EXPECT_FALSE(_document->IsDirty());
        EXPECT_EQ(BECore::Tests::ReadFile(_maps / "island.txt"), painted);
        ASSERT_TRUE(documents.RequestClose());
        ASSERT_TRUE(documents.RequestOpen(*_document, "island"));
        EXPECT_EQ(Rows(), painted);
        EXPECT_FALSE(_document->IsDirty());
    }

    TEST_F(DemoMapDocumentTest, UndoAndRedoStepAFillAndNotTheBrush) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "small"));
        ASSERT_TRUE(Run("demomap.brush", "water"));
        ASSERT_TRUE(Run("demomap.fill"));
        ASSERT_TRUE(Run("demomap.fill"));
        ASSERT_EQ(_document->GetHistory().GetStepCount(), 1u) << "a fill that changes nothing is no step";

        EXPECT_EQ(documents.Step(false), EditResult::Applied);
        EXPECT_EQ(Rows(), kSmall);
        EXPECT_FALSE(_document->IsDirty());

        EXPECT_EQ(documents.Step(true), EditResult::Applied);
        EXPECT_EQ(Rows(), kSmallWater);
    }

    TEST_F(DemoMapDocumentTest, AMapThatCannotBeMadeOrOpenedChangesNothing) {
        BECore::Tests::WriteFile(_maps / "broken.txt", String("..\n.\n"));
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "small"));

        EXPECT_FALSE(documents.RequestOpen(*_document, "broken"));
        EXPECT_FALSE(documents.RequestOpen(*_document, "missing"));
        EXPECT_FALSE(documents.RequestNew(*_document, "small")) << "a new map never takes the file of another";
        EXPECT_FALSE(Run("demomap.brush", "lava"));

        EXPECT_EQ(_document->GetDocumentName(), "small");
        EXPECT_EQ(Rows(), kSmall);
    }

    TEST_F(DemoMapDocumentTest, AStrokeIsOneStepWithEveryTileItCrossed) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "strip"));

        Point(AppDocumentPointerPhase::Press, 0);
        Point(AppDocumentPointerPhase::Drag, 3);
        EXPECT_EQ(Rows(), "####\n") << "the map follows the stroke";
        Point(AppDocumentPointerPhase::Release, 3);

        ASSERT_EQ(_document->GetHistory().GetStepCount(), 1u);
        EXPECT_EQ(documents.Step(false), EditResult::Applied);
        EXPECT_EQ(Rows(), kStrip);
    }

    TEST_F(DemoMapDocumentTest, TheRightButtonErases) {
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*_document, "strip"));
        ASSERT_TRUE(Run("demomap.fill"));

        Point(AppDocumentPointerPhase::Press, 1, AppDocumentPointerButton::Right);
        Point(AppDocumentPointerPhase::Release, 1, AppDocumentPointerButton::Right);

        EXPECT_EQ(Rows(), "#.##\n");
    }

    TEST_F(DemoMapDocumentTest, AStrokeThatIsCancelledOrReplacedLeavesNoStepAndNoRedo) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "strip"));
        Point(AppDocumentPointerPhase::Press, 0);
        Point(AppDocumentPointerPhase::Cancel, 0);
        // What still arrives of a press that is over
        Point(AppDocumentPointerPhase::Drag, 2);
        Point(AppDocumentPointerPhase::Release, 2);

        EXPECT_EQ(Rows(), kStrip);
        EXPECT_EQ(_document->GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(_document->GetHistory().CanRedo());
        EXPECT_FALSE(_document->IsDirty());

        Point(AppDocumentPointerPhase::Press, 0);
        ASSERT_TRUE(documents.RequestClose());
        ASSERT_TRUE(documents.AnswerDiscard()) << "a stroke that is still held is an unsaved change";
        ASSERT_TRUE(documents.RequestOpen(*_document, "small"));
        Point(AppDocumentPointerPhase::Release, 1);

        EXPECT_EQ(Rows(), kSmall);
        EXPECT_EQ(_document->GetHistory().GetStepCount(), 0u);
    }

    TEST_F(DemoMapDocumentTest, ASaveInTheMiddleOfAStrokeWritesWhatItPainted) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "strip"));
        Point(AppDocumentPointerPhase::Press, 0);

        ASSERT_TRUE(documents.Save());
        Point(AppDocumentPointerPhase::Drag, 3);

        EXPECT_EQ(BECore::Tests::ReadFile(_maps / "strip.txt"), "#...\n");
        EXPECT_EQ(Rows(), "#...\n") << "the save ended the stroke";
        EXPECT_FALSE(_document->IsDirty());
    }

    TEST_F(DemoMapDocumentTest, AnUndoInTheMiddleOfAStrokeTakesBackTheStrokeAlone) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "strip"));
        Point(AppDocumentPointerPhase::Press, 0);
        Point(AppDocumentPointerPhase::Release, 0);
        Point(AppDocumentPointerPhase::Press, 2);

        EXPECT_EQ(documents.Step(false), EditResult::Applied);

        EXPECT_EQ(Rows(), "#...\n");
    }

    TEST_F(DemoMapDocumentTest, AScatterWorksARowAFrameAndPaintsAsOneStepAtTheEnd) {
        AppDocuments& documents = AppDocuments::GetInstance();
        ASSERT_TRUE(documents.RequestOpen(*_document, "field"));
        IControlJobKind& scatter = Scatter();

        ASSERT_TRUE(Run("demomap.scatter"));
        const uint64_t operation = scatter.GetOperation();
        Frame();
        Frame();

        ASSERT_TRUE(scatter.IsRunning());
        EXPECT_FLOAT_EQ(Read(scatter).fraction.value_or(0.0f), 2.0f / 3.0f);
        EXPECT_EQ(Rows(), kField) << "the map waits for the last row";
        EXPECT_FALSE(Run("demomap.scatter")) << "one at a time";
        EXPECT_EQ(scatter.GetOperation(), operation);

        Frame();

        EXPECT_FALSE(scatter.IsRunning());
        EXPECT_EQ(Read(scatter).state, ControlJobState::Succeeded);
        EXPECT_EQ(Rows(), "#....\n...#.\n.#...\n");
        ASSERT_EQ(_document->GetHistory().GetStepCount(), 1u);
        EXPECT_EQ(documents.Step(false), EditResult::Applied);
        EXPECT_EQ(Rows(), kField);
    }

    TEST_F(DemoMapDocumentTest, AScatterThatIsCancelledOrWhoseMapIsReplacedChangesNothing) {
        AppDocuments& documents = AppDocuments::GetInstance();
        IControlJobKind& scatter = Scatter();
        const auto cancel = [&scatter] { scatter.Cancel(); };
        const auto close = [&documents] { ASSERT_TRUE(documents.RequestClose()); };
        const auto make = [this, &documents] { ASSERT_TRUE(documents.RequestNew(*_document, "island")); };
        const auto open = [this, &documents] { ASSERT_TRUE(documents.RequestOpen(*_document, "strip")); };
        const FunctionRef<void()> ends[] = {cancel, close, make, open};

        for (const FunctionRef<void()>& end : ends) {
            ASSERT_TRUE(documents.RequestOpen(*_document, "field"));
            ASSERT_TRUE(Run("demomap.scatter"));
            Frame();

            end();
            const String left = Rows();
            Frame();
            Frame();
            Frame();

            EXPECT_EQ(Read(scatter).state, ControlJobState::Cancelled);
            EXPECT_EQ(Rows(), left) << "nothing paints after the end";
            EXPECT_EQ(left.find('#'), String::npos) << "nothing was painted";
            EXPECT_EQ(_document->GetHistory().GetStepCount(), 0u);
            if (documents.GetActive() != nullptr) {
                ASSERT_TRUE(documents.RequestClose());
                if (documents.HasQuestion()) {
                    ASSERT_TRUE(documents.AnswerDiscard());
                }
            }
        }
    }

    TEST_F(DemoMapDocumentTest, TheToolDrawsARectPerTileInsideTheGrid) {
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*_document, "small"));
        const IntrusivePtr<BECore::Tests::RecordingRenderer> renderer = New<BECore::Tests::RecordingRenderer>();
        renderer->width = kTarget.x;
        renderer->height = kTarget.y;

        _document->GetViewportTool()->Draw(*renderer, nullptr);

        const DemoMapFit fit = FitDemoMap(_document->GetMap(), kTarget);
        ASSERT_EQ(renderer->calls.size(), _document->GetMap().tiles.size());
        for (const auto& call : renderer->calls) {
            EXPECT_GE(call.rect.x, fit.origin.x);
            EXPECT_LE(call.rect.x + call.rect.w, fit.origin.x + fit.tileSize * 2.0f);
        }
    }

    TEST_F(DemoMapDocumentTest, ThePanelShowsTheOpenMap) {
        AppDocuments& documents = AppDocuments::GetInstance();
        const IntrusivePtr<DemoMapPanelModel> model = New<DemoMapPanelModel>();
        ASSERT_TRUE(documents.RequestOpen(*_document, "small"));
        model->Update();
        ASSERT_TRUE(model->GetView().open);
        EXPECT_EQ(model->GetView().rows, "..\n..");

        ASSERT_TRUE(Run("demomap.fill"));
        model->Update();
        EXPECT_EQ(model->GetView().rows, "##\n##");
        EXPECT_NE(model->GetView().title, "small") << "the title marks unsaved changes";

        ASSERT_TRUE(documents.RequestClose());
        ASSERT_TRUE(documents.AnswerDiscard());
        model->Update();
        EXPECT_FALSE(model->GetView().open);
        EXPECT_TRUE(model->GetView().rows.empty());
    }

    TEST_F(DemoMapDocumentTest, TheShippedPanelLoadsWithItsCommands) {
        const auto isKnownCommand = [](StringView name) { return FindEditorCommand(name) != nullptr || AppDocuments::GetInstance().FindCommand(name) != nullptr; };
        const FunctionRef<bool(StringView)> knownCommand(isKnownCommand);
        const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
        PanelValidationContext context;
        context.isKnownCommand = knownCommand;
        context.isKnownModel = knownModel;
        ASSERT_FALSE(_document->GetPanelAssets().empty());

        for (const StringView name : _document->GetPanelAssets()) {
            const Path file = DemoFolder() / "config" / "panels" / Format("{}.xml", name);
            const PanelLoadResult loaded = LoadPanelAsset(BECore::Tests::ReadFile(file), context);

            ASSERT_TRUE(loaded.asset) << file.CStr();
            for (const PanelIssue& issue : loaded.issues) {
                ADD_FAILURE() << file.CStr() << ": " << issue.where.c_str() << ": " << issue.message.c_str();
            }
        }
    }

#endif  // BE_WITH_EDITOR

}  // namespace BECore::Demo::Tests
