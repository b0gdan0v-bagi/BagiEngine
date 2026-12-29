#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Terrain/HeightMapResource.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/ScopedContentMount.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 5;
        constexpr float kMinHeight = -10.0f;
        constexpr float kMaxHeight = 10.0f;
        constexpr float kTolerance = 1e-3f;

        /// The ground both tiles are cut from, by world X and Z
        float Slope(float x, float z) {
            return 0.5f * x + 0.25f * z;
        }

        /// The height map of a tile of 8 x 8 metres centred on world (@p centreX, 0), with the heights of Slope()
        String MakeHeightMap(float centreX) {
            String bytes;
            for (uint32_t row = 0; row < kSide; ++row) {
                for (uint32_t column = 0; column < kSide; ++column) {
                    const float x = centreX - 4.0f + 2.0f * static_cast<float>(column);
                    const float z = -4.0f + 2.0f * static_cast<float>(row);
                    const float share = (Slope(x, z) - kMinHeight) / (kMaxHeight - kMinHeight);
                    const auto raw = static_cast<uint16_t>(std::lround(share * 65535.0f));
                    bytes.push_back(static_cast<char>(raw & 0xFF));
                    bytes.push_back(static_cast<char>(raw >> 8));
                }
            }
            return bytes;
        }

        // Two tiles side by side along X; the {} are the height maps
        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Land"><nodes>
    <node name="West"><components>
      <component type="TransformComponent" x="-4"/>
      <component type="TerrainComponent" heightMap="{}" minHeight="-10" maxHeight="10"><size x="8" y="8"/></component>
    </components></node>
    <node name="East"><components>
      <component type="TransformComponent" x="4"/>
      <component type="TerrainComponent" heightMap="{}" minHeight="-10" maxHeight="10"><size x="8" y="8"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

    }  // namespace

    class TerrainComponentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _westMap = _folder.Write("west.r16", MakeHeightMap(-4.0f));
            _eastMap = _folder.Write("east.r16", MakeHeightMap(4.0f));
            ASSERT_NO_FATAL_FAILURE(Load(Format(kScenesXml, _westMap, _eastMap)));
        }

        void TearDown() override {
            _manager.Reset();
        }

        void Load(const String& xml) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Land"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        TerrainComponent& Tile(StringView name) const {
            return Require(Node(name).GetComponent<TerrainComponent>());
        }

        float Height(float x, float z) const {
            return Require(FindTerrainHeight(GetScene(), x, z));
        }

        /// The fields ReportProblems() names for the tile
        Vector<String> Problems(StringView name) const {
            ComponentProblems problems(&CoreManager::GetFileSystem());
            Tile(name).ReportProblems(Node(name), problems);
            Vector<String> fields;
            for (const ComponentProblem& problem : problems.GetAll()) {
                fields.push_back(problem.field);
            }
            return fields;
        }

        /// The assets the tile names for who loads them ahead, without the empty ones
        Vector<PoolString> NamedAssets(StringView name) const {
            Vector<PoolString> assets;
            Tile(name).CollectAssets(assets);
            eastl::erase_if(assets, [](PoolString path) { return path.Empty(); });
            return assets;
        }

        const TestTempFolder _folder{"terrain_component"};
        const ScopedContentMount _content{_folder.Root()};
        String _westMap;
        String _eastMap;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(TerrainComponentTest, TwoTilesAnswerOneContinuousGroundFromTheirFiles) {
        for (const float x : {-7.9f, -3.0f, -0.01f, 0.0f, 0.01f, 5.3f, 8.0f}) {
            EXPECT_NEAR(Height(x, 1.7f), Slope(x, 1.7f), kTolerance) << x;
        }
        EXPECT_FALSE(FindTerrainHeight(GetScene(), 8.1f, 0.0f).has_value());
        EXPECT_FALSE(FindTerrainHeight(GetScene(), 0.0f, -4.1f).has_value());
        EXPECT_FALSE(Tile("West").GetHeightAt(2.0f, 0.0f).has_value()) << "a tile answers for itself alone";

        const Vec3 normal = Require(FindTerrainNormal(GetScene(), 3.0f, 1.0f));
        const Vec3 expected = Vec3{-0.5f, 1.0f, -0.25f}.Normalized();
        EXPECT_NEAR(normal.x, expected.x, kTolerance);
        EXPECT_NEAR(normal.y, expected.y, kTolerance);
        EXPECT_NEAR(normal.z, expected.z, kTolerance);
    }

    TEST_F(TerrainComponentTest, TheNodePlacesTheGround) {
        TransformComponent& transform = Require(Node("West").GetComponent<TransformComponent>());
        const uint32_t revision = Tile("West").GetRevision();

        transform.SetPosition({-104.0f, 3.0f, 20.0f});

        EXPECT_NEAR(Height(-103.0f, 21.0f), Slope(-3.0f, 1.0f) + 3.0f, kTolerance);
        EXPECT_FALSE(FindTerrainHeight(GetScene(), -3.0f, 1.0f).has_value());
        EXPECT_EQ(Tile("West").GetRevision(), revision) << "what was built from the samples moves with the node";
    }

    TEST_F(TerrainComponentTest, ATileThatIsGoneOrDisabledAnswersNoMore) {
        Tile("East").SetEnabled(false);
        EXPECT_FALSE(FindTerrainHeight(GetScene(), 3.0f, 0.0f).has_value());
        Tile("East").SetEnabled(true);

        Node("East").RemoveComponent("TerrainComponent"_intern);

        EXPECT_FALSE(FindTerrainHeight(GetScene(), 3.0f, 0.0f).has_value());
        EXPECT_NEAR(Height(-3.0f, 0.0f), Slope(-3.0f, 0.0f), kTolerance);
    }

    TEST_F(TerrainComponentTest, AWriteOfWhatTheGroundIsMadeFromMakesItAgain) {
        TerrainComponent& west = Tile("West");
        const uint32_t revision = west.GetRevision();

        west._lodDistance = 10.0f;
        west.OnPropertyWritten("lodDistance");
        EXPECT_EQ(west.GetRevision(), revision);

        west._heightMap = PoolString::Intern(_eastMap);
        west.OnPropertyWritten("heightMap");
        EXPECT_NE(west.GetRevision(), revision);
        EXPECT_NEAR(Height(-3.0f, 0.0f), Slope(5.0f, 0.0f), kTolerance);

        west._maxHeight = 30.0f;
        west.OnPropertyWritten("maxHeight");
        EXPECT_NEAR(Height(-3.0f, 0.0f), (Slope(5.0f, 0.0f) - kMinHeight) * 2.0f + kMinHeight, kTolerance);

        west._heightMap = {};
        west.OnPropertyWritten("");
        EXPECT_FALSE(FindTerrainHeight(GetScene(), -3.0f, 0.0f).has_value());
    }

    TEST_F(TerrainComponentTest, GeneratedHeightsStandUntilAHeightMapIsWritten) {
        TerrainComponent& west = Tile("West");
        const uint32_t revision = west.GetRevision();

        EXPECT_FALSE(west.SetHeights(Vector<float>(10, 1.0f), 3).has_value());
        EXPECT_EQ(west.GetRevision(), revision);
        ASSERT_TRUE(west.SetHeights(Vector<float>(9, 2.5f), 3).has_value());
        EXPECT_NE(west.GetRevision(), revision);
        EXPECT_FLOAT_EQ(Height(-3.0f, 3.0f), 2.5f);

        west._size = {20.0f, 8.0f};
        west._minHeight = -1.0f;
        west.OnPropertyWritten("");
        EXPECT_FLOAT_EQ(Height(-13.0f, 0.0f), 2.5f);

        west._heightMap = PoolString::Intern(_eastMap);
        west.OnPropertyWritten("heightMap");
        EXPECT_NE(Height(-13.0f, 0.0f), 2.5f);
    }

    TEST_F(TerrainComponentTest, AWriteOfTheStripsShapesTheGroundOfTheFileAgain) {
        TerrainComponent& west = Tile("West");
        const uint32_t revision = west.GetRevision();
        TerrainStrip strip;
        strip.points = {{-4.0f, 4.0f, 0.0f}, {4.0f, 4.0f, 0.0f}};
        strip.width = 4.0f;
        strip.depth = 1.0f;
        strip.shoulder = 0.0f;

        west._strips = {strip};
        west.OnPropertyWritten("strips");
        EXPECT_NE(west.GetRevision(), revision);
        EXPECT_NEAR(Height(-4.0f, 0.0f), 3.0f, kTolerance);

        west._strips.front().depth = 2.0f;
        west.OnPropertyWritten("strips");
        EXPECT_NEAR(Height(-4.0f, 0.0f), 2.0f, kTolerance);

        west._strips.clear();
        west.OnPropertyWritten("strips");
        EXPECT_NEAR(Height(-4.0f, 0.0f), Slope(-4.0f, 0.0f), kTolerance);
    }

    TEST_F(TerrainComponentTest, ARewrittenHeightMapIsReadAgainByTheTilesThatNameIt) {
        const uint32_t west = Tile("West").GetRevision();
        const uint32_t east = Tile("East").GetRevision();
        _folder.Write("west.r16", MakeHeightMap(4.0f));

        EXPECT_EQ(ReloadTerrainHeightMaps(_manager->GetScenes(), PoolString::Intern(_westMap)), 1u);

        EXPECT_NE(Tile("West").GetRevision(), west);
        EXPECT_EQ(Tile("East").GetRevision(), east);
        EXPECT_NEAR(Height(-3.0f, 0.0f), Slope(5.0f, 0.0f), kTolerance);
        EXPECT_EQ(ReloadTerrainHeightMaps(_manager->GetScenes(), PoolString::Intern(_folder.PathOf("other.r16"))), 0u);
    }

    TEST_F(TerrainComponentTest, AReloadDropsTheCachedCopyOfARewrittenHeightMap) {
        ResourceManager& resources = CoreManager::GetResourceManager();
        const ResourceHandle<HeightMapResource> held = resources.Load<HeightMapResource>(_westMap);
        ASSERT_TRUE(held);
        _folder.Write("west.r16", MakeHeightMap(4.0f));

        EXPECT_EQ(ReloadTerrainHeightMaps(_manager->GetScenes(), PoolString::Intern(_westMap)), 1u);

        EXPECT_NEAR(Height(-3.0f, 0.0f), Slope(5.0f, 0.0f), kTolerance);
        ASSERT_NO_FATAL_FAILURE(Load(Format(kScenesXml, _westMap, _eastMap)));
        EXPECT_NEAR(Height(-3.0f, 0.0f), Slope(5.0f, 0.0f), kTolerance);
        resources.Evict(_westMap);
    }

    TEST_F(TerrainComponentTest, ATileReloadsItsHeightMapFromTheFileNotTheCache) {
        ResourceManager& resources = CoreManager::GetResourceManager();
        const ResourceHandle<HeightMapResource> held = resources.Load<HeightMapResource>(_westMap);
        ASSERT_TRUE(held);
        _folder.Write("west.r16", MakeHeightMap(4.0f));

        Tile("West").ReloadHeightMap();

        EXPECT_NEAR(Height(-3.0f, 0.0f), Slope(5.0f, 0.0f), kTolerance);
        resources.Evict(_westMap);
    }

    TEST_F(TerrainComponentTest, AReloadKeepsGeneratedHeights) {
        ASSERT_TRUE(Tile("West").SetHeights(Vector<float>(9, 2.5f), 3).has_value());
        const uint32_t revision = Tile("West").GetRevision();

        EXPECT_EQ(ReloadTerrainHeightMaps(_manager->GetScenes(), PoolString::Intern(_westMap)), 1u);

        EXPECT_EQ(Tile("West").GetRevision(), revision);
        EXPECT_FLOAT_EQ(Height(-3.0f, 0.0f), 2.5f);
    }

    TEST_F(TerrainComponentTest, SaysWhatLeavesNoGroundOrIsNotRead) {
        EXPECT_EQ(Problems("West"), Vector<String>{});
        TerrainComponent& west = Tile("West");

        west._heightMap = {};
        EXPECT_EQ(Problems("West"), Vector<String>{"heightMap"});
        west._heightMap = PoolString::Intern(_folder.PathOf("absent.r16"));
        EXPECT_EQ(Problems("West"), Vector<String>{"heightMap"});
        west._heightMap = PoolString::Intern(_folder.Write("short.r16", "seven b"));
        EXPECT_EQ(Problems("West"), Vector<String>{"heightMap"});
        west._size = {0.0f, 8.0f};
        EXPECT_EQ(Problems("West"), Vector<String>{"size"});

        // Samples of the east tile are 2 m apart
        TerrainStrip strip;
        strip.points = {{0.0f, 0.0f, 0.0f}};
        Tile("East")._strips = {strip};
        EXPECT_EQ(Problems("East"), Vector<String>{"strips"});
        Tile("East")._strips.front().points.push_back({1.0f, 0.0f, 0.0f});
        EXPECT_EQ(Problems("East"), Vector<String>{});
        Tile("East")._strips.front().width = 3.0f;
        EXPECT_EQ(Problems("East"), Vector<String>{"strips"});
        Tile("East")._strips.clear();

        TransformComponent& transform = Require(Node("East").GetComponent<TransformComponent>());
        transform.SetRotationDegrees(90.0f);
        EXPECT_EQ(Problems("East"), Vector<String>{""});
        transform.SetRotationDegrees(0.0f);
        transform.SetScale({2.0f, 1.0f, 1.0f});
        EXPECT_EQ(Problems("East"), Vector<String>{""});
    }

    TEST_F(TerrainComponentTest, NamesWhatItLoadsForWhoLoadsItAhead) {
        TerrainComponent& west = Tile("West");
        west._material.texturePath = "assets/ground.png"_intern;
        west._material.materialPath = "assets/ground.material.xml"_intern;

        EXPECT_EQ(NamedAssets("West"), (Vector<PoolString>{"assets/ground.png"_intern, "assets/ground.material.xml"_intern, PoolString::Intern(_westMap)}));

        west._material = {};
        west._heightMap = {};
        west.OnPropertyWritten("");
        ASSERT_TRUE(west.SetHeights(Vector<float>(9, 1.0f), 3).has_value());
        EXPECT_EQ(NamedAssets("West"), Vector<PoolString>{});
    }

    TEST_F(TerrainComponentTest, ACachedHeightMapIsTakenWithoutItsFile) {
        ResourceManager& resources = CoreManager::GetResourceManager();
        const ResourceHandle<HeightMapResource> west = resources.Load<HeightMapResource>(_westMap);
        const ResourceHandle<HeightMapResource> east = resources.Load<HeightMapResource>(_eastMap);
        ASSERT_TRUE(west && east);
        RemoveFileIfPresent(Path{_westMap});
        RemoveFileIfPresent(Path{_eastMap});

        ASSERT_NO_FATAL_FAILURE(Load(Format(kScenesXml, _westMap, _eastMap)));

        EXPECT_NEAR(Height(-3.0f, 1.0f), Slope(-3.0f, 1.0f), kTolerance);
        EXPECT_NEAR(Height(5.0f, 1.0f), Slope(5.0f, 1.0f), kTolerance);
        resources.Evict(_westMap);
        resources.Evict(_eastMap);
    }

    TEST_F(TerrainComponentTest, AHeightMapWithAnotherSuffixIsReadButNotNamedAndWarnedOf) {
        TerrainComponent& west = Tile("West");

        west._heightMap = PoolString::Intern(_folder.Write("west.raw", MakeHeightMap(-4.0f)));
        west._maxHeight = 30.0f;
        west.OnPropertyWritten("heightMap");

        EXPECT_NEAR(Height(-3.0f, 0.0f), (Slope(-3.0f, 0.0f) - kMinHeight) * 2.0f + kMinHeight, kTolerance);
        EXPECT_EQ(NamedAssets("West"), Vector<PoolString>{});
        ComponentProblems problems(&CoreManager::GetFileSystem());
        west.ReportProblems(Node("West"), problems);
        ASSERT_EQ(problems.GetAll().size(), 1u);
        EXPECT_EQ(problems.GetAll().front().field, "heightMap");
        EXPECT_EQ(problems.GetAll().front().severity, ContentSeverity::Warning);
    }

    TEST_F(TerrainComponentTest, AnAbsentHeightMapIsReportedAsNotAFile) {
        TerrainComponent& west = Tile("West");
        west._heightMap = "no/such/west.r16"_intern;

        ComponentProblems problems(&CoreManager::GetFileSystem());
        west.ReportProblems(Node("West"), problems);

        ASSERT_EQ(problems.GetAll().size(), 1u);
        EXPECT_EQ(problems.GetAll().front().message, "the height map 'no/such/west.r16' is not a file");
    }

    TEST_F(TerrainComponentTest, ASaveKeepsTheGround) {
        Tile("West")._lodDistance = 7.0f;
        Tile("West")._chunkCells = 32;
        TerrainStrip strip;
        strip.points = {{-4.0f, 2.0f, 3.0f}, {4.0f, 2.0f, 3.0f}};
        strip.shoulder = 0.0f;
        Tile("West")._strips = {strip};
        XmlSerializer serializer;
        _manager->Serialize(serializer);
        const String saved = serializer.SaveToString();

        ASSERT_NO_FATAL_FAILURE(Load(saved));

        EXPECT_FLOAT_EQ(Tile("West")._lodDistance, 7.0f);
        EXPECT_EQ(Tile("West")._chunkCells, 32u);
        EXPECT_EQ(Tile("West")._strips, Vector<TerrainStrip>{strip});
        EXPECT_NEAR(Height(-4.0f, 3.0f), 2.0f - strip.depth, kTolerance);
        EXPECT_NEAR(Height(5.0f, 1.0f), Slope(5.0f, 1.0f), kTolerance);
    }

}  // namespace BECore::Tests
