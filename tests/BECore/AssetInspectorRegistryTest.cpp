#include <BECore/AssetInspectorProbe.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>
#include <Widgets/AssetInspector/MaterialAssetInspector.h>
#include <Widgets/AssetInspector/SkeletonAssetInspector.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    class AssetInspectorRegistryTest : public ::testing::Test {
    protected:
        void ForKind(PoolString id, AssetKind kind) {
            _registry.RegisterKind(id, kind, _probes.Factory());
        }

        void ForSuffix(PoolString id, StringView suffix) {
            _registry.RegisterSuffix(id, suffix, _probes.Factory());
        }

        /// The id of the type that takes the file, empty with none
        [[nodiscard]] PoolString TypeOf(StringView path, AssetKind kind) {
            const AssetInspectorType* type = _registry.Find(path, kind);
            return type != nullptr ? type->id : PoolString{};
        }

        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
    };

    TEST_F(AssetInspectorRegistryTest, ASuffixWinsOverTheKindOfTheFile) {
        ForKind("data"_intern, AssetKind::Other);
        ForSuffix("deck"_intern, ".deck.json");

        EXPECT_EQ(TypeOf("assets/cards.deck.json", AssetKind::Other), "deck"_intern);
        EXPECT_EQ(TypeOf("assets/cards.json", AssetKind::Other), "data"_intern);
        EXPECT_NE(TypeOf("assets/board.png", AssetKind::Texture), "data"_intern);
    }

    TEST_F(AssetInspectorRegistryTest, TheLongestSuffixOfTheFileNameWinsWhateverTheCaseOfItsLetters) {
        ForSuffix("deck"_intern, ".deck.json");
        ForSuffix("starter"_intern, ".starter.deck.json");

        EXPECT_EQ(TypeOf("assets/red.Starter.Deck.JSON", AssetKind::Other), "starter"_intern);
        EXPECT_EQ(TypeOf("assets/red.DECK.json", AssetKind::Other), "deck"_intern);
        // The folder is no part of the name
        EXPECT_TRUE(TypeOf("assets/a.deck.json/b.json", AssetKind::Other).Empty());
    }

    TEST_F(AssetInspectorRegistryTest, ALaterRegistrationForTheSameFilesReplacesTheEarlier) {
        ForKind("first"_intern, AssetKind::Other);
        ForKind("second"_intern, AssetKind::Other);
        ForSuffix("deck"_intern, ".deck.json");
        ForSuffix("better"_intern, ".DECK.json");

        EXPECT_EQ(TypeOf("assets/cards.json", AssetKind::Other), "second"_intern);
        EXPECT_EQ(TypeOf("assets/cards.deck.json", AssetKind::Other), "better"_intern);
    }

    TEST_F(AssetInspectorRegistryTest, ASuffixOfAnUnknownExtensionMakesTheBrowserListItsFiles) {
        const String extension = Format(".{}", FreshText("probedeck"));
        const String file = Format("assets/cards{}", extension);
        ASSERT_EQ(AssetKindOfName(file), AssetKind::None);

        ForSuffix("deck"_intern, extension);

        EXPECT_EQ(AssetKindOfName(file), AssetKind::Other);
        EXPECT_EQ(TypeOf(file, AssetKind::Other), "deck"_intern);
    }

    TEST_F(AssetInspectorRegistryTest, AMaterialFileHasItsWindowUnderEveryKind) {
        EXPECT_EQ(TypeOf("assets/water.material.xml", AssetKind::Other), MaterialAssetInspector::kId);
        EXPECT_EQ(TypeOf("config/water.material.xml", AssetKind::Node), MaterialAssetInspector::kId);
    }

    TEST_F(AssetInspectorRegistryTest, TheBuiltInSkeletonWindowTakesTheSuffixAndNotEveryXmlFile) {
        EXPECT_EQ(TypeOf("assets/hero.skeleton.xml", AssetKind::Other), SkeletonAssetInspector::kId);
        EXPECT_EQ(TypeOf("config/hero.skeleton.xml", AssetKind::Config), SkeletonAssetInspector::kId);
        EXPECT_TRUE(TypeOf("assets/hero.xml", AssetKind::Other).Empty());
        // A binary skeleton is not registered: its extension would list every binary file
        EXPECT_TRUE(TypeOf("assets/hero.skeleton.bin", AssetKind::None).Empty());
        EXPECT_EQ(AssetKindOfName("assets/hero.skeleton.bin"), AssetKind::None);

        // A game's registration of the same suffix replaces the engine's
        ForSuffix("mine"_intern, ".skeleton.xml");
        EXPECT_EQ(TypeOf("assets/hero.skeleton.xml", AssetKind::Other), "mine"_intern);
    }

}  // namespace BECore::Tests
