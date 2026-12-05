#include <BECore/Board/GridZoneComponent.h>
#include <BECore/Board/ItemBoardComponent.h>
#include <BECore/Board/RowZoneComponent.h>
#include <BECore/Board/StackZoneComponent.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/ItemBoardTestTypes.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Components/RectComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/AllocCheck.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        IntrusivePtr<TransformComponent> MakeTransform(Vec2 position, float degrees = 0.0f, Vec2 scale = {1.0f, 1.0f}) {
            auto transform = BECore::New<TransformComponent>();
            transform->SetPosition2D(position);
            transform->SetRotationDegrees(degrees);
            transform->SetScale2D(scale);
            return transform;
        }

        /// Writes a field of @p component by name, as the control API and an editor do
        void WriteField(IComponent& component, StringView field, const PropertyValue& value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            component.OnPropertyWritten(field);
        }

    }  // namespace

    class ItemBoardTest : public ItemBoardTestBase {
    protected:
        /// A zone of @p TZone on a new node @p name under @p parent
        template <typename TZone>
        TZone& AddZone(PoolString name, SceneNode& parent, IntrusivePtr<TransformComponent> transform) {
            auto node = GetScene().CreateNode(name, &parent);
            node->AddComponent(std::move(transform));
            auto zone = BECore::New<TZone>();
            node->AddComponent(zone);
            return *zone;
        }

        /// The corners of the item of @p key are where the zone of @p zoneName, as the node it is, puts the box of size @p size about @p centre of its own box space
        void ExpectInZone(uint32_t key, StringView zoneName, Vec2 centre, Vec2 size = {10.0f, 20.0f}) const {
            const Affine2D zoneToScene = BoxOf(Node(zoneName)).GetBoxToScene();
            const NodeBox::Corners actual = BoxOf(ItemNode(key)).GetCorners();
            const Vec2 half = size * 0.5f;
            const Array<Vec2, 4> offsets{Vec2{-half.x, -half.y}, Vec2{half.x, -half.y}, Vec2{half.x, half.y}, Vec2{-half.x, half.y}};
            for (size_t i = 0; i < offsets.size(); ++i) {
                const Vec2 expected = zoneToScene.TransformPoint(centre + offsets[i]);
                EXPECT_NEAR(actual[i].x, expected.x, kPlaceTolerance) << "item " << key << ", corner " << i;
                EXPECT_NEAR(actual[i].y, expected.y, kPlaceTolerance) << "item " << key << ", corner " << i;
            }
        }

        [[nodiscard]] int32_t RankOf(uint32_t key) const {
            return GetScene().GetDrawRank(ItemNode(key));
        }

        /// The corners of the quads drawn, in draw order
        [[nodiscard]] Vector<Vec2> DrawnCorners() {
            Draw();
            Vector<Vec2> corners;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Rect) {
                    corners.push_back({call.rect.x, call.rect.y});
                }
            }
            return corners;
        }

        /// The node of the face of a Tile
        [[nodiscard]] SceneNode& FaceOf(uint32_t key) const {
            return Require(FindNodeBelow(ItemNode(key), "Face"));
        }

        [[nodiscard]] static SpriteRendererComponent& SpriteOf(const SceneNode& node) {
            return Require(node.GetComponent<SpriteRendererComponent>());
        }

        [[nodiscard]] size_t DrawnPictures(const EvictProbeSprite& sprite) {
            Draw();
            const IntrusivePtr<IResource> texture = sprite.Cached();
            return static_cast<size_t>(
                eastl::count_if(_renderer->calls.begin(), _renderer->calls.end(), [&texture](const DrawCall& call) { return call.texture != nullptr && call.texture == texture.Get(); }));
        }
    };

    TEST_F(ItemBoardTest, TheItemsOfTheViewStandInTheSlotsOfTheirZonesAndFollowTheNextView) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});

        EXPECT_EQ(_board->GetItemCount(), 2u);
        ExpectCentre(1, 105.0f, 50.0f);
        ExpectCentre(2, 115.0f, 50.0f);
        EXPECT_EQ(ItemNode(1).GetParent(), &Node("Board"));
        EXPECT_TRUE(ItemNode(1).IsGenerated());
        const IntrusivePtr<SceneNode> first(&ItemNode(1));
        const IntrusivePtr<SceneNode> second(&ItemNode(2));
        const ItemHandle firstHandle = _board->FindItem(1);
        const ItemHandle secondHandle = _board->FindItem(2);

        // 1 moves, 2 goes and 3 comes
        Show({MakeBoardItem(1, "Discard"_intern, 2), MakeBoardItem(3, "Hand"_intern, 0)});

        EXPECT_EQ(_board->GetItemCount(), 2u);
        ExpectCentre(1, 125.0f, 200.0f);
        ExpectCentre(3, 105.0f, 50.0f);
        EXPECT_EQ(&ItemNode(1), first.Get());
        EXPECT_EQ(_board->FindItem(1), firstHandle);
        EXPECT_EQ(&ItemNode(3), second.Get()) << "the instance that was left serves the new key";
        EXPECT_NE(_board->FindItem(3), secondHandle);
        EXPECT_EQ(_board->FindItem(2), ItemHandle{});
        EXPECT_EQ(_board->FindItemNode(2), nullptr);
        EXPECT_FALSE(_board->FindPlacement(2).has_value());
        const ItemPlacement placement = Require(_board->FindPlacement(1));
        EXPECT_EQ(placement.position, (Vec3{125.0f, 200.0f, 0.0f}));

        Show({});

        EXPECT_EQ(_board->GetItemCount(), 0u);
        EXPECT_FALSE(first->IsVisible());
        EXPECT_FALSE(second->IsVisible());
    }

    TEST_F(ItemBoardTest, AnItemThatNamesAnotherPrefabIsSwappedAndKeepsItsPlace) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});
        const IntrusivePtr<SceneNode> tile(&ItemNode(1));

        Show({MakeBoardItem(1, "Hand"_intern, 0, {}, "Corner"_intern)});

        EXPECT_EQ(ItemNode(1).GetSourceRef(), "Corner"_intern);
        EXPECT_FALSE(tile->IsVisible());
        ExpectCentre(1, 105.0f, 50.0f);

        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        EXPECT_EQ(&ItemNode(1), tile.Get());
        EXPECT_TRUE(tile->IsVisible());
    }

    TEST_F(ItemBoardTest, TheZonesPlaceItsItemsWhereverTheNodesBetweenItAndTheBoardPutIt) {
        auto group = GetScene().CreateNode("Group"_intern, &Node("Board"));
        group->AddComponent(MakeTransform({100.0f, 100.0f}, 90.0f, {2.0f, 2.0f}));
        AddZone<RowZoneComponent>("Turned"_intern, *group, MakeTransform({3.0f, 0.0f}));
        auto& boxed = AddZone<RowZoneComponent>("Boxed"_intern, Node("Board"), MakeTransform({200.0f, 100.0f}, 180.0f));
        auto rect = BECore::New<RectComponent>();
        rect->SetSize({100.0f, 40.0f});
        boxed.GetNode().AddComponent(rect);
        AddZone<RowZoneComponent>("Mirrored"_intern, Node("Board"), MakeTransform({300.0f, 100.0f}, 30.0f, {-1.0f, 1.0f}));

        // The pivot of Corner is its top left corner and the file turns it into nothing a board keeps; a Tile turns about its middle
        Show({MakeBoardItem(1, "Turned"_intern, 0), MakeBoardItem(2, "Turned"_intern, 1, {}, "Corner"_intern), MakeBoardItem(3, "Boxed"_intern, 0, {}, "Corner"_intern),
              MakeBoardItem(4, "Mirrored"_intern, 1)});

        // The slot (5, 0) of the zone, 3 along in the group, doubled and turned a quarter
        ExpectCentre(1, 100.0f, 116.0f);
        ExpectInZone(1, "Turned", {5.0f, 0.0f});
        ExpectInZone(2, "Turned", {15.0f, 0.0f});
        ExpectInZone(3, "Boxed", {5.0f, 20.0f});
        ExpectCentre(4, 287.01f, 92.5f);
        EXPECT_NEAR(ItemNode(1).FindTransform()->GetRotationDegrees(), 90.0f, kPlaceTolerance);

        // A board that moves takes its items with it and rewrites none of them
        const Vec3 local = ItemNode(1).FindTransform()->GetPosition();
        Node("Board").AddComponent(MakeTransform({10.0f, 20.0f}));
        Show({MakeBoardItem(1, "Turned"_intern, 0)});

        ExpectCentre(1, 110.0f, 136.0f);
        EXPECT_EQ(ItemNode(1).FindTransform()->GetPosition(), local);
    }

    TEST_F(ItemBoardTest, TheHeightsAndTheSlotSizeOfAZoneReachTheItem) {
        auto transform = MakeTransform({0.0f, 0.0f});
        transform->SetPosition({400.0f, 300.0f, 5.0f});
        auto& stack = AddZone<StackZoneComponent>("Wall"_intern, Node("Board"), transform);
        stack.SetStep({0.0f, -1.0f, 2.0f});
        stack.SetSlotSize({20.0f, 40.0f});

        Show({MakeBoardItem(1, "Wall"_intern, 2)});

        ExpectCentre(1, 400.0f, 298.0f);
        EXPECT_FLOAT_EQ(ItemNode(1).FindTransform()->GetPosition().z, 9.0f);
        EXPECT_EQ(ItemNode(1).FindTransform()->GetScale2D(), (Vec2{2.0f, 2.0f}));
    }

    TEST_F(ItemBoardTest, ItemsAreDrawnInTheOrderOfTheirZonesAndSlotsOverTheirShadows) {
        Show({MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1), MakeBoardItem(3, "Hand"_intern, 0)});

        // The shadows, a layer under, then the tiles; each pass the hand before the discard, the order of their nodes
        EXPECT_EQ(DrawnCorners(), (Vector<Vec2>{{101.0f, 41.0f}, {111.0f, 41.0f}, {101.0f, 191.0f}, {100.0f, 40.0f}, {110.0f, 40.0f}, {100.0f, 190.0f}}));

        // The order of the slots is the layout's own: this one draws slot 0 on top
        AddZone<DiagonalTestZoneComponent>("Fan"_intern, Node("Board"), MakeTransform({300.0f, 300.0f}));
        Show({MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(4, "Fan"_intern, 0), MakeBoardItem(5, "Fan"_intern, 1)});
        Draw();

        EXPECT_LT(RankOf(1), RankOf(5));
        EXPECT_LT(RankOf(5), RankOf(4));
        EXPECT_EQ(Require(_board->FindPlacement(4)).order, 1);

        // A zone moved ahead of another in the tree takes its items under with the next view
        ASSERT_TRUE(GetScene().MoveNode(Node("Fan"), &Node("Board"), 0));
        Show({MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(4, "Fan"_intern, 0), MakeBoardItem(5, "Fan"_intern, 1)});

        EXPECT_LT(RankOf(4), RankOf(1));
        EXPECT_LT(RankOf(5), RankOf(4));
    }

    TEST_F(ItemBoardTest, AnItemTheBoardCannotShowIsReportedOnceAndTheRestIsShown) {
        LogRecorder log;
        const BoardView view = MakeBoardView({MakeBoardItem(0, "Hand"_intern, 0), MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(1, "Discard"_intern, 0), MakeBoardItem(2, "Nowhere"_intern, 0),
                                              MakeBoardItem(3, "Hand"_intern, 1, {}, "Missing"_intern), MakeBoardItem(4, "Hand"_intern, 2, {}, "Unplaced"_intern),
                                              MakeBoardItem(5, "Hand"_intern, 3, {}, "Unplaced"_intern), MakeBoardItem(6, "Hand"_intern, 4)});

        _board->Show(view);
        _board->Show(view);
        LogEvent::Flush();

        EXPECT_EQ(_board->GetItemCount(), 2u);
        ExpectCentre(1, 105.0f, 50.0f);
        ExpectCentre(6, 145.0f, 50.0f);
        EXPECT_EQ(log.Count(LogLevel::Error, {"key 0"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"key 1", "twice"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"no zone 'Nowhere'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Item prefab 'Missing'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"'Unplaced'", "TransformComponent"}), 1u);
        EXPECT_EQ(log.Messages(LogLevel::Error, {}).size(), 5u);
    }

    TEST_F(ItemBoardTest, ABoardAddedAboveZonesShowsTheViewItWasGivenBefore) {
        auto node = GetScene().CreateNode("Late"_intern);
        AddZone<RowZoneComponent>("Row"_intern, *node, MakeTransform({500.0f, 500.0f}));
        auto board = BECore::New<ItemBoardComponent>();
        board->UseNodeLoader(MakeDirectoryNodeLoader(_itemFolder));
        board->SetPrefab("Tile"_intern);
        board->Show(MakeBoardView({MakeBoardItem(1, "Row"_intern, 0)}));
        EXPECT_EQ(board->GetItemCount(), 0u);

        node->AddComponent(board);

        EXPECT_EQ(Require(board->FindPlacement(1)).position, (Vec3{505.0f, 500.0f, 0.0f}));
    }

    TEST_F(ItemBoardTest, ABoardThatEntersTheSceneWithAViewMakesEveryItemOnce) {
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(R"(<node name="Loaded"><components><component type="ItemBoardComponent" prefab="Corner"/></components><children>
  <node name="Row"><components><component type="TransformComponent" x="500" y="500"/><component type="RowZoneComponent"/></components></node>
</children></node>)"));
        const IntrusivePtr<SceneNode> node = DeserializeNode(document.document_element(), "test");
        ASSERT_NE(node, nullptr);
        auto board = node->GetComponent<ItemBoardComponent>();
        ASSERT_NE(board, nullptr);
        board->UseNodeLoader(MakeDirectoryNodeLoader(_itemFolder));
        board->Show(MakeBoardView({MakeBoardItem(1, "Row"_intern, 0), MakeBoardItem(2, "Row"_intern, 1)}));

        // The board is attached while its own children are being walked
        ASSERT_TRUE(GetScene().InsertNode(node));

        ASSERT_EQ(board->GetItemCount(), 2u);
        ASSERT_EQ(node->GetChildren().size(), 3u);
        for (const uint32_t key : {1u, 2u}) {
            const SceneNode& item = Require(board->FindItemNode(key));
            EXPECT_EQ(Require(item.GetComponent<AttachCountTestComponent>()).attaches, 1);
        }
        EXPECT_EQ(Require(board->FindPlacement(2)).position, (Vec3{515.0f, 500.0f, 0.0f}));
    }

    TEST_F(ItemBoardTest, AViewPublishedFromAnUpdateHandlerIsShownAtOnce) {
        auto game = BECore::New<ShowOnUpdateTestComponent>();
        GetScene().CreateNode("Game"_intern)->AddComponent(game);
        game->ShowAtTheNextUpdate(*_board, MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0)}));

        Update();

        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardTest, TheZonesOfABoardBelowAreItsOwnAndAZoneThatLeftIsNone) {
        auto inner = GetScene().CreateNode("Inner"_intern, &Node("Board"));
        inner->AddComponent(BECore::New<ItemBoardComponent>());
        AddZone<RowZoneComponent>("InnerRow"_intern, *inner, MakeTransform({0.0f, 0.0f}));
        const IntrusivePtr<SceneNode> discard(&Node("Discard"));
        Node("Board").RemoveChild(discard.Get());
        LogRecorder log;

        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "InnerRow"_intern, 0), MakeBoardItem(3, "Discard"_intern, 0)});
        LogEvent::Flush();

        EXPECT_EQ(_board->GetItemCount(), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"no zone 'InnerRow'"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Error, {"no zone 'Discard'"}), 1u);
    }

    TEST_F(ItemBoardTest, TheSameViewAgainChangesNothing) {
        const BoardView view = MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Discard"_intern, 3), MakeBoardItem(3, "Hand"_intern, 1, {}, "Corner"_intern)});
        _board->Show(view);
        Draw();
        const uint32_t builds = GetScene().GetDrawListBuilds();
        const uint64_t resolves = GetScene().GetWorldResolves();

        _board->Show(view);
        Draw();

        EXPECT_EQ(GetScene().GetDrawListBuilds(), builds);
        EXPECT_EQ(GetScene().GetWorldResolves(), resolves);
    }

    TEST_F(ItemBoardTest, AWarmBoardShowsMovesAndComingItemsWithoutAllocating) {
        const BoardView before = MakeBoardView({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1), MakeBoardItem(3, "Discard"_intern, 0)});
        const BoardView moved = MakeBoardView({MakeBoardItem(1, "Discard"_intern, 1), MakeBoardItem(2, "Hand"_intern, 0), MakeBoardItem(3, "Discard"_intern, 0)});
        const BoardView other = MakeBoardView({MakeBoardItem(2, "Hand"_intern, 0), MakeBoardItem(4, "Discard"_intern, 0)});
        for (int round = 0; round < 2; ++round) {
            for (const BoardView* view : {&before, &moved, &other}) {
                _board->Show(*view);
                Draw();
            }
        }
        _board->Show(before);

        ExpectNoAllocations([&] {
            _board->Show(moved);
            _board->Show(other);
            _board->Show(before);
        });
        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardTest, AnItemShowsTheSpriteOfItsFaceAndNothingForAnEmptyOne) {
        const EvictProbeSprite ace("BoardFace_A");
        const EvictProbeSprite king("BoardFace_K");

        Show({MakeBoardItem(1, "Hand"_intern, 0, "A"_intern), MakeBoardItem(2, "Hand"_intern, 1)});

        EXPECT_EQ(SpriteOf(FaceOf(1))._spriteId, ace.Name());
        EXPECT_TRUE(FaceOf(1).IsVisible());
        EXPECT_FALSE(FaceOf(2).IsVisible());
        EXPECT_TRUE(ItemNode(2).IsVisible()) << "the back is drawn";
        EXPECT_EQ(DrawnPictures(ace), 1u);

        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1, "K"_intern)});

        EXPECT_FALSE(FaceOf(1).IsVisible());
        EXPECT_TRUE(SpriteOf(FaceOf(1))._spriteId.Empty()) << "a face that is hidden is not left in the scene";
        EXPECT_FALSE(SpriteOf(FaceOf(1)).GetTexture());
        EXPECT_EQ(DrawnPictures(ace), 0u);
        EXPECT_EQ(DrawnPictures(king), 1u);
    }

    TEST_F(ItemBoardTest, AnInstanceUsedAgainCarriesNothingOfTheFormerItem) {
        const EvictProbeSprite ace("BoardFace_A");
        Show({MakeBoardItem(1, "Hand"_intern, 0, "A"_intern)});
        const IntrusivePtr<SceneNode> instance(&ItemNode(1));

        Show({});
        Show({MakeBoardItem(2, "Discard"_intern, 0)});

        ASSERT_EQ(&ItemNode(2), instance.Get());
        EXPECT_FALSE(FaceOf(2).IsVisible());
        EXPECT_TRUE(SpriteOf(FaceOf(2))._spriteId.Empty());
        ExpectCentre(2, 105.0f, 200.0f);

        Show({MakeBoardItem(1, "Hand"_intern, 0, "A"_intern)});
        LogRecorder log;
        // A face the library has no sprite of shows no picture, not the one before
        Show({MakeBoardItem(1, "Hand"_intern, 0, "Unknown"_intern)});
        LogEvent::Flush();

        EXPECT_FALSE(SpriteOf(FaceOf(1)).GetTexture());
        EXPECT_EQ(log.Count(LogLevel::Error, {"BoardFace_Unknown"}), 1u);
    }

    TEST_F(ItemBoardTest, AFaceOnTheRootOfAnItemHidesTheWholeItem) {
        const EvictProbeSprite ace("BoardFace_A");

        Show({MakeBoardItem(1, "Hand"_intern, 0, {}, "Chip"_intern)});
        EXPECT_FALSE(ItemNode(1).IsVisible());

        Show({MakeBoardItem(1, "Hand"_intern, 0, "A"_intern, "Chip"_intern)});
        EXPECT_TRUE(ItemNode(1).IsVisible());
        EXPECT_EQ(DrawnPictures(ace), 1u);
    }

    TEST_F(ItemBoardTest, AWrittenSpritePrefixShowsTheFaceAnew) {
        const EvictProbeSprite ace("BoardFace_A");
        const EvictProbeSprite other("BoardOtherFace_A");
        Show({MakeBoardItem(1, "Hand"_intern, 0, "A"_intern)});

        WriteField(Require(FaceOf(1).GetComponent<ItemFaceComponent>()), "spritePrefix", String("BoardOtherFace_"));

        EXPECT_EQ(SpriteOf(FaceOf(1))._spriteId, other.Name());
        EXPECT_EQ(DrawnPictures(other), 1u);
    }

    TEST_F(ItemBoardTest, AnEditOfAZoneReachesItsItemsAtTheNextUpdate) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
        Update();
        SceneNode& hand = Node("Hand");

        hand.FindTransform()->SetPosition2D({200.0f, 60.0f});
        ExpectCentre(2, 115.0f, 50.0f);
        Update();
        ExpectCentre(1, 205.0f, 60.0f);
        ExpectCentre(2, 215.0f, 60.0f);

        // A box too narrow for the row, then one with a height
        auto rect = BECore::New<RectComponent>();
        rect->SetSize({15.0f, 0.0f});
        hand.AddComponent(rect);
        Update();
        ExpectCentre(2, 210.0f, 60.0f);
        rect->SetSize({0.0f, 40.0f});
        Update();
        ExpectCentre(2, 215.0f, 80.0f);

        WriteField(Require(hand.GetComponent<RowZoneComponent>()), "gapX", 4.0);
        Update();
        ExpectCentre(2, 219.0f, 80.0f);
    }

    TEST_F(ItemBoardTest, TheItemsOfAZoneThatIsGoneWaitForOne) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Pile"_intern, 0)});
        const IntrusivePtr<SceneNode> first(&ItemNode(1));

        Node("Hand").RemoveComponent(PoolString::Intern(RowZoneComponent::GetStaticTypeName()));
        Update();

        EXPECT_EQ(_board->GetItemCount(), 0u);
        EXPECT_FALSE(first->IsVisible());

        // A zone added to the node again, and one that was moved in from outside the board
        Node("Hand").AddComponent(BECore::New<RowZoneComponent>());
        auto pile = GetScene().CreateNode("Pile"_intern);
        pile->AddComponent(MakeTransform({600.0f, 100.0f}));
        pile->AddComponent(BECore::New<RowZoneComponent>());
        ASSERT_TRUE(GetScene().MoveNode(*pile, &Node("Board")));
        Update();

        EXPECT_EQ(_board->GetItemCount(), 2u);
        ExpectCentre(1, 105.0f, 50.0f);
        ExpectCentre(2, 605.0f, 100.0f);

        const IntrusivePtr<SceneNode> second(&ItemNode(2));
        Node("Board").RemoveChild(pile.Get());
        Update();

        EXPECT_EQ(_board->GetItemCount(), 1u);
        EXPECT_FALSE(second->IsVisible());
    }

    TEST_F(ItemBoardTest, AnItemNodeTakenFromTheBoardIsForgottenAndMadeAnew) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
        const IntrusivePtr<SceneNode> removed(&ItemNode(1));
        const IntrusivePtr<SceneNode> moved(&ItemNode(2));

        Node("Board").RemoveChild(removed.Get());
        ASSERT_TRUE(GetScene().MoveNode(*moved, &GetScene().GetRootNode()));
        EXPECT_EQ(_board->FindItemNode(1), nullptr);
        Update();

        EXPECT_NE(&ItemNode(1), removed.Get());
        EXPECT_NE(&ItemNode(2), moved.Get());
        ExpectCentre(1, 105.0f, 50.0f);
        ExpectCentre(2, 115.0f, 50.0f);
        EXPECT_EQ(removed->GetRefCount(), 1) << "the board let it go";
        EXPECT_TRUE(moved->IsVisible()) << "it is not the board's to hide any more";
    }

    TEST_F(ItemBoardTest, ASleepingBoardHidesItsItemsAndAWokenOneShowsThemWhereTheyAreNow) {
        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        _board->SetEnabled(false);
        EXPECT_TRUE(DrawnCorners().empty());

        Show({MakeBoardItem(1, "Hand"_intern, 1), MakeBoardItem(2, "Discard"_intern, 0)});
        Node("Discard").FindTransform()->SetPosition2D({100.0f, 300.0f});
        Update();
        EXPECT_TRUE(DrawnCorners().empty());

        _board->SetEnabled(true);

        EXPECT_TRUE(ItemNode(1).IsVisible());
        ExpectCentre(1, 115.0f, 50.0f);
        ExpectCentre(2, 105.0f, 300.0f);
    }

    TEST_F(ItemBoardTest, AWrittenPrefabOfTheBoardMakesTheItemsAnew) {
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1, {}, "Tile"_intern)});
        const IntrusivePtr<SceneNode> own(&ItemNode(2));

        WriteField(*_board, "prefab", String("Corner"));

        EXPECT_EQ(ItemNode(1).GetSourceRef(), "Corner"_intern);
        EXPECT_EQ(&ItemNode(2), own.Get()) << "it names its own";
        ExpectCentre(1, 105.0f, 50.0f);
    }

    TEST_F(ItemBoardTest, ASaveWritesNoItemAndACopyOfTheBoardHoldsNone) {
        const String authored = AuthoredNodesText(GetScene().GetRootNode());
        Show({MakeBoardItem(1, "Hand"_intern, 0), MakeBoardItem(2, "Hand"_intern, 1)});
        Show({MakeBoardItem(1, "Hand"_intern, 0)});

        EXPECT_EQ(AuthoredNodesText(GetScene().GetRootNode()), authored);
        const IntrusivePtr<SceneNode> copy = GetScene().DuplicateNode(Node("Board"));

        ASSERT_NE(copy, nullptr);
        EXPECT_EQ(TreeOf(*copy), "Hand Discard");
        EXPECT_EQ(Require(copy->GetComponent<ItemBoardComponent>()).GetItemCount(), 0u);
    }

    TEST_F(ItemBoardTest, AnUpdateOfAnUnchangedBoardWritesAndAllocatesNothing) {
        Show({MakeBoardItem(1, "Hand"_intern, 0, "A"_intern, "Chip"_intern), MakeBoardItem(2, "Discard"_intern, 0)});
        const EvictProbeSprite ace("BoardFace_A");
        Update();
        Draw();
        const uint32_t builds = GetScene().GetDrawListBuilds();
        const uint64_t resolves = GetScene().GetWorldResolves();

        Update();
        Update();
        Draw();

        EXPECT_EQ(GetScene().GetDrawListBuilds(), builds);
        EXPECT_EQ(GetScene().GetWorldResolves(), resolves);
        // A zone that is dragged: its items are placed again, within what is there already
        TransformComponent& hand = *Node("Hand").FindTransform();
        hand.SetPosition2D({101.0f, 50.0f});
        Update();
        ExpectNoAllocations([&] {
            Update();
            hand.SetPosition2D({102.0f, 50.0f});
            Update();
        });
    }

}  // namespace BECore::Tests
