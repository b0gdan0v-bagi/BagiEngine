#pragma once

#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/EngineEnvironment.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A tile of 10 x 20 about its middle, with a shadow one unit down and right on a layer under it and a face above
    inline constexpr StringView kTileItem = R"(<node name="Tile"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"/>
</components><children>
  <node name="Shadow" layer="-1"><components>
    <component type="TransformComponent" x="1" y="1"/><component type="RectComponent" width="10" height="20"/><component type="QuadRendererComponent"/>
  </components></node>
  <node name="Face"><components>
    <component type="TransformComponent"/><component type="RectComponent" width="10" height="20"/>
    <component type="ItemFaceComponent" spritePrefix="BoardFace_"/><component type="SpriteRendererComponent"/>
  </components></node>
</children></node>)";

    /// A box of the same size that is turned and scaled about its top left corner, with a place of its own in the file, and counts how often it was attached
    inline constexpr StringView kCornerItem = R"(<node name="Corner"><components>
  <component type="TransformComponent" x="7" y="9" scaleX="3"/><component type="RectComponent" width="10" height="20" pivotX="0" pivotY="0"/>
  <component type="AttachCountTestComponent"/>
</components></node>)";

    /// The face on the root itself
    inline constexpr StringView kChipItem = R"(<node name="Chip"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="8" height="8"/>
  <component type="ItemFaceComponent" spritePrefix="BoardFace_"/><component type="SpriteRendererComponent"/>
</components></node>)";

    /// Nothing a board could place
    inline constexpr StringView kUnplacedItem = R"(<node name="Unplaced"><components><component type="RectComponent" width="8" height="8"/></components></node>)";

    /// A board at the origin with two rows side by side from their left end: a tile of slot i stands with its centre at (105 + 10 i, 50) and (105 + 10 i, 200)
    inline constexpr StringView kBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"/></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

    [[nodiscard]] inline BoardViewItem MakeBoardItem(uint32_t key, PoolString zone, int32_t index, PoolString face = {}, PoolString prefab = {}) {
        BoardViewItem item;
        item.key = key;
        item.zone = zone;
        item.index = index;
        item.face = face;
        item.prefab = prefab;
        return item;
    }

    [[nodiscard]] inline BoardView MakeBoardView(std::initializer_list<BoardViewItem> items) {
        BoardView view;
        for (const BoardViewItem& item : items) {
            view.items.push_back(item);
        }
        return view;
    }

    /// The scene `Main` of kBoardNodes, run by a SceneManager, drawn by a RecordingRenderer, its item files in a folder of the test
    class ItemBoardTestBase : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _renderer = BECore::New<RecordingRenderer>();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            _folder.Write("Corner.xml", String(kCornerItem));
            _folder.Write("Chip.xml", String(kChipItem));
            _folder.Write("Unplaced.xml", String(kUnplacedItem));
            _itemFolder = Path(_folder.Write("Tile.xml", String(kTileItem))).Parent();

            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(SceneConfigText(GetBoardNodes())));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            _board = Node("Board").GetComponent<ItemBoardComponent>();
            ASSERT_NE(_board, nullptr);
            _board->UseNodeLoader(MakeDirectoryNodeLoader(_itemFolder));
        }

        void TearDown() override {
            _board.Reset();
            _manager.Reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetFrameDemand().Reset();
        }

        /// The authored nodes of the scene, the board and its zones
        [[nodiscard]] virtual StringView GetBoardNodes() const {
            return kBoardNodes;
        }

        [[nodiscard]] Scene& GetScene() const {
            return Require(_manager->GetActiveScene());
        }

        [[nodiscard]] SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        [[nodiscard]] SceneNode& ItemNode(uint32_t key) const {
            return Require(_board->FindItemNode(key));
        }

        void Show(std::initializer_list<BoardViewItem> items) {
            _board->Show(MakeBoardView(items));
        }

        /// The box of @p node in the scene; a node without one fails the case and gives an empty box
        [[nodiscard]] static NodeBox BoxOf(const SceneNode& node) {
            const Optional<NodeBox> box = FindNodeBox(node);
            if (!box) {
                ADD_FAILURE() << "the node '" << node.GetName().CStr() << "' has no box";
                return NodeBox{{}, 0.0f, {}};
            }
            return *box;
        }

        /// The centre of the box of the item of @p key in the scene
        [[nodiscard]] Vec2 CentreOf(uint32_t key) const {
            const NodeBox box = BoxOf(ItemNode(key));
            return box.GetBoxToScene().TransformPoint(box.GetSize() * 0.5f);
        }

        void ExpectCentre(uint32_t key, float x, float y) const {
            const Vec2 centre = CentreOf(key);
            EXPECT_NEAR(centre.x, x, kPlaceTolerance) << "item " << key;
            EXPECT_NEAR(centre.y, y, kPlaceTolerance) << "item " << key;
        }

        void Update() {
            _manager->UpdateAll();
        }

        /// True when a loop that runs frames on demand still wants one after some frames of @p seconds in which only the scene could ask
        [[nodiscard]] bool AsksForFrames(double seconds = 0.0) {
            FrameDemand& demand = CoreManager::GetFrameDemand();
            demand.Reset();
            demand.Configure({.mode = FramePacingMode::OnDemand});
            for (int frame = 0; frame <= FrameDemand::kSettleFrames + 1; ++frame) {
                demand.BeginFrame(FrameDemand::Clock::now());
                CoreManager::GetTime().Advance(seconds);
                Update();
                demand.EndFrame();
            }
            return WantsFrame();
        }

        /// True when what was asked for so far gives a frame, without one being run: what wakes a loop that sleeps
        [[nodiscard]] static bool WantsFrame() {
            return CoreManager::GetFrameDemand().Plan(FrameDemand::Clock::now(), {}).kind == FramePlanKind::Frame;
        }

        /// Draws once; the calls are in _renderer->calls
        void Draw() {
            _renderer->calls.clear();
            _manager->DrawAll();
        }

        static constexpr float kPlaceTolerance = 1e-3f;

        TestTempFolder _folder{"ItemBoard"};
        Path _itemFolder;
        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<ItemBoardComponent> _board;
    };

}  // namespace BECore::Tests
