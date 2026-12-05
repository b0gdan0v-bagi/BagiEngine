// The preview of a board while its scene is edited: the items its zones ask for, what ends them, and that nothing of them reaches a file, a copy, a Play or the game.

#include <BECore/Board/BoardPreview.h>
#include <BECore/Board/BoardSlots.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/RowZoneComponent.h>
#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/ScenePick.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Events/EventsByName.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    namespace {

        constexpr int32_t kHandPreview = 3;

        /// Two rows from their left end, as kBoardNodes, the hand with a preview and the view moving items along both
        constexpr StringView kPreviewBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"><moves>
  <move duration="1" ease="Linear"/>
</moves></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent" previewCount="3" previewFace="Gem"/></components></node>
  <node name="Discard"><components><component type="TransformComponent" x="100" y="200"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

        /// An item that holds a board, whose zone asks for the same item
        constexpr StringView kNestItem = R"(<node name="Nest"><components>
  <component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/><component type="ItemBoardComponent" prefab="Nest"/>
</components><children>
  <node name="Inner"><components><component type="TransformComponent"/><component type="RowZoneComponent" previewCount="1"/></components></node>
</children></node>)";

        /// The items a board has under its node that are to be seen, in tree order: those of its pool that wait are invisible
        Vector<SceneNode*> ShownInstances(const SceneNode& boardNode) {
            const IntrusivePtr<ItemBoardComponent> board = boardNode.GetComponent<ItemBoardComponent>();
            Vector<SceneNode*> instances;
            for (const auto& child : boardNode.GetChildren()) {
                if (board->IsItemNode(*child) && child->IsVisible()) {
                    instances.push_back(child.Get());
                }
            }
            return instances;
        }

        /// A board turned by a right angle clockwise about its place, with a zone of each layout, one with an area alone and one with nothing to outline
        constexpr StringView kTurnedBoardNodes = R"(<node name="Board"><components>
  <component type="TransformComponent" x="400" y="300"><rotation x="0" y="0" z="0.70710677" w="0.70710677"/></component>
  <component type="ItemBoardComponent" prefab="Tile"/>
</components><children>
  <node name="Row"><components><component type="TransformComponent"/><component type="RowZoneComponent" previewCount="2" gapX="3"/></components></node>
  <node name="Grid"><components><component type="TransformComponent" y="50"/><component type="GridZoneComponent" columns="2" rows="2" slotWidth="10" slotHeight="12"/></components></node>
  <node name="Stack"><components><component type="TransformComponent" x="60"/><component type="StackZoneComponent" stepX="2" stepY="-3" previewCount="3"/></components></node>
  <node name="Ring"><components><component type="TransformComponent" x="100" y="100"/><component type="RectComponent" width="80" height="80"/><component type="RingZoneComponent" previewCount="4"/></components></node>
  <node name="Area"><components><component type="TransformComponent" x="200"/><component type="RectComponent" width="40" height="30"/><component type="RowZoneComponent"/></components></node>
  <node name="Bare"><components><component type="TransformComponent" x="250"/><component type="RowZoneComponent"/></components></node>
