#include <BECore/Board/ItemPrefabPool.h>
#include <BECore/File/File.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Scene.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTile = R"(<node name="Tile"><components><component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/></components></node>)";
        constexpr StringView kChip = R"(<node name="Chip"><components><component type="TransformComponent"/></components></node>)";

    }  // namespace

    class ItemPrefabPoolTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _tileFile = Path(_folder.Write("Tile.xml", String(kTile)));
            _folder.Write("Chip.xml", String(kChip));
            _pool.SetNodeLoader([this, read = MakeDirectoryNodeLoader(_tileFile.Parent())](StringView ref, pugi::xml_document& out, String& error) mutable {
                ++_reads;
                return read(ref, out, error);
            });
            MakeScene();
        }

        void MakeScene() {
            _scene = New<Scene>();
            _scene->Initialize();
            _board = _scene->CreateNode("Board"_intern);
        }

        IntrusivePtr<SceneNode> Tile() {
            return _pool.Acquire("Tile"_intern, *_board);
        }

        TestTempFolder _folder{"ItemPrefabPool"};
        Path _tileFile;
        ItemPrefabPool _pool;
        IntrusivePtr<Scene> _scene;
        IntrusivePtr<SceneNode> _board;
        int _reads = 0;
    };

    TEST_F(ItemPrefabPoolTest, AnInstanceIsAGeneratedVisibleChildMadeFromTheFile) {
        const auto tile = Tile();

        ASSERT_NE(tile, nullptr);
        EXPECT_EQ(tile->GetParent(), _board.Get());
        EXPECT_EQ(tile->TryGetScene(), _scene.Get());
        EXPECT_TRUE(tile->IsGenerated());
        EXPECT_TRUE(tile->IsVisible());
        EXPECT_EQ(tile->GetSourceRef(), "Tile"_intern);
        ASSERT_NE(tile->FindRect(), nullptr);
        EXPECT_EQ(tile->FindRect()->GetSize(), (Vec2{10.0f, 20.0f}));
    }

    TEST_F(ItemPrefabPoolTest, AFileIsReadOnceForAllItsInstances) {
        const auto first = Tile();
        ASSERT_TRUE(RemoveFile(_tileFile).has_value());
        const auto second = Tile();
        const auto third = Tile();

        ASSERT_NE(third, nullptr);
        EXPECT_NE(first, second);
        EXPECT_EQ(third->FindRect()->GetSize(), (Vec2{10.0f, 20.0f}));
        EXPECT_EQ(_reads, 1);
        EXPECT_EQ(_board->GetChildren().size(), 3u);
    }

    TEST_F(ItemPrefabPoolTest, AReleasedInstanceIsHiddenInPlaceAndGivenAgain) {
        const auto first = Tile();
        const auto second = Tile();

        _pool.Release(first);
        EXPECT_FALSE(first->IsVisible());
        EXPECT_TRUE(second->IsVisible());
        EXPECT_EQ(first->GetParent(), _board.Get());
        const auto chip = _pool.Acquire("Chip"_intern, *_board);
        EXPECT_NE(chip, first) << "an instance of another file";
        const auto again = Tile();

        EXPECT_EQ(again, first);
        EXPECT_TRUE(again->IsVisible());
        EXPECT_EQ(_board->GetChildren().size(), 3u);
        _pool.Release(first);
        _pool.Release(second);
        const auto one = Tile();
        const auto other = Tile();
        EXPECT_NE(one, other);
        EXPECT_EQ(_board->GetChildren().size(), 3u);
    }

    TEST_F(ItemPrefabPoolTest, AReleasedInstanceWaitsForItsOwnParent) {
        const auto otherBoard = _scene->CreateNode("Other"_intern);
        const auto tile = Tile();
        _pool.Release(tile);

        const auto elsewhere = _pool.Acquire("Tile"_intern, *otherBoard);

        EXPECT_NE(elsewhere, tile);
        EXPECT_EQ(elsewhere->GetParent(), otherBoard.Get());
        EXPECT_EQ(Tile(), tile);
    }

    TEST_F(ItemPrefabPoolTest, AReferenceThatCannotBeUsedIsReportedOnce) {
        LogRecorder log;

        EXPECT_EQ(_pool.Acquire("Missing"_intern, *_board), nullptr);
        EXPECT_EQ(_pool.Acquire("Missing"_intern, *_board), nullptr);
        EXPECT_EQ(_reads, 1);
        EXPECT_EQ(_pool.Acquire("../Tile"_intern, *_board), nullptr);
        EXPECT_EQ(_pool.Acquire("../Tile"_intern, *_board), nullptr);
        EXPECT_EQ(_reads, 1) << "no loader is asked for a text that is no reference";
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Missing'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab '../Tile'"}), 1u);
        EXPECT_TRUE(_board->GetChildren().empty());
    }

    TEST_F(ItemPrefabPoolTest, AnInstanceThatLeftItsParentIsNotUsedAgain) {
        const auto removedWhileReleased = Tile();
        const auto removedWhileUsed = Tile();
        _pool.Release(removedWhileReleased);
        _board->RemoveChild(removedWhileReleased.Get());
        _board->RemoveChild(removedWhileUsed.Get());
        _pool.Release(removedWhileUsed);

        const auto fresh = Tile();

        ASSERT_NE(fresh, nullptr);
        EXPECT_NE(fresh, removedWhileReleased);
        EXPECT_NE(fresh, removedWhileUsed);
        EXPECT_EQ(fresh->GetParent(), _board.Get());
        EXPECT_EQ(removedWhileReleased->GetRefCount(), 1) << "the pool let it go";
        EXPECT_EQ(removedWhileUsed->GetRefCount(), 1);
    }

    TEST_F(ItemPrefabPoolTest, NothingIsMadeUnderAParentThatLeftTheScene) {
        const auto tile = Tile();
        _pool.Release(tile);
        _scene->GetRootNode().RemoveChild(_board.Get());
        LogRecorder log;

        EXPECT_EQ(Tile(), nullptr);
        LogEvent::Flush();

        EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Tile'", "Board"}), 1u);
    }

    TEST_F(ItemPrefabPoolTest, TheInstancesOfADeadSceneAreForgotten) {
        const auto released = Tile();
        const auto used = Tile();
        _pool.Release(released);
        _board.Reset();
        _scene.Reset();
        _pool.Release(used);
        MakeScene();

        const auto fresh = Tile();

        ASSERT_NE(fresh, nullptr);
        EXPECT_NE(fresh, released);
        EXPECT_NE(fresh, used);
        EXPECT_EQ(fresh->TryGetScene(), _scene.Get());
        EXPECT_EQ(_reads, 1) << "the file outlives the scene";
    }

    TEST_F(ItemPrefabPoolTest, AWarmPoolAllocatesNothing) {
        Vector<IntrusivePtr<SceneNode>> tiles;
        tiles.resize(8);
        const auto cycle = [&] {
            for (auto& tile : tiles) {
                tile = Tile();
            }
            for (auto& tile : tiles) {
                _pool.Release(eastl::move(tile));
            }
        };
        cycle();

        ExpectNoAllocations(cycle);
        EXPECT_EQ(_board->GetChildren().size(), tiles.size());
    }

}  // namespace BECore::Tests
