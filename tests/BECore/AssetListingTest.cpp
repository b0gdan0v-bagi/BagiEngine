#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScratchScopeFixture.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/sort.h>
#include <Widgets/AssetBrowser/AssetListing.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPicture = "assets/textures/hero.png";

        SpriteEntry SpriteOf(StringView name, StringView texture) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(texture);
            return entry;
        }

    }  // namespace

    /// The listing of a game over an engine layer, with one file of each kind the Asset Browser tells apart
    class AssetListingTest : public ScratchScopeFixture {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assetlisting");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / "engine" / "assets/fonts/ui.ttf", "x");
            WriteFile(_dir / "engine" / "assets/textures/hero.png", "engine copy");
            WriteFile(_dir / "game" / kPicture, "x");
            WriteFile(_dir / "game" / "assets/textures/Rock.PNG", "x");
            WriteFile(_dir / "game" / "assets/sounds/hit.wav", "x");
            WriteFile(_dir / "game" / "assets/sounds/hit.wav.artgen.json", "{}");
            WriteFile(_dir / "game" / "assets/ui/menu.ui.xml", "<ui/>");
            WriteFile(_dir / "game" / "assets/scripts/run.luau", "x");
            WriteFile(_dir / "game" / "config/SceneConfig.xml", "<root/>");
            WriteFile(_dir / "game" / "config/hero.xml", "<node/>");
            WriteFile(_dir / "game" / "config/Settings.xml", "<settings/>");
            _fileSystem.AddContentRoot(_dir / "engine");
            _fileSystem.AddContentRoot(_dir / "game");
            _fileSystem.Initialize();
            _library.AddOrUpdate(SpriteOf("hero_idle", kPicture));
            _library.AddOrUpdate(SpriteOf("hero_run", kPicture));
            _library.AddOrUpdate(SpriteOf("rock", "assets/textures/Rock.PNG"));
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        AssetListAnswer List(const AssetListQuery& query = {}, const TextureLibrary* library = nullptr) {
            std::expected<AssetListAnswer, String> answer = ListAssets(_fileSystem, library, query);
            EXPECT_TRUE(answer.has_value()) << (answer ? "" : answer.error().c_str());
            return answer ? std::move(*answer) : AssetListAnswer{};
        }

        static Vector<String> Paths(const AssetListAnswer& answer) {
            Vector<String> paths;
            for (const AssetListItem& item : answer.assets) {
                paths.push_back(String(item.path.View()));
            }
            return paths;
        }

        static AssetListQuery KindQuery(StringView kind) {
            AssetListQuery query;
            query.kind = String(kind);
            return query;
        }

        Path _dir;
        FileSystem _fileSystem;
        TextureLibrary _library;
    };

    TEST_F(AssetListingTest, EveryKindIsListedByPathAndASidecarOrAScriptIsNot) {
        const AssetListAnswer answer = List();

        const Vector<String> expected = {"assets/fonts/ui.ttf",   "assets/sounds/hit.wav",  "assets/textures/Rock.PNG", "assets/textures/hero.png",
                                         "assets/ui/menu.ui.xml", "config/SceneConfig.xml", "config/Settings.xml",      "config/hero.xml"};
        EXPECT_EQ(Paths(answer), expected);
        EXPECT_EQ(answer.total, expected.size());
        EXPECT_FALSE(answer.truncated);
    }

    TEST_F(AssetListingTest, TheKindsAreTheOnesAssetOpenNamesAndTheFilterIgnoresTheCase) {
        EXPECT_EQ(Paths(List(KindQuery("Font"))), (Vector<String>{"assets/fonts/ui.ttf"}));
        EXPECT_EQ(Paths(List(KindQuery("sound"))), (Vector<String>{"assets/sounds/hit.wav"}));
        EXPECT_EQ(Paths(List(KindQuery("TEXTURE"))), (Vector<String>{"assets/textures/Rock.PNG", "assets/textures/hero.png"}));
        EXPECT_EQ(Paths(List(KindQuery("uidocument"))), (Vector<String>{"assets/ui/menu.ui.xml"}));
        EXPECT_EQ(Paths(List(KindQuery("Node"))), (Vector<String>{"config/hero.xml"}));
        EXPECT_EQ(Paths(List(KindQuery("Scene"))), (Vector<String>{"config/SceneConfig.xml"}));
        EXPECT_EQ(Paths(List(KindQuery("Config"))), (Vector<String>{"config/Settings.xml"}));
        EXPECT_TRUE(Paths(List(KindQuery("Model"))).empty());
    }

    TEST_F(AssetListingTest, AFolderListsEverythingBelowItAndAFolderThatIsNotAPrefixOfAPathListsNothing) {
        AssetListQuery query;
        query.folder = "assets/textures/";
        EXPECT_EQ(Paths(List(query)), (Vector<String>{"assets/textures/Rock.PNG", "assets/textures/hero.png"}));

        query.folder = "assets/tex";
        EXPECT_TRUE(Paths(List(query)).empty());

        query.folder = "assets";
        EXPECT_EQ(List(query).total, 5u);
    }

    TEST_F(AssetListingTest, ANameIsASubstringOfTheFileNameAloneWithTheCaseIgnored) {
        AssetListQuery query;
        query.name = "ROCK";
        EXPECT_EQ(Paths(List(query)), (Vector<String>{"assets/textures/Rock.PNG"}));

        query.name = "textures";
        EXPECT_TRUE(Paths(List(query)).empty());

        query.name = "hero";
        query.kind = "Node";
        EXPECT_EQ(Paths(List(query)), (Vector<String>{"config/hero.xml"}));
    }

    TEST_F(AssetListingTest, ALimitCutsTheRowsButNotTheTotal) {
        AssetListQuery query;
        query.limit = 3;

        const AssetListAnswer answer = List(query);

        EXPECT_EQ(Paths(answer), (Vector<String>{"assets/fonts/ui.ttf", "assets/sounds/hit.wav", "assets/textures/Rock.PNG"}));
        EXPECT_EQ(answer.total, 8u);
        EXPECT_TRUE(answer.truncated);

        query.limit = 8;
        EXPECT_FALSE(List(query).truncated);
    }

    TEST_F(AssetListingTest, ABadKindOrLimitIsASentenceThatSaysWhatIsAllowed) {
        const std::expected<AssetListAnswer, String> kind = ListAssets(_fileSystem, nullptr, KindQuery("Texure"));
        ASSERT_FALSE(kind.has_value());
        EXPECT_NE(kind.error().find("Texure"), String::npos);
        EXPECT_NE(kind.error().find("Texture, Font, Sound, Scene, Node, UiDocument, Config, Model, Material, Other"), String::npos) << kind.error().c_str();

        const std::expected<AssetListAnswer, String> none = ListAssets(_fileSystem, nullptr, KindQuery("None"));
        EXPECT_FALSE(none.has_value());

        for (const int64_t bad : {int64_t{0}, int64_t{-1}, int64_t{kMaxListedAssets} + 1}) {
            AssetListQuery query;
            query.limit = bad;
            const std::expected<AssetListAnswer, String> answer = ListAssets(_fileSystem, nullptr, query);
            ASSERT_FALSE(answer.has_value()) << bad;
            EXPECT_NE(answer.error().find("limit"), String::npos);
        }
    }

    TEST_F(AssetListingTest, ARefusedKindThatIsLongComesBackCut) {
        constexpr size_t kLongKindBytes = 500;
        const String text(kLongKindBytes, 'q');
        AssetListQuery query;
        query.kind = text;
        const std::expected<AssetListAnswer, String> answer = ListAssets(_fileSystem, nullptr, query);
        ASSERT_FALSE(answer.has_value());
        EXPECT_EQ(answer.error().find(text), String::npos) << answer.error().c_str();
        EXPECT_NE(answer.error().find("Texture, Font"), String::npos) << answer.error().c_str();
    }

    TEST_F(AssetListingTest, AFileOfSeveralLayersIsListedOnce) {
        AssetListQuery query;
        query.name = "hero.png";

        EXPECT_EQ(Paths(List(query)), (Vector<String>{"assets/textures/hero.png"}));
    }

    TEST_F(AssetListingTest, ATextureHasTheSpritesOfTheLibraryThatUseItAndOtherKindsHaveNone) {
        AssetListQuery query;
        query.folder = "assets";
        const AssetListAnswer answer = List(query, &_library);

        size_t textures = 0;
        for (const AssetListItem& item : answer.assets) {
            if (item.kind != AssetKind::Texture) {
                EXPECT_FALSE(item.sprites.has_value()) << item.path.data();
                continue;
            }
            ++textures;
            ASSERT_TRUE(item.sprites.has_value()) << item.path.data();
            Vector<String> names;
            for (const TextView& name : *item.sprites) {
                names.push_back(String(name.View()));
            }
            eastl::sort(names.begin(), names.end());
            if (item.path.View() == kPicture) {
                EXPECT_EQ(names, (Vector<String>{"hero_idle", "hero_run"}));
            } else {
                EXPECT_EQ(names, (Vector<String>{"rock"}));
            }
        }
        EXPECT_EQ(textures, 2u);
    }

    TEST_F(AssetListingTest, WithoutALibraryNoRowHasASpritesMember) {
        for (const AssetListItem& item : List().assets) {
            EXPECT_FALSE(item.sprites.has_value()) << item.path.data();
        }
    }

}  // namespace BECore::Tests
