// The window of a `.r16`, its model and the button of a 16-bit picture that makes one.

#include <BECore/AssetViewTestSupport.h>
#include <BECore/File/File.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneManager.h>
#include <Common/PngBuilder.h>
#include <Common/Printers.h>
#include <EASTL/algorithm.h>
#include <Widgets/AssetInspector/HeightMapAssetInspector.h>
#include <Widgets/AssetInspector/TextureAssetInspector.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 5;
        constexpr const char* kGround = "assets/terrain/ground.r16";
        constexpr const char* kWeights = "assets/terrain/ground_weights.png";
        constexpr const char* kPicture = "assets/textures/hills.png";
        constexpr float kTolerance = 1e-3f;

        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Land"><nodes>
    <node name="Ground"><components>
      <component type="TransformComponent"/>
      <component type="TerrainComponent" heightMap="assets/terrain/ground.r16" minHeight="-2" maxHeight="6"><size x="8" y="12"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        String Flat() {
            return String(size_t{kSide} * kSide * sizeof(uint16_t), '\0');
        }

        /// A black grayscale PNG of 16 bits of @p side x @p side pixels
        String GrayPng16(uint32_t side) {
            const Vector<uint8_t> rows(size_t{side} * side * sizeof(uint16_t), 0);
            return BuildPng(side, side, 16, kPngGray, {rows.data(), rows.size()});
        }

    }  // namespace

    class HeightMapAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            AssetViewTest::SetUp();
            MakeDirectory(_dir / "assets" / "terrain");
            MakeDirectory(_dir / "assets" / "textures");
            WriteFile(_dir / kGround, Flat());
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            AssetViewTest::TearDown();
        }

        void LoadScene() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kSceneXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
        }

        HeightMapModel MakeModel() {
            return HeightMapModel(PoolString::Intern(kGround), _fileSystem, _edits);
        }

        Vector<uint8_t> Ground() const {
            return ReadFileBytes(_dir / kGround);
        }

        /// `Click` for an item of any window, a popup among them
        void ClickItem(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    ImGuiIO& io = ImGui::GetIO();
                    io.AddMousePosEvent(item.CenterX(), item.CenterY());
                    Frame();
                    io.AddMouseButtonEvent(0, true);
                    Frame();
                    io.AddMouseButtonEvent(0, false);
                    Settle();
                    return;
                }
            }
            ADD_FAILURE() << "no item '" << String(part).c_str() << "'";
        }

        TerrainFileEdits _edits;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(HeightMapAssetInspectorTest, TheTileIsThatOfTheSceneNamingTheFileAndTheDefaultsOfATileWithout) {
        HeightMapModel without = MakeModel();
        EXPECT_FALSE(without.IsTileOfScene());
        EXPECT_EQ(without.GetInputs().tile.size, Vec2(64.0f, 64.0f));
        EXPECT_EQ(without.GetInputs().weightMap, kWeights);

        ASSERT_NO_FATAL_FAILURE(LoadScene());
        HeightMapModel named = MakeModel();
        EXPECT_TRUE(named.IsTileOfScene());
        EXPECT_EQ(named.GetInputs().tile.size, Vec2(8.0f, 12.0f));
        EXPECT_EQ(named.GetInputs().tile.minHeight, -2.0f);
        EXPECT_EQ(named.GetInputs().tile.maxHeight, 6.0f);
    }

    TEST_F(HeightMapAssetInspectorTest, ApplyWritesTheChosenOperationAndUndoPutsTheBytesBack) {
        HeightMapModel model = MakeModel();
        ASSERT_EQ(model.GetSide(), kSide);
        EXPECT_EQ(model.GetPictureSide(), kSide);
        const Vector<uint8_t> before = Ground();
        const uint32_t revision = model.GetRevision();
        model.GetInputs().operation = HeightMapOperation::Hill;
        model.GetInputs().hill = {0.0f, 0.0f, 20.0f, 5.0f};

        ASSERT_TRUE(model.Apply()) << model.GetShapeNote().text.c_str();

        EXPECT_NE(Ground(), before);
        EXPECT_GT(model.GetHighestRaw(), model.GetLowestRaw());
        EXPECT_NE(model.GetRevision(), revision);
        // The middle of the picture is the top of the hill
        const size_t middle = (size_t{kSide} * (kSide / 2) + kSide / 2) * 4;
        EXPECT_EQ(model.GetPicture()[middle], 255);

        ASSERT_TRUE(model.Undo()) << model.GetShapeNote().text.c_str();
        EXPECT_EQ(Ground(), before);
        EXPECT_FALSE(model.Undo());
        EXPECT_TRUE(model.GetShapeNote().isRefusal);
    }

    TEST_F(HeightMapAssetInspectorTest, ARefusedOperationSaysWhyAndLeavesTheFile) {
        HeightMapModel model = MakeModel();
        const Vector<uint8_t> before = Ground();
        model.GetInputs().operation = HeightMapOperation::Level;
        model.GetInputs().tile.maxHeight = model.GetInputs().tile.minHeight;

        EXPECT_FALSE(model.Apply());

        EXPECT_TRUE(model.GetShapeNote().isRefusal);
        EXPECT_FALSE(model.GetShapeNote().text.empty());
        EXPECT_EQ(Ground(), before);
    }

    TEST_F(HeightMapAssetInspectorTest, PaintMakesTheWeightMapAndWritesOverOneOnlyWhenTold) {
        HeightMapModel model = MakeModel();
        model.GetInputs().weightMapSide = 4;
        Vector<String> evicted;
        const auto evict = [&evicted](StringView path) { evicted.push_back(String(path)); };

        ASSERT_EQ(model.Paint(false, evict), HeightMapPaint::Painted) << model.GetPaintNote().text.c_str();
        EXPECT_TRUE(IsFile(_dir / kWeights));
        ASSERT_EQ(evicted.size(), 1u);
        EXPECT_EQ(evicted.front(), kWeights);

        EXPECT_EQ(model.Paint(false, evict), HeightMapPaint::Exists);
        EXPECT_EQ(evicted.size(), 1u);
        EXPECT_EQ(model.Paint(true, evict), HeightMapPaint::Painted);
        EXPECT_EQ(evicted.size(), 2u);

        model.GetInputs().rules.front().where = TerrainSlopeBand{30.0f, 30.0f};
        EXPECT_EQ(model.Paint(true, evict), HeightMapPaint::Refused);
        EXPECT_TRUE(model.GetPaintNote().isRefusal);
    }

    TEST_F(HeightMapAssetInspectorTest, AFileThatIsNoHeightMapSaysSo) {
        WriteFile(_dir / kGround, "abc");

        const AssetInspectorWindow& window = Open(kGround);

        EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(HeightMapAssetInspector::kId).ToStringView());
        EXPECT_TRUE(Shows("not a height map"));
        EXPECT_FALSE(Shows("Reshape"));
    }

    TEST_F(HeightMapAssetInspectorTest, TheWindowAppliesUndoesAndAsksBeforeItPaintsOverAFile) {
        const AssetInspectorWindow& window = Open(kGround);
        HeightMapModel& model = static_cast<HeightMapAssetInspector&>(*window.inspector).GetModel();
        EXPECT_TRUE(Shows("Samples: 5 x 5"));
        model.GetInputs().hill.radius = 100.0f;
        model.GetInputs().weightMapSide = 4;
        const Vector<uint8_t> before = Ground();

        Click(kGround, "Apply");
        EXPECT_NE(Ground(), before);
        Click(kGround, "Undo");
        EXPECT_EQ(Ground(), before);

        Click(kGround, "Paint");
        ASSERT_TRUE(IsFile(_dir / kWeights));
        EXPECT_FALSE(Shows("Paint over it?"));
        WriteFile(_dir / kWeights, "old");

        Click(kGround, "Paint");
        EXPECT_TRUE(Shows("Paint over it?"));
        ClickItem("Cancel");
        EXPECT_EQ(ReadFileBytes(_dir / kWeights).size(), 3u);

        Click(kGround, "Paint");
        ClickItem("Paint over");
        EXPECT_GT(ReadFileBytes(_dir / kWeights).size(), 3u);
    }

    TEST_F(HeightMapAssetInspectorTest, APictureOfAHeightFieldsSideOffersToMakeAHeightMapOfIt) {
        WriteFile(_dir / kPicture, GrayPng16(3));

        const AssetInspectorWindow& window = Open(kPicture);
        ASSERT_EQ(window.inspectorId.ToStringView(), PoolString(TextureAssetInspector::kId).ToStringView());

        Click(kPicture, "Make height map");
        EXPECT_EQ(ReadFileBytes(_dir / "assets/terrain/hills.r16").size(), 3u * 3u * sizeof(uint16_t));
        EXPECT_TRUE(Shows("Made 'assets/terrain/hills.r16'"));

        Click(kPicture, "Make height map");
        EXPECT_FALSE(Shows("Made '"));
        EXPECT_TRUE(Shows("hills.r16"));
    }

    TEST_F(HeightMapAssetInspectorTest, APictureOfAnotherSideOffersNoHeightMap) {
        WriteFile(_dir / kPicture, GrayPng16(4));

        Open(kPicture);

        EXPECT_FALSE(Shows("Make height map"));
    }

}  // namespace BECore::Tests
