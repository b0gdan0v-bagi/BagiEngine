// The board scene of `BagiDemo --board` (config/SceneConfig.xml, config/nodes/, Components/DemoBoardComponent.h), played through the buttons of its
// panel. The demo's configs are not mounted in the test environment: the node files and the words are read from the source folder, and every sprite of
// the library gets a texture that loads without the demo's assets.

#include <BECore/Application/CommandLine.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UIStrings.h>
#include <Common/AllocCheck.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/UITestSupport.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    using BECore::Tests::Require;

    namespace {

        constexpr const char* kBoardNode = "Board";
        constexpr const char* kBoardPanel = "BoardPanel";
        constexpr const char* kStep = "BoardStep";
        constexpr const char* kReset = "BoardReset";
        constexpr int kSecond = 32;  // frames of kFrame: longer than any move and transition of the scene
        constexpr float kTolerance = 0.05f;

        // The keys the script deals, in the order it adds the items
        constexpr uint32_t kTopOfWall = 12;
        constexpr uint32_t kSelectedTile = 15;
        constexpr uint32_t kLastHandTile = 17;
        constexpr uint32_t kFirstFarTile = 25;  // of the discards of the far seat
        constexpr uint32_t kAttacker = 30;
        constexpr uint32_t kTarget = 31;
        constexpr uint32_t kFirstChip = 33;
        constexpr uint32_t kUnseenTile = 41;
        constexpr size_t kDealtItems = 40;
        constexpr int kMovesOfTheScript = 8;

        // Where the layout of the scene puts the centres of items, in scene units
        constexpr Vec2 kSelectedSlot{410.0f, 630.0f};
        constexpr float kTileLift = 14.0f;
        constexpr Vec2 kEighthNearDiscard{353.5f, 401.5f};  // the second row of the six columns
        constexpr Vec2 kFifthFarDiscard{353.5f, 201.5f};    // in the zone that is turned half round
        constexpr Vec2 kFirstFarDiscard{501.5f, 201.5f};
        constexpr Vec2 kLastOfFiveInHand{514.0f, 630.0f};
        constexpr Vec2 kLastOfFourInHand{488.0f, 630.0f};
        constexpr Vec2 kTopOfWallSlot{110.0f, 326.0f};
        constexpr Vec2 kFarSeat{409.0f, 55.0f};
        constexpr Vec2 kAttackerSquare{796.0f, 290.0f};
        constexpr Vec2 kTargetSquare{860.0f, 226.0f};
        constexpr Vec2 kFirstChipSlot{870.0f, 450.0f};
        constexpr Vec2 kSecondChipSlot{947.78f, 482.22f};

    }  // namespace

    class DemoBoardTest : public DemoSceneFixture {
    protected:
        void SetUp() override {
            const auto arguments = CoreManager::GetCommandLine().GetArguments();
            _arguments.assign(arguments.begin(), arguments.end());
            const Vector<String> boardFlag{String(DemoBoardNames::flag)};
            CoreManager::GetCommandLine().Set({boardFlag.data(), boardFlag.size()});

            auto strings = XmlConfig::Create();
            const Path file = DemoRoot() / "config" / "UIStrings.xml";
            ASSERT_TRUE(strings.LoadFromFile(file)) << file.CStr();
            ASSERT_TRUE(CoreManager::GetUIStrings().LoadFromXml(strings.GetRoot()).empty());

            ASSERT_NO_FATAL_FAILURE(LoadScene());
            ASSERT_EQ(GetScene().GetName(), DemoBoardNames::scene);
            GiveTextures();
            _board = Node(kBoardNode).GetComponent<ItemBoardComponent>();
            ASSERT_TRUE(_board);
            _board->UseNodeLoader(MakeDirectoryNodeLoader(DemoRoot() / "config"));
            _log.emplace();
            Update();
            Draw();
        }

        void TearDown() override {
            _log.reset();
            _board.Reset();
            DemoSceneFixture::TearDown();
            _sprites.clear();
            CoreManager::GetUIStrings().Clear();
            CoreManager::GetCommandLine().Set({_arguments.data(), _arguments.size()});
        }

        /// A sprite of the same name and source for each of the shipped library, so a face the library does not hold stays unknown
        void GiveTextures() {
            Vector<SpriteEntry> shipped;
            for (const SpriteEntry& entry : CoreManager::GetTextureLibrary().GetAll()) {
                shipped.push_back(entry);
            }
            for (const SpriteEntry& entry : shipped) {
                _sprites.push_back(MakeUnique<BECore::Tests::EvictProbeSprite>(entry.name.ToStringView(), entry.srcRect));
            }
        }

        void Run(int frames) {
            for (int i = 0; i < frames; ++i) {
                Update();
            }
            Draw();
        }

        void Press(const char* button) {
            ClickOn(Component<UICanvasComponent>(kBoardPanel), button);
        }

        /// Plays @p moves moves of the script, each to its end
        void Play(int moves) {
            for (int i = 0; i < moves; ++i) {
                ASSERT_NO_FATAL_FAILURE(Press(kStep));
                Run(kSecond);
            }
        }

        SceneNode& Item(uint32_t key) const {
            return Require(_board->FindItemNode(key));
        }

        /// The node @p name of the item of @p key
        SceneNode& Part(uint32_t key, StringView name) const {
            return Require(BECore::Tests::FindNodeBelow(Item(key), name));
        }

        void ExpectAt(uint32_t key, Vec2 expected) const {
            const SceneNode* const node = _board->FindItemNode(key);
            ASSERT_NE(node, nullptr) << "no item " << key;
            const Optional<NodeBox> found = FindNodeBox(*node);
            ASSERT_TRUE(found.has_value()) << "item " << key << " has no box";
            const NodeBox& box = *found;
            const Vec2 centre = box.GetBoxToScene().TransformPoint(box.GetSize() * 0.5f);
            EXPECT_NEAR(centre.x, expected.x, kTolerance) << "item " << key;
            EXPECT_NEAR(centre.y, expected.y, kTolerance) << "item " << key;
        }

        size_t DrawRank(const SceneNode& node) const {
            return GetScene().GetDrawRank(node);
        }

        void ExpectNoErrors() {
            LogEvent::Flush();
            const Vector<String> errors = Require(_log).Messages(LogLevel::Error, {});
            EXPECT_TRUE(errors.empty()) << errors.front().c_str();
        }

        Vector<String> _arguments;
        Vector<UniquePtr<BECore::Tests::EvictProbeSprite>> _sprites;
        Optional<BECore::Tests::LogRecorder> _log;
        IntrusivePtr<ItemBoardComponent> _board;
    };

    TEST_F(DemoBoardTest, TheBoardIsDealtFromItsDataAndItsNodeFiles) {
        EXPECT_EQ(_board->GetItemCount(), kDealtItems);
        ExpectAt(kSelectedTile, kSelectedSlot);
        ExpectAt(kTopOfWall, kTopOfWallSlot);
        ExpectAt(kAttacker, kAttackerSquare);
        ExpectAt(kFirstChip, kFirstChipSlot);
        // The zone of the far seat is turned, so its first slot is at the other end
        ExpectAt(kFirstFarTile, kFirstFarDiscard);

        EXPECT_FALSE(Part(kTopOfWall, "Face").IsVisible()) << "a tile of the wall lies face down";
        EXPECT_TRUE(Part(kSelectedTile, "Face").IsVisible());
        EXPECT_FALSE(Part(kSelectedTile, "Mark").IsVisible());

        const UICanvasLayout& panel = Component<UICanvasComponent>(kBoardPanel).GetLayout();
        EXPECT_TRUE(panel.Validate({}).empty());
        EXPECT_EQ(BECore::Tests::CutTexts(Component<UICanvasComponent>(kBoardPanel).GetRoot(), panel.GetResolved().transform.scale), "");
        ExpectNoErrors();
    }

    TEST_F(DemoBoardTest, TheShadowsLieOverTheTableAndUnderEveryRestingItem) {
        const size_t mat = DrawRank(Node("SquaresMat"));
        size_t lowestShadow = SIZE_MAX;
        size_t highestShadow = 0;
        size_t lowestItem = SIZE_MAX;
        for (uint32_t key = 1; key <= kDealtItems; ++key) {
            const size_t shadow = DrawRank(Part(key, "Shadow"));
            lowestShadow = eastl::min(lowestShadow, shadow);
            highestShadow = eastl::max(highestShadow, shadow);
            lowestItem = eastl::min(lowestItem, DrawRank(Item(key)));
        }
        EXPECT_LT(mat, lowestShadow);
        EXPECT_LT(highestShadow, lowestItem);

        // In the air a tile takes its shadow over the tiles that rest
        ASSERT_NO_FATAL_FAILURE(Play(1));
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        Update();
        Draw();
        ASSERT_TRUE(_board->IsMoving(kSelectedTile));
        ASSERT_FALSE(_board->IsMoving(kFirstFarTile));
        EXPECT_GT(DrawRank(Part(kSelectedTile, "Shadow")), DrawRank(Part(kFirstFarTile, "Face")));
        Run(kSecond);
        EXPECT_LT(DrawRank(Part(kSelectedTile, "Shadow")), DrawRank(Item(kFirstFarTile)));
    }

    TEST_F(DemoBoardTest, TheButtonPlaysTheScriptAndTheOneAfterItsEndStartsOver) {
        // Select: the tile lifts and shows its mark
        ASSERT_NO_FATAL_FAILURE(Play(1));
        ExpectAt(kSelectedTile, {kSelectedSlot.x, kSelectedSlot.y - kTileLift});
        EXPECT_TRUE(Part(kSelectedTile, "Mark").IsVisible());

        // Discard: it flies to the six columns, and the hand closes up
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        EXPECT_TRUE(_board->IsMoving(kSelectedTile));
        Run(kSecond);
        ExpectAt(kSelectedTile, kEighthNearDiscard);
        ExpectAt(kLastHandTile, kLastOfFourInHand);
        EXPECT_FALSE(Part(kSelectedTile, "Mark").IsVisible());

        // Draw: the top of the wall turns up in the hand
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        EXPECT_TRUE(_board->IsMoving(kTopOfWall));
        Run(kSecond);
        ExpectAt(kTopOfWall, kLastOfFiveInHand);
        EXPECT_TRUE(Part(kTopOfWall, "Face").IsVisible());

        // A tile of the hidden hand comes out of the far seat
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        ASSERT_TRUE(_board->IsMoving(kUnseenTile));
        ExpectAt(kUnseenTile, kFarSeat);
        Run(kSecond);
        ExpectAt(kUnseenTile, kFifthFarDiscard);

        // Threaten: two pieces change their look
        const Color calm = Require(Part(kTarget, "Mark").GetComponent<QuadRendererComponent>())._color;
        ASSERT_NO_FATAL_FAILURE(Play(1));
        EXPECT_TRUE(Part(kAttacker, "Mark").IsVisible());
        EXPECT_TRUE(Part(kTarget, "Mark").IsVisible());
        EXPECT_NE(Require(Part(kTarget, "Mark").GetComponent<QuadRendererComponent>())._color.g, calm.g);

        // Capture: the taken piece stays until the other one is on its square
        const IntrusivePtr<SceneNode> taken(&Item(kTarget));
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        EXPECT_EQ(_board->FindItemNode(kTarget), nullptr);
        EXPECT_TRUE(taken->IsVisible());
        Run(kSecond);
        EXPECT_FALSE(taken->IsVisible());
        ExpectAt(kAttacker, kTargetSquare);
        EXPECT_EQ(_board->GetItemCount(), kDealtItems);

        // Flip: the squares turn round at once
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        EXPECT_FALSE(_board->IsMoving());
        ExpectAt(kAttacker, kAttackerSquare);

        // The ring turns by a slot
        ASSERT_NO_FATAL_FAILURE(Play(1));
        ExpectAt(kFirstChip, kSecondChipSlot);

        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        EXPECT_FALSE(_board->IsMoving()) << "starting over takes no time";
        EXPECT_EQ(_board->FindItemNode(kUnseenTile), nullptr);
        ExpectAt(kSelectedTile, kSelectedSlot);
        ExpectAt(kAttacker, kAttackerSquare);
        ExpectAt(kFirstChip, kFirstChipSlot);
        EXPECT_NE(_board->FindItemNode(kTarget), nullptr);
        ExpectNoErrors();
    }

    TEST_F(DemoBoardTest, TheResetButtonLandsWhatIsInTheAir) {
        ASSERT_NO_FATAL_FAILURE(Play(1));
        ASSERT_NO_FATAL_FAILURE(Press(kStep));
        Update();
        ASSERT_TRUE(_board->IsMoving());

        ASSERT_NO_FATAL_FAILURE(Press(kReset));
        EXPECT_FALSE(_board->IsMoving());
        // The places without what a state that is still on its way out adds
        const Vec3 selected = Require(_board->FindPlacement(kSelectedTile)).position;
        EXPECT_NEAR(selected.x, kSelectedSlot.x, kTolerance);
        EXPECT_NEAR(selected.y, kSelectedSlot.y, kTolerance);
        ExpectAt(kLastHandTile, kLastOfFiveInHand);
        Run(kSecond);
        ExpectAt(kSelectedTile, kSelectedSlot);
        // And the script is at its start again
        ASSERT_NO_FATAL_FAILURE(Play(1));
        ExpectAt(kSelectedTile, {kSelectedSlot.x, kSelectedSlot.y - kTileLift});
        ExpectNoErrors();
    }

    TEST_F(DemoBoardTest, TheScriptGoesOnWhenTheGridOfSquaresIsRenamed) {
        Node("Squares").SetName("Renamed"_intern);
        ASSERT_NO_FATAL_FAILURE(Play(1));
        ExpectAt(kSelectedTile, {kSelectedSlot.x, kSelectedSlot.y - kTileLift});
    }

    TEST_F(DemoBoardTest, ASteadyFrameOfAPlayedBoardAllocatesNothing) {
        ASSERT_NO_FATAL_FAILURE(Play(kMovesOfTheScript));
        Run(kSecond);
        BECore::Tests::ExpectNoAllocations([this] {
            Update();
            Draw();
            Update();
            Draw();
        });
    }

}  // namespace BECore::Demo::Tests
