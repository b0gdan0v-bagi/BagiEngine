#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Demo/Documents/DemoMap.h>
#include <gtest/gtest.h>

#if BE_WITH_EDITOR
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Demo/Documents/DemoMapDocument.h>
#include <Demo/Documents/DemoMapPanelModel.h>
#include <Widgets/AppDocuments/AppDocuments.h>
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

#if BE_WITH_EDITOR

    namespace {

        constexpr StringView kSmall = "..\n..\n";
        constexpr StringView kSmallWater = "~~\n~~\n";

        class DemoMapDocumentTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                BECore::Tests::EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _maps = _folder / "assets" / "maps";
                BECore::Tests::MakeDirectory(_maps);
                BECore::Tests::WriteFile(_maps / "small.txt", String(kSmall));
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

            String Rows() const {
                return FormatDemoMap(_document->GetMap());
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
