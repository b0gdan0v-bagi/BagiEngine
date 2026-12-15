#include <BECore/File/File.h>
#include <Common/CookedPicture.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/CookedTexture.h>
#include <CoreSDL/SDLScreenshot.h>
#include <TextureCook/TextureFolderCook.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 8;

        struct Line {
            TextureCookAction action;
            String path;
        };

        /// A temporary folder of content roots
        class Content {
        public:
            String PathOf(const char* name) const {
                return _folder.PathOf(name);
            }

            void Picture(const char* name, uint32_t width = kSide, uint32_t height = kSide) const {
                RgbaImage picture = MakeCookPicture(width, height);
                const auto png = EncodePng({width, height, std::move(picture.pixels)}, 0);
                ASSERT_TRUE(png.has_value()) << png.error().c_str();
                File(name, String(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
            }

            void File(const char* name, const String& content) const {
                _folder.Write(name, content);
            }

            /// The sprite library of the root @p root, with @p sprites as its entries
            void Library(const char* root, StringView sprites) const {
                File(Format("{}/config/TextureLibrary.xml", root).c_str(), Format("<root><sprites>{}</sprites></root>", sprites));
            }

            bool Has(const char* name) const {
                return PathExists(PathOf(name));
            }

            Vector<uint8_t> Bytes(const char* name) const {
                return Tests::ReadFileBytes(PathOf(name));
            }

            /// The cooked file at @p name; a failure fails the test
            Optional<CookedTexture> Cooked(const char* name) const {
                auto texture = CookedTexture::Open(Bytes(name));
                if (!texture) {
                    ADD_FAILURE() << name << ": " << texture.error().c_str();
                    return std::nullopt;
                }
                return std::move(*texture);
            }

        private:
            TestTempFolder _folder{"texture_cook"};
        };

        Vector<Line> Cook(const Vector<String>& roots, bool force = false) {
            Vector<Line> lines;
            const auto cooked = CookTextureFolders({roots, force}, [&lines](const TextureCookFile& file) { lines.push_back({file.action, String(file.path)}); });
            EXPECT_TRUE(cooked.has_value()) << (cooked ? "" : cooked.error().c_str());
            return lines;
        }

        /// What the cook said about the file at @p path, in order
        Vector<TextureCookAction> ActionsOf(const Vector<Line>& lines, const String& path) {
            Vector<TextureCookAction> actions;
            for (const Line& line : lines) {
                if (line.path == path) {
                    actions.push_back(line.action);
                }
            }
            return actions;
        }

        using Actions = Vector<TextureCookAction>;

        int32_t ExitCodeOf(const Vector<String>& arguments) {
            return RunTextureCook({arguments.data(), arguments.size()}, [](StringView, bool) {});
        }

    }  // namespace

    TEST(TextureCookTest, CooksThePicturesUnderAssetsAndNothingElse) {
        const Content content;
        content.Picture("game/assets/a.png");
        content.Picture("game/assets/deep/b.png");
        content.Picture("game/other/c.png");
        content.File("game/assets/notes.txt", "no picture");

        const Vector<Line> lines = Cook({content.PathOf("game")});

        EXPECT_EQ(lines.size(), 2u);
        EXPECT_EQ(ActionsOf(lines, content.PathOf("game/assets/a.png")), Actions{TextureCookAction::Cooked});
        EXPECT_EQ(ActionsOf(lines, content.PathOf("game/assets/deep/b.png")), Actions{TextureCookAction::Cooked});
        const Optional<CookedTexture> cooked = content.Cooked("game/assets/deep/b.png.ktx2");
        ASSERT_TRUE(cooked.has_value());
        EXPECT_EQ(cooked->GetWidth(), kSide);
        EXPECT_GT(cooked->GetLevelCount(), 1u);
        EXPECT_FALSE(content.Has("game/other/c.png.ktx2"));
    }

    TEST(TextureCookTest, ASecondRunChangesNothingUnlessForced) {
        const Content content;
        content.Picture("game/assets/a.png");
        const String picture = content.PathOf("game/assets/a.png");
        Cook({content.PathOf("game")});
        const Vector<uint8_t> first = content.Bytes("game/assets/a.png.ktx2");

        EXPECT_EQ(ActionsOf(Cook({content.PathOf("game")}), picture), Actions{TextureCookAction::UpToDate});
        EXPECT_EQ(content.Bytes("game/assets/a.png.ktx2"), first);
        EXPECT_EQ(ActionsOf(Cook({content.PathOf("game")}, true), picture), Actions{TextureCookAction::Cooked});
    }

    TEST(TextureCookTest, AChangedPictureMipSettingOrDamagedFileIsCookedAgain) {
        const Content content;
        content.Picture("game/assets/a.png");
        const String picture = content.PathOf("game/assets/a.png");
        const Vector<String> roots = {content.PathOf("game")};
        Cook(roots);

        content.Picture("game/assets/a.png", 16, kSide);
        EXPECT_EQ(ActionsOf(Cook(roots), picture), Actions{TextureCookAction::Cooked});
        EXPECT_EQ(content.Cooked("game/assets/a.png.ktx2")->GetWidth(), 16u);

        content.Library("game", R"(<sprite name="A" texturePath="assets/a.png" mipmaps="false"/>)");
        EXPECT_EQ(ActionsOf(Cook(roots), picture), Actions{TextureCookAction::Cooked});
        EXPECT_EQ(content.Cooked("game/assets/a.png.ktx2")->GetLevelCount(), 1u);

        const Vector<uint8_t> whole = content.Bytes("game/assets/a.png.ktx2");
        content.File("game/assets/a.png.ktx2", String(reinterpret_cast<const char*>(whole.data()), whole.size() - 1));
        EXPECT_EQ(ActionsOf(Cook(roots), picture), Actions{TextureCookAction::Cooked});
        EXPECT_EQ(content.Bytes("game/assets/a.png.ktx2"), whole);
    }

    TEST(TextureCookTest, APictureThatStaysRgba8IsReportedAndLosesItsCookedFile) {
        const Content content;
        content.Picture("game/assets/opted.png");
        content.Picture("game/assets/odd.png", kSide, kSide - 2);
        const Vector<String> roots = {content.PathOf("game")};
        Cook(roots);
        EXPECT_TRUE(content.Has("game/assets/opted.png.ktx2"));
        EXPECT_FALSE(content.Has("game/assets/odd.png.ktx2"));

        content.Library("game", R"(<sprite name="A" texturePath="assets/opted.png" compress="false"/>)");
        content.Picture("game/assets/shrunk.png");
        Cook(roots);
        content.Picture("game/assets/shrunk.png", kSide - 1, kSide);
        const Vector<Line> lines = Cook(roots);

        EXPECT_EQ(ActionsOf(lines, content.PathOf("game/assets/opted.png")), Actions{TextureCookAction::KeptRgba8});
        EXPECT_EQ(ActionsOf(lines, content.PathOf("game/assets/odd.png")), Actions{TextureCookAction::KeptRgba8});
        EXPECT_EQ(ActionsOf(lines, content.PathOf("game/assets/shrunk.png.ktx2")), Actions{TextureCookAction::Removed});
        EXPECT_FALSE(content.Has("game/assets/opted.png.ktx2"));
        EXPECT_FALSE(content.Has("game/assets/shrunk.png.ktx2"));
    }

    TEST(TextureCookTest, ACookedFileOfAGonePictureIsRemovedAndAForeignOneIsKept) {
        const Content content;
        content.Picture("game/assets/gone.png");
        content.File("game/assets/foreign.png.ktx2", "not of the cook");
        content.Picture("game/assets/taken.png");
        content.File("game/assets/taken.png.ktx2", "not of the cook either");
        const Vector<String> roots = {content.PathOf("game")};

        EXPECT_EQ(ActionsOf(Cook(roots), content.PathOf("game/assets/taken.png")), Actions{TextureCookAction::Failed});
        ASSERT_TRUE(content.Has("game/assets/gone.png.ktx2"));
        RemoveFileIfPresent(content.PathOf("game/assets/gone.png"));
        const Vector<Line> lines = Cook(roots);

        EXPECT_EQ(ActionsOf(lines, content.PathOf("game/assets/gone.png.ktx2")), Actions{TextureCookAction::Removed});
        EXPECT_FALSE(content.Has("game/assets/gone.png.ktx2"));
        EXPECT_TRUE(content.Has("game/assets/foreign.png.ktx2"));
        EXPECT_EQ(content.Bytes("game/assets/taken.png.ktx2").size(), StringView{"not of the cook either"}.size());
    }

    TEST(TextureCookTest, TheLibraryOfTheHighestRootSpeaksForEveryRoot) {
        const Content content;
        content.Picture("engine/assets/shared.png");
        content.Library("engine", "");
        content.Library("game", R"(<sprite name="A" texturePath="assets/shared.png" compress="false"/>)");

        const Vector<Line> lines = Cook({content.PathOf("engine"), content.PathOf("game")});

        EXPECT_EQ(ActionsOf(lines, content.PathOf("engine/assets/shared.png")), Actions{TextureCookAction::KeptRgba8});
    }

    TEST(TextureCookTest, TheExitCodeTellsBadArgumentsFromAFailedPicture) {
        const Content content;
        content.Picture("game/assets/a.png");

        EXPECT_EQ(ExitCodeOf({content.PathOf("game")}), kTextureCookOk);
        content.File("game/assets/broken.png", "no picture at all");
        EXPECT_EQ(ExitCodeOf({content.PathOf("game"), "--force"}), kTextureCookFailed);
        EXPECT_EQ(ExitCodeOf({}), kTextureCookBadArguments);
        EXPECT_EQ(ExitCodeOf({content.PathOf("game"), "--froce"}), kTextureCookBadArguments);
        EXPECT_EQ(ExitCodeOf({content.PathOf("no_such_root")}), kTextureCookBadArguments);
    }

}  // namespace BECore::Tests
