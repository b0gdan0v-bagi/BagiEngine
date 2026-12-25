// A piece of a streamed world opened in the editor: an authored instance that streaming leaves alone and a save keeps as a reference

#include <BECore/Config/XmlDocument.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/WorldStreamingFixture.h>
#include <Widgets/SceneEditor/WorldPieceEdit.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class WorldPieceEditTest : public WorldStreamingFixture {
        protected:
            void SetUp() override {
                WorldStreamingFixture::SetUp();
                History().Clear();
            }

            void TearDown() override {
                History().Clear();
                WorldStreamingFixture::TearDown();
            }

            static SceneEditHistory& History() {
                return CoreManager::GetSceneEditHistory();
            }

            void Open(size_t piece) {
                const NodeFileLoader loader = MakeFileSystemNodeLoader(CoreManager::GetFileSystem());
                const auto opened = OpenWorldPiece(History(), World(), piece, loader);
                ASSERT_TRUE(opened.has_value()) << opened.error().c_str();
            }
        };

    }  // namespace

    TEST_F(WorldPieceEditTest, AnOpenedPieceIsNotLoadedAgainAndStreamsOnceClosed) {
        LoadWorld();
        Add(0.0);
        ASSERT_NO_FATAL_FAILURE(Open(0));
        // At the place, not where the file puts it, with the rest of the file's transform
        EXPECT_EQ(XOf("Cell"), 0.0f);
        EXPECT_EQ(Require(Node("Cell").FindTransform()).GetScale().x, 2.0f);
        const NodeFileLoader loader = MakeFileSystemNodeLoader(CoreManager::GetFileSystem());
        EXPECT_FALSE(OpenWorldPiece(History(), World(), 0, loader).has_value());

        Settle();
        EXPECT_EQ(Pieces(), "Cell");
        EXPECT_EQ(World().GetLoadedCount(), 0);
        ComponentProblems problems(&CoreManager::GetFileSystem());
        World().ReportProblems(Node("World"), problems);
        ASSERT_EQ(problems.GetAll().size(), 1u);
        EXPECT_EQ(problems.GetAll()[0].severity, ContentSeverity::Warning);

        ASSERT_TRUE(CloseWorldPiece(History(), World(), 0));
        Settle();
        EXPECT_EQ(Pieces(), "Cell 0");
    }

    TEST_F(WorldPieceEditTest, OpeningIsOneStepOfTheHistory) {
        LoadWorld();
        // A file with no transform gets one, so that the instance can stand at the place
        Add(6.0, "nodes/world_bare");
        ASSERT_NO_FATAL_FAILURE(Open(0));
        EXPECT_EQ(XOf("Cell"), 6.0f);

        Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
        ASSERT_EQ(History().Undo(scene), EditResult::Applied);
        EXPECT_EQ(Pieces(), "");
        ASSERT_EQ(History().Redo(scene), EditResult::Applied);
        ASSERT_NE(World().FindOpened(0), nullptr);
    }

    TEST_F(WorldPieceEditTest, ASaveKeepsTheReferenceAndTheLoadFindsThePieceOpen) {
        LoadWorld();
        Add(6.0, "nodes/world_bare");
        ASSERT_NO_FATAL_FAILURE(Open(0));

        XmlDocument document;
        ASSERT_TRUE(document.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="Main"/></scenes></SceneManager>)"));
        NodeFileLoader loader = MakeFileSystemNodeLoader(CoreManager::GetFileSystem());
        const pugi::xml_node root = document.GetRoot().GetPugiNode();
        ASSERT_TRUE(WriteSceneToConfig(root, Require(_manager->GetSceneByName("Main"_intern)), &loader));
        const pugi::xml_node piece = root.child("scenes").child("scene").child("nodes").find_child_by_attribute("node", "name", "World").child("children").child("node");
        EXPECT_STREQ(piece.attribute("ref").value(), "nodes/world_bare");

        _manager = LoadSceneManager(document.GetRoot(), loader);
        ASSERT_TRUE(_manager);
        _manager->Initialize();
        EXPECT_NE(World().FindOpened(0), nullptr);
    }

    TEST_F(WorldPieceEditTest, TheNearestPieceToTheViewIsOneThatIsNotOpen) {
        LoadWorld();
        Add(kApart);
        Add(6.0);
        Add(-3.0);
        EXPECT_EQ(FindNearestClosedPiece(World()), Optional<size_t>(2));

        ASSERT_NO_FATAL_FAILURE(Open(2));

        EXPECT_EQ(FindNearestClosedPiece(World()), Optional<size_t>(1));
    }

}  // namespace BECore::Tests
