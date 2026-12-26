// The scene `DemoTerrain` of `BagiDemo --terrain` (config/SceneConfig.xml, config/nodes/DemoTerrain*.xml): the shipped content, whose height maps, strips and road
// assets/make_terrain.py writes, and whose decal pictures assets/make_decals.py does.
#include <BECore/Model/GlbContainer.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/LogRecorder.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <Demo/DemoGame.h>
#include <Physics/Components/SphereColliderComponent.h>
#include <tests/DemoPictureStandIn.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    using BECore::Tests::Require;

    namespace {

        constexpr const char* kTiles[] = {"DemoTerrainWest", "DemoTerrainEast"};
        constexpr const char* kBalls[] = {"Ball1", "Ball2", "Ball3", "Ball4", "Ball5", "Ball6"};
        constexpr const char* kRoadNode = "Road";
        constexpr const char* kWaterNode = "Water";
        constexpr const char* kDecalsNode = "Decals";
        /// Seconds of fixed steps in which a dropped ball comes to rest
        constexpr int kStepsToRest = 300;
        /// How far a resting ball may be from touching the ground: Jolt lets a body sink by its penetration slop
        constexpr float kRestTolerance = 0.05f;
        /// How far the ground under the road may be below it: more would show a gap under the road's edge
        constexpr float kMaxGapUnderRoad = 0.3f;

    }  // namespace

    class DemoTerrainTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            GetPictureStandIn().SetAnswers(true);
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            Require(AppManager::GetInstance().GetActive()->Cast<DemoGame>()).SwitchScene(DemoTerrainNames::scene);
            ASSERT_EQ(GetScene().GetName(), DemoTerrainNames::scene);
        }

        void TearDown() override {
            DemoSceneFixture::TearDown();
            GetPictureStandIn().SetAnswers(false);
        }

        /// What the 3D pass of a picture of the scene was made of
        const Scene3D& Picture() {
            GiveDevice();
            Update();
            Draw();
            return GetScene().FindSystem<SceneSpatialSystem>()->GetFilledScene();
        }
    };

    TEST_F(DemoTerrainTest, TheSceneLoadsItsTilesAndDrawsWithACleanLog) {
        BECore::Tests::LogRecorder log;
        GiveDevice();
        Update();
        Draw();

        for (const char* name : kTiles) {
            const TerrainComponent& tile = Component<TerrainComponent>(name);
            EXPECT_FALSE(tile.GetHeightField().IsEmpty()) << name;
            EXPECT_FALSE(tile._strips.empty()) << name;
        }
        LogEvent::Flush();
        for (const LogLevel level : {LogLevel::Warning, LogLevel::Error}) {
            const Vector<String> messages = log.Messages(level, {});
            EXPECT_TRUE(messages.empty()) << messages.front().c_str();
        }
    }

    // A decal marks only what lies inside its box: one that hangs above the ground or sinks under it would be gone without a word
    TEST_F(DemoTerrainTest, EveryDecalIsInThePictureAndReachesTheGround) {
        const Scene3D& picture = Picture();
        ASSERT_FALSE(picture.decals.empty());
        EXPECT_EQ(picture.decals.size(), Node(kDecalsNode).GetChildren().size());

        for (const Decal& decal : picture.decals) {
            const Vec3 centre = decal.model.TransformPoint({});
            const float reach = 0.5f * decal.model(1, 1);  // the boxes are turned about Y alone
            const Optional<float> ground = FindTerrainHeight(GetScene(), centre.x, centre.z);
            ASSERT_TRUE(ground.has_value()) << centre.x << " " << centre.z;
            EXPECT_LT(std::abs(centre.y - *ground), reach) << centre.x << " " << centre.z;
        }
    }

    // The balls lie on a mark and stay clean, and so does the water
    TEST_F(DemoTerrainTest, TheBallsAndTheWaterTakeNoDecal) {
        const Scene3D& picture = Picture();
        Vector<Vec3> clean{Component<TransformComponent>(kWaterNode).GetPosition()};
        for (const char* name : kBalls) {
            clean.push_back(Component<TransformComponent>(name).GetPosition());
        }

        size_t refusing = 0;
        for (const MeshInstance& instance : picture.instances) {
            const Vec3 at = instance.model.TransformPoint({});
            const bool isClean = std::any_of(clean.begin(), clean.end(), [&at](const Vec3& place) { return (place - at).Length() < 0.001f; });
            EXPECT_EQ(instance.receiveDecals, !isClean) << at.x << " " << at.y << " " << at.z;
            refusing += instance.receiveDecals ? 0 : 1;
        }
        EXPECT_GE(refusing, clean.size());
    }

    // The two tiles are cut from one surface: a border that differed would be a step in the ground
    TEST_F(DemoTerrainTest, TheTilesAgreeAlongTheirBorder) {
        const TerrainComponent& west = Component<TerrainComponent>(kTiles[0]);
        const TerrainComponent& east = Component<TerrainComponent>(kTiles[1]);
        const float border = west.GetPlacement().x + west._size.x * 0.5f;
        ASSERT_EQ(border, east.GetPlacement().x - east._size.x * 0.5f);

        for (float z = -west._size.y * 0.5f; z <= west._size.y * 0.5f; z += 0.5f) {
            const Optional<float> fromWest = west.GetHeightAt(border, z);
            const Optional<float> fromEast = east.GetHeightAt(border, z);
            ASSERT_TRUE(fromWest && fromEast) << z;
            EXPECT_NEAR(*fromWest, *fromEast, 0.001f) << z;
        }
    }

    // The road is a model and the bed under it comes from the strips of the tiles: the two are written from one line, and this holds them together
    TEST_F(DemoTerrainTest, TheRoadLiesJustAboveTheGroundEverywhere) {
        const PoolString path = Component<ModelRendererComponent>(kRoadNode)._model;
        const Vector<uint8_t> bytes = BECore::Tests::ReadFileBytes(DemoRoot() / Path(path.ToStringView()));
        const std::expected<ModelData, String> model = ImportGlb({bytes.data(), bytes.size()});
        ASSERT_TRUE(model.has_value()) << model.error().c_str();
        ASSERT_FALSE(model->meshes.empty());
        ASSERT_FALSE(model->meshes.front().primitives.empty());
        const MeshData& mesh = model->meshes.front().primitives.front().mesh;  // the top of the road; the kerbs are the primitive after it

        const Scene& scene = GetScene();
        size_t checked = 0;
        for (size_t at = 0; at + 2 < mesh.indices.size(); at += 3) {
            const Vec3 a = mesh.vertices[mesh.indices[at]].position;
            const Vec3 b = mesh.vertices[mesh.indices[at + 1]].position;
            const Vec3 c = mesh.vertices[mesh.indices[at + 2]].position;
            constexpr int kParts = 8;
            for (int i = 0; i <= kParts; ++i) {
                for (int j = 0; i + j <= kParts; ++j) {
                    const Vec3 point = a + (b - a) * (static_cast<float>(i) / kParts) + (c - a) * (static_cast<float>(j) / kParts);
                    const Optional<float> ground = FindTerrainHeight(scene, point.x, point.z);
                    if (!ground) {
                        continue;  // the round end of the road past the land's edge
                    }
                    ASSERT_LT(*ground, point.y) << point.x << " " << point.z;
                    ASSERT_GT(*ground, point.y - kMaxGapUnderRoad) << point.x << " " << point.z;
                    ++checked;
                }
            }
        }
        EXPECT_GT(checked, 0u);
    }

    TEST_F(DemoTerrainTest, TheBallsComeToRestOnTheGround) {
        Time& time = CoreManager::GetTime();
        for (int i = 0; i < kStepsToRest; ++i) {
            time.Advance(time.GetFixedDeltaTime());
            _manager->UpdateAll();
        }

        const Scene& scene = GetScene();
        for (const char* name : kBalls) {
            const Vec3 ball = Component<TransformComponent>(name).GetPosition();
            const float radius = Component<SphereColliderComponent>(name).GetRadius();
            const Optional<float> ground = FindTerrainHeight(scene, ball.x, ball.z);
            ASSERT_TRUE(ground.has_value()) << name;
            EXPECT_NEAR(ball.y - *ground, radius, kRestTolerance) << name;
        }
    }

}  // namespace BECore::Demo::Tests
