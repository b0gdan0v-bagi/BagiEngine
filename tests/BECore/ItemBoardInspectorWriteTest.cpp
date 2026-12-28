// The writes of the inspector's generic editor into the components of a board: it sets a field past the setters and tells a component that wants to hear of it.

#include <BECore/Board/BoardPreview.h>
#include <BECore/Board/ItemGesturesComponent.h>
#include <BECore/Board/RowZoneComponent.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/ItemBoardTestSupport.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <Common/EvictProbe.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A board with gestures and a row from its left end that previews two tiles
        constexpr StringView kInspectedBoardNodes = R"(<node name="Board"><components><component type="ItemBoardComponent" prefab="Tile"/>
  <component type="ItemGesturesComponent"><rules><rule gesture="Tap" from="Hand" action="gesture.inspected"/></rules></component></components><children>
  <node name="Hand"><components><component type="TransformComponent" x="100" y="50"/><component type="RowZoneComponent" previewCount="2" previewFace="Gem"/></components></node>
</children></node>)";

        /// As the inspector writes: a component that does not ask to be told hears nothing
        void InspectorWrite(IComponent& component, StringView field, const PropertyValue& value) {
            ASSERT_TRUE(SetProperty(TypedRef::Of(component), field, value, {.allowInterning = true}).has_value()) << String(field).c_str();
            if (component.WantsInspectorWrites()) {
                component.OnPropertyWritten({});
            }
        }

    }  // namespace

    class ItemBoardInspectorWriteTest : public ItemBoardTestBase {
    protected:
        [[nodiscard]] StringView GetBoardNodes() const override {
            return kInspectedBoardNodes;
        }

        void Sync() {
            SyncBoardPreviews(GetScene(), true);
        }

        /// The preview items to be seen, in tree order
        [[nodiscard]] Vector<SceneNode*> Previewed() const {
            Vector<SceneNode*> items;
            for (const auto& child : Node("Board").GetChildren()) {
                if (_board->IsItemNode(*child) && child->IsVisible()) {
                    items.push_back(child.Get());
                }
            }
            return items;
        }

        [[nodiscard]] static SpriteRendererComponent& FaceSpriteOf(SceneNode& item) {
            return Require(Require(FindNodeBelow(item, "Face")).GetComponent<SpriteRendererComponent>().Get());
        }

        const EvictProbeSprite _gem{"BoardFace_Gem"};
        const EvictProbeSprite _otherGem{"BoardOther_Gem"};
    };

    TEST_F(ItemBoardInspectorWriteTest, ALayoutFieldOfAZoneMovesThePreviewItems) {
        Sync();
        ASSERT_EQ(Previewed().size(), 2u);

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(Require(Node("Hand").GetComponent<RowZoneComponent>().Get()), "gapX", PropertyValue(5.0)));
        Sync();

        const NodeBox box = BoxOf(*At(Previewed(), 1));
        EXPECT_NEAR(box.GetBoxToScene().TransformPoint(box.GetSize() * 0.5f).x, 120.0f, kPlaceTolerance);
    }

    TEST_F(ItemBoardInspectorWriteTest, AnotherPrefabOfTheBoardMakesThePreviewItemsAnew) {
        Sync();

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(*_board, "prefab", PropertyValue(String("Chip"))));
        Sync();

        ASSERT_EQ(Previewed().size(), 2u);
        for (const SceneNode* item : Previewed()) {
            EXPECT_EQ(item->GetName(), "Chip"_intern);
        }
    }

    TEST_F(ItemBoardInspectorWriteTest, ANewRuleHasItsActionInTheLibrary) {
        ItemGesturesComponent& gestures = Require(Node("Board").GetComponent<ItemGesturesComponent>().Get());

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(gestures, "rules[0].action", PropertyValue(String("gesture.inspectorWritten"))));

        EXPECT_TRUE(CoreManager::GetActionsLibrary().Contains("gesture.inspectorWritten"_intern));
    }

    TEST_F(ItemBoardInspectorWriteTest, ANewSpritePrefixChangesTheShownFace) {
        Show({MakeBoardItem(1, "Hand"_intern, 0, "Gem"_intern)});
        SceneNode& face = Require(FindNodeBelow(ItemNode(1), "Face"));

        ASSERT_NO_FATAL_FAILURE(InspectorWrite(Require(face.GetComponent<ItemFaceComponent>().Get()), "spritePrefix", PropertyValue(String("BoardOther_"))));

        EXPECT_EQ(FaceSpriteOf(ItemNode(1))._spriteId, "BoardOther_Gem"_intern);
    }

}  // namespace BECore::Tests