</children></node>)";

        /// True when the corners are the same points, in the same order
        bool AreSameCorners(const NodeBox::Corners& a, const Array<Vec2, 4>& b, float tolerance) {
            for (size_t i = 0; i < b.size(); ++i) {
                if (std::abs(a[i].x - b[i].x) > tolerance || std::abs(a[i].y - b[i].y) > tolerance) {
                    return false;
                }
            }
            return true;
        }

        String TextOf(const pugi::xml_document& document) {
            StringXmlWriter writer;
            document.save(writer);
            return writer.text;
        }

        void WriteField(IComponent& component, StringView field, const PropertyValue& value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            component.OnPropertyWritten(field);
        }

    }  // namespace

    class ItemBoardPreviewTest : public ItemBoardTestBase {
    protected:
        void SetUp() override {
            ItemBoardTestBase::SetUp();
            _folder.Write("Nest.xml", String(kNestItem));
        }

        void TearDown() override {
            ItemBoardTestBase::TearDown();
            CoreManager::GetTime().Reset();
        }

        StringView GetBoardNodes() const override {
            return kPreviewBoardNodes;
        }

        void Sync(bool editing = true) {
            SyncBoardPreviews(GetScene(), editing);
        }

        /// The SceneConfig the scene was loaded from, after the editor's Save wrote the scene into it
        [[nodiscard]] String Saved() const {
            pugi::xml_document document;
            document.load_string(SceneConfigText(kPreviewBoardNodes).c_str());
            EXPECT_TRUE(WriteSceneToConfig(document.document_element(), GetScene()));
            return TextOf(document);
        }

        [[nodiscard]] static String AsLoaded() {
            pugi::xml_document document;
            document.load_string(SceneConfigText(kPreviewBoardNodes).c_str());
            return TextOf(document);
        }

        [[nodiscard]] RowZoneComponent& Zone(StringView name) const {
            return Require(Node(name).GetComponent<RowZoneComponent>());
        }

        [[nodiscard]] Vector<SceneNode*> Instances() const {
            return ShownInstances(Node("Board"));
        }

        /// The centre of the box of the instance @p at of Instances() in the scene
        void ExpectInstanceAt(size_t at, float x, float y) const {
            const Vector<SceneNode*> instances = Instances();
            ASSERT_LT(at, instances.size());
            const NodeBox box = BoxOf(*instances[at]);
            const Vec2 centre = box.GetBoxToScene().TransformPoint(box.GetSize() * 0.5f);
            EXPECT_NEAR(centre.x, x, kPlaceTolerance) << "instance " << at;
            EXPECT_NEAR(centre.y, y, kPlaceTolerance) << "instance " << at;
        }

    private:
        const EvictProbeSprite _gem{"BoardFace_Gem"};
    };

    TEST_F(ItemBoardPreviewTest, APreviewStandsWhereTheZonesAskAndIsNoViewOfTheBoard) {
        EXPECT_TRUE(Instances().empty()) << "nothing until it is asked for";

        Sync();

        ASSERT_EQ(Instances().size(), static_cast<size_t>(kHandPreview));
        ExpectInstanceAt(0, 105.0f, 50.0f);
        ExpectInstanceAt(2, 125.0f, 50.0f);
        SceneNode& first = *Instances()[0];
        SceneNode& face = Require(FindNodeBelow(first, "Face"));
        EXPECT_EQ(Require(face.GetComponent<SpriteRendererComponent>())._spriteId, "BoardFace_Gem"_intern);
        EXPECT_TRUE(first.IsGenerated());

        // No read of the board answers for it, no ray hits it
        EXPECT_EQ(_board->GetItemCount(), 0u);
        EXPECT_EQ(_board->FindItemNode(1), nullptr);
        EXPECT_FALSE(_board->FindPlacement(1).has_value());
        EXPECT_FALSE(_board->GrabItem(1));
        EXPECT_FALSE(_board->IsMoving());
        size_t visited = 0;
        _board->VisitShownItems([&visited](const BoardItemShown&) { ++visited; });
        EXPECT_EQ(visited, 0u);
        EXPECT_FALSE(_board->HitTest(BoardRay::ThroughScenePoint({105.0f, 50.0f}), 0, [](const BoardHit&) { return true; }).has_value());

        // The pick of the editor goes from any node of an item to the zone it stands in
        EXPECT_EQ(FindPreviewZoneNode(first), &Node("Hand"));
        EXPECT_EQ(FindPreviewZoneNode(face), &Node("Hand"));
        EXPECT_EQ(FindPreviewZoneNode(Node("Hand")), nullptr);
        EXPECT_EQ(FindPreviewZoneNode(Node("Board")), nullptr);
    }

    TEST_F(ItemBoardPreviewTest, APreviewFollowsWhatIsWrittenAndMovedAtTheNextCall) {
        Sync();

        WriteField(Zone("Discard"), "previewCount", PropertyValue(int64_t{2}));
        Sync();
        ASSERT_EQ(Instances().size(), 5u);
        ExpectInstanceAt(3, 105.0f, 200.0f);
        EXPECT_EQ(FindPreviewZoneNode(*Instances()[3]), &Node("Discard"));

        Node("Hand").FindTransform()->SetPosition2D({300.0f, 60.0f});
        Sync();
        ExpectInstanceAt(0, 305.0f, 60.0f);
        EXPECT_FALSE(_board->IsMoving()) << "nothing of a preview travels";

        // The face of a Chip is on its root, so a chip with none is not to be seen
        WriteField(Zone("Discard"), "previewFace", PropertyValue(String("Gem")));
        WriteField(Zone("Discard"), "previewPrefab", PropertyValue(String("Chip")));
        Sync();
        ASSERT_EQ(Instances().size(), 5u);
        EXPECT_EQ(Instances()[4]->GetSourceRef(), "Chip"_intern);
        EXPECT_EQ(Instances()[0]->GetSourceRef(), "Tile"_intern);

        _board->SetPrefab("Chip"_intern);
        Sync();
        EXPECT_EQ(Instances()[0]->GetSourceRef(), "Chip"_intern) << "a zone that names none takes the board's";

        // A zone added at run time, one of a name that is taken and one removed
        auto added = GetScene().CreateNode("Extra"_intern, &Node("Board"));
        added->AddComponent(BECore::New<TransformComponent>());
        auto row = BECore::New<RowZoneComponent>();
        added->AddComponent(row);
        WriteField(*row, "previewCount", PropertyValue(int64_t{1}));
        WriteField(*row, "previewFace", PropertyValue(String("Gem")));
        auto namesake = GetScene().CreateNode("Hand"_intern, &Node("Board"));
        namesake->AddComponent(BECore::New<TransformComponent>());
        auto second = BECore::New<RowZoneComponent>();
        namesake->AddComponent(second);
        WriteField(*second, "previewCount", PropertyValue(int64_t{4}));
        Sync();
        EXPECT_EQ(Instances().size(), 6u);

        Require(added->GetParent()).RemoveChild(added.Get());
        Sync();
        EXPECT_EQ(Instances().size(), 5u);

        WriteField(Zone("Discard"), "previewCount", PropertyValue(int64_t{0}));
        WriteField(Zone("Hand"), "previewCount", PropertyValue(int64_t{0}));
        Sync();
        EXPECT_TRUE(Instances().empty());
    }

    TEST_F(ItemBoardPreviewTest, TheCountOfAFileIsHeldWithinItsLimits) {
        WriteField(Zone("Hand"), "previewCount", PropertyValue(int64_t{-4}));
        EXPECT_EQ(Zone("Hand").GetPreviewCount(), 0);
        WriteField(Zone("Hand"), "previewCount", PropertyValue(int64_t{1000000000}));
        EXPECT_EQ(Zone("Hand").GetPreviewCount(), ItemZoneComponent::kMaxPreviewCount);
    }

    TEST_F(ItemBoardPreviewTest, AShowEndsThePreviewAtOnceAndForGood) {
        size_t arrivals = 0;
        EventSubscriptions subscriptions;
        ASSERT_TRUE(subscriptions.Subscribe(TypedRef::Of(*_board), "itemArrived", [&arrivals](const EventView&) { ++arrivals; }).has_value());
        Sync();

        // Key 1 is one of the preview's too: the item of the view is a new one all the same, and the others do not wait to leave
        Show({MakeBoardItem(1, "Discard"_intern, 0)});

        EXPECT_EQ(_board->GetItemCount(), 1u);
        EXPECT_EQ(Instances().size(), 1u);
        ExpectCentre(1, 105.0f, 200.0f);
        EXPECT_FALSE(_board->IsMoving());
        _board->FinishMoves();
        EXPECT_EQ(arrivals, 0u);

        Sync();
        EXPECT_EQ(Instances().size(), 1u);
        Show({});
        Sync();
        EXPECT_TRUE(Instances().empty()) << "an empty view is a view of the game";
    }

    TEST_F(ItemBoardPreviewTest, APreviewEndsAtAnUpdateAndWhenTheEditingDoes) {
        Sync();

        CoreManager::GetTime().Advance(0.125);
        Update();
        EXPECT_TRUE(Instances().empty());
        EXPECT_FALSE(_board->IsMoving());

        Sync();
        EXPECT_EQ(Instances().size(), static_cast<size_t>(kHandPreview)) << "the game has shown nothing yet";
        Sync(false);
        EXPECT_TRUE(Instances().empty());

        _board->SetEnabled(false);
        Sync();
        EXPECT_TRUE(Instances().empty()) << "a sleeping board shows none";
        _board->SetEnabled(true);
        Sync();
        EXPECT_EQ(Instances().size(), static_cast<size_t>(kHandPreview));
    }

    TEST_F(ItemBoardPreviewTest, NoSaveWritesAPreviewAndNoCopyHoldsOne) {
        ASSERT_EQ(Saved(), AsLoaded());

        Sync();

        EXPECT_EQ(Saved(), AsLoaded());
        const IntrusivePtr<SceneNode> copy = GetScene().DuplicateNode(Node("Board"));
        ASSERT_NE(copy, nullptr);
        Require(copy->GetComponent<ItemBoardComponent>()).UseNodeLoader(MakeDirectoryNodeLoader(_itemFolder));
        EXPECT_TRUE(ShownInstances(*copy).empty());
        Sync();
        EXPECT_EQ(ShownInstances(*copy).size(), static_cast<size_t>(kHandPreview));
        EXPECT_EQ(Instances().size(), static_cast<size_t>(kHandPreview));
    }

    TEST_F(ItemBoardPreviewTest, APlayShowsNothingOfThePreviewAndItsStopBringsItBack) {
        EngineEnvironment::UseSceneManager(_manager);
        CoreManager::GetSceneEditHistory().Clear();
        PlaySession session;
        session.BeginEditing();
        Sync(session.IsEditing());

        session.Play(true);
        CoreManager::GetTime().Advance(0.125);
        Update();

        EXPECT_TRUE(Instances().empty());
        session.Stop();
        _board = Node("Board").GetComponent<ItemBoardComponent>();
        _board->UseNodeLoader(MakeDirectoryNodeLoader(_itemFolder));
        EXPECT_EQ(Node("Board").GetChildren().size(), 2u) << "the zones alone came back";
        EXPECT_EQ(Saved(), AsLoaded());
        Sync(session.IsEditing());
        EXPECT_EQ(Instances().size(), static_cast<size_t>(kHandPreview));

        session.Reset();
        CoreManager::GetSceneEditHistory().Clear();
        EngineEnvironment::UseSceneManager({});
    }

    TEST_F(ItemBoardPreviewTest, APrefabThatCannotBeUsedIsOneError) {
        WriteField(Zone("Hand"), "previewPrefab", PropertyValue(String("Missing")));
        LogRecorder log;

        Sync();
        Sync();
        Sync();
        LogEvent::Flush();

        EXPECT_TRUE(Instances().empty());
        EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Missing'"}), 1u);
        EXPECT_EQ(log.Messages(LogLevel::Error, {}).size(), 1u);
    }

    TEST_F(ItemBoardPreviewTest, ABoardInsideAnItemOfAPreviewShowsNone) {
        WriteField(Zone("Hand"), "previewPrefab", PropertyValue(String("Nest")));

        Sync();
        Sync();

        ASSERT_EQ(Instances().size(), static_cast<size_t>(kHandPreview));
        EXPECT_EQ(Instances()[0]->GetChildren().size(), 1u) << "its zone alone";
    }

    TEST_F(ItemBoardPreviewTest, ACallOverAnUnchangedSceneWritesAndAllocatesNothing) {
        Sync();
        Draw();
        Sync();
        const uint32_t drawLists = GetScene().GetDrawListBuilds();
        const uint64_t worlds = GetScene().GetWorldResolves();

        ExpectNoAllocations([&] {
            for (int32_t i = 0; i < 4; ++i) {
                Sync();
            }
        });

        Draw();
        EXPECT_EQ(GetScene().GetDrawListBuilds(), drawLists);
        EXPECT_EQ(GetScene().GetWorldResolves(), worlds);
    }

    class ItemBoardOutlineTest : public ItemBoardPreviewTest {
    protected:
        StringView GetBoardNodes() const override {
            return kTurnedBoardNodes;
        }

        [[nodiscard]] Vector<BoardOutlineQuad> OutlineOf(StringView node) {
            Vector<BoardOutlineQuad> quads;
            AppendBoardOutlines(Node(node), _zones, quads);
            return quads;
        }

        Vector<BoardZone> _zones;
    };

    TEST_F(ItemBoardOutlineTest, TheSlotsOfAZoneAreOutlinedWhereItsPreviewItemsStand) {
        Sync();

        for (const StringView zone : {StringView("Row"), StringView("Stack"), StringView("Ring")}) {
            const Vector<BoardOutlineQuad> quads = OutlineOf(zone);
            size_t items = 0;
            size_t slot = zone == "Ring" ? 1 : 0;  // the area comes first where there is one
            for (SceneNode* const instance : Instances()) {
                if (FindPreviewZoneNode(*instance) != &Node(zone)) {
                    continue;
                }
                ++items;
                ASSERT_LT(slot, quads.size()) << String(zone).c_str();
                EXPECT_TRUE(AreSameCorners(BoxOf(*instance).GetCorners(), quads[slot].corners, kPlaceTolerance)) << String(zone).c_str() << ", slot " << slot;
                EXPECT_EQ(quads[slot].kind, items == 1 ? BoardOutlineKind::FirstSlot : BoardOutlineKind::Slot) << String(zone).c_str() << ", slot " << slot;
                ++slot;
            }
            EXPECT_GT(items, 1u) << String(zone).c_str();
            EXPECT_EQ(slot, quads.size()) << String(zone).c_str();
        }
        EXPECT_EQ(OutlineOf("Ring")[0].kind, BoardOutlineKind::Area);
    }

    TEST_F(ItemBoardOutlineTest, AZoneWithNoPreviewHasTheSlotsOfAnEmptyOneAndWithoutASizeItsAreaAlone) {
        const Vector<BoardOutlineQuad> grid = OutlineOf("Grid");
        ASSERT_EQ(grid.size(), 4u) << "every declared cell";
        // The cell right of the first, from (10, 50) to (20, 62) of the board, which is turned: x of the board goes down the scene, its y to the left
        EXPECT_TRUE(AreSameCorners({Vec2{350.0f, 310.0f}, Vec2{350.0f, 320.0f}, Vec2{338.0f, 320.0f}, Vec2{338.0f, 310.0f}}, grid[1].corners, kPlaceTolerance));

        const Vector<BoardOutlineQuad> area = OutlineOf("Area");
        ASSERT_EQ(area.size(), 1u);
        EXPECT_EQ(area[0].kind, BoardOutlineKind::Area);
        EXPECT_TRUE(AreSameCorners({Vec2{400.0f, 500.0f}, Vec2{400.0f, 540.0f}, Vec2{370.0f, 540.0f}, Vec2{370.0f, 500.0f}}, area[0].corners, kPlaceTolerance));
        EXPECT_TRUE(OutlineOf("Bare").empty());
    }

    TEST_F(ItemBoardOutlineTest, ABoardStandsForAllItsZonesAndOtherNodesForNothing) {
        Sync();

        size_t ofZones = 0;
        for (const StringView zone : {StringView("Row"), StringView("Grid"), StringView("Stack"), StringView("Ring"), StringView("Area"), StringView("Bare")}) {
            ofZones += OutlineOf(zone).size();
        }
        EXPECT_EQ(OutlineOf("Board").size(), ofZones);
        Vector<BoardOutlineQuad> quads;
        AppendBoardOutlines(*Instances()[0], _zones, quads);
        AppendBoardOutlines(GetScene().GetRootNode(), _zones, quads);
        EXPECT_TRUE(quads.empty());
        EXPECT_TRUE(_zones.empty());

        quads.reserve(ofZones);
        AppendBoardOutlines(Node("Board"), _zones, quads);
        ExpectNoAllocations([&] {
            quads.clear();
            AppendBoardOutlines(Node("Board"), _zones, quads);
        });
    }

    TEST_F(ItemBoardPreviewTest, APickOfAPreviewItemLeadsToItsZone) {
        Sync();
        Draw();

        const ScenePick::Hit hit = ScenePick::PickAt(GetScene(), 115.0f, 50.0f);

        ASSERT_NE(hit.node, nullptr);
        EXPECT_NE(hit.node, &Node("Hand"));
        EXPECT_EQ(FindPreviewZoneNode(*hit.node), &Node("Hand"));
        Vector<SceneNode*> touched;
        ScenePick::PickInRect(GetScene(), 100.0f, 45.0f, 130.0f, 55.0f, touched);
        ASSERT_GT(touched.size(), static_cast<size_t>(kHandPreview));
        for (SceneNode* const node : touched) {
            EXPECT_EQ(FindPreviewZoneNode(*node), &Node("Hand"));
        }
    }

}  // namespace BECore::Tests
