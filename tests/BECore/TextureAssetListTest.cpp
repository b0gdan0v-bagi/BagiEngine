#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Widgets/AssetBrowser/TextureAssetList.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "texture_asset_list";

    }  // namespace

    class TextureAssetListTest : public MountedFolderTest {
    protected:
        TextureAssetListTest() : MountedFolderTest(kMount) {}

        void TearDown() override {
            TextureAssetList::DestroyInstance();
            MountedFolderTest::TearDown();
        }
    };

    TEST_F(TextureAssetListTest, ImagesAreListedWhateverTheCaseOfTheirExtensionAndNothingElseIs) {
        for (const char* name : {"a.PNG", "b.Jpg", "c.jpeg", "d.bmp", "e.ttf", "f.png.txt"}) {
            WriteFile(_dir / name, "x");
        }

        const TextureAssets& assets = TextureAssetList::GetInstance().Read(PoolString::Intern(kMount));

        ASSERT_EQ(assets.paths.size(), 4U);
        EXPECT_EQ(assets.paths[0].ToStringView(), StringView(VirtualPath("a.PNG")));
        EXPECT_EQ(assets.paths[3].ToStringView(), StringView(VirtualPath("d.bmp")));
    }

    TEST_F(TextureAssetListTest, AReadKeepsTheListUntilARescanMovesItsVersion) {
        const PoolString mount = PoolString::Intern(kMount);
        TextureAssetList& list = TextureAssetList::GetInstance();
        WriteFile(_dir / "a.png", "x");
        const TextureAssets& assets = list.Read(mount);
        const uint32_t first = assets.version;

        WriteFile(_dir / "b.png", "x");
        EXPECT_EQ(list.Read(mount).paths.size(), 1U);
        EXPECT_EQ(assets.version, first);

        list.Rescan(mount);
        EXPECT_NE(assets.version, first);
        EXPECT_EQ(assets.paths.size(), 2U);
    }

}  // namespace BECore::Tests
