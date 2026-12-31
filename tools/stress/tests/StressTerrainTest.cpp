#include <BECore/Terrain/TerrainComponent.h>
#include <Common/AllocCheck.h>
#include <Common/LogRecorder.h>
#include <Stress/Components/StressTerrainComponent.h>
#include <Stress/TerrainField.h>
#include <gtest/gtest.h>
#include <tests/StressSceneFixture.h>

namespace BECore::Stress::Tests {

    class StressTerrainTest : public StressSceneFixture {
    protected:
        void TearDown() override {
            _field.Reset();
            StressSceneFixture::TearDown();
        }

        /// The component on a node of a scene the game starts with, the one whose own load the count does not change
        void StartTerrain(uint32_t count, const char* layers = "--stress-terrain-layers=off") {
            StartGame({"--stress-scene=cube", layers});
            SetCount(count);
            _field = _manager->GetActiveScene()->GetRootNode().AddChild("Terrain"_intern);
            _field->AddComponent(New<StressTerrainComponent>());
        }

        Vector<IntrusivePtr<SceneNode>> Tiles() const {
            Vector<IntrusivePtr<SceneNode>> tiles;
            for (const auto& node : _field->GetChildren()) {
                tiles.push_back(node);
            }
            return tiles;
        }

        IntrusivePtr<SceneNode> _field;
    };

    TEST_F(StressTerrainTest, TheFieldHoldsTheCountOfTilesAndKeepsThoseThatStay) {
        BECore::Tests::LogRecorder log;
        StartTerrain(4);
        Update();
        ASSERT_EQ(Tiles().size(), 4u);
        const IntrusivePtr<SceneNode> first = Tiles().front();
        for (const auto& node : Tiles()) {
            EXPECT_TRUE(node->IsGenerated());
            const auto terrain = node->GetComponent<TerrainComponent>();
            ASSERT_TRUE(terrain);
            EXPECT_EQ(terrain->_strips.size(), 1u);
            EXPECT_EQ(terrain->GetHeightField().Side(), kTerrainTileSide);
        }

        SetCount(9);
        Update();
        EXPECT_EQ(Tiles().size(), 9u);
        EXPECT_EQ(Tiles().front().Get(), first.Get());

        SetCount(2);
        Update();
        EXPECT_EQ(Tiles().size(), 2u);
        EXPECT_EQ(Tiles().front().Get(), first.Get());
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    // The component draws no more than it can hold, whatever the state asks
    TEST_F(StressTerrainTest, ACountAboveTheMostTilesDrawsTheMost) {
        StartTerrain(kMaxTerrainTiles + 1);
        Update();

        EXPECT_EQ(Tiles().size(), kMaxTerrainTiles);
    }

    TEST_F(StressTerrainTest, TheTilesOfALayeredRunNameItsMaterial) {
        StartTerrain(2, "--stress-terrain-layers=detiled");
        Update();

        ASSERT_EQ(Tiles().size(), 2u);
        for (const auto& node : Tiles()) {
            const auto terrain = node->GetComponent<TerrainComponent>();
            ASSERT_TRUE(terrain);
            EXPECT_EQ(terrain->_material.materialPath.ToStringView(), StringView("assets/terrain/stress_terrain_detiled.material.xml"));
        }
    }

    TEST_F(StressTerrainTest, NothingIsMadeWhileTheStateStandsStill) {
        StartTerrain(4);
        Update();
        const auto before = Tiles().front()->GetComponent<TerrainComponent>()->GetRevision();

        BECore::Tests::ExpectNoAllocations([&] {
            for (int frame = 0; frame < 16; ++frame) {
                Update();
            }
        });

        EXPECT_EQ(Tiles().front()->GetComponent<TerrainComponent>()->GetRevision(), before);
    }

}  // namespace BECore::Stress::Tests
