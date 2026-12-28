#include <BECore/Resource/TextureLibrary.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kAtlasFile = "assets/atlases/ui.png";

        RgbaImage MakeSolid(uint32_t side, uint8_t red) {
            RgbaImage image;
            image.width = side;
            image.height = side;
            image.pixels.assign(static_cast<size_t>(side) * side * kBytesPerPixel, UINT8_MAX);
            for (size_t i = 0; i < image.pixels.size(); i += kBytesPerPixel) {
                image.pixels[i] = red;
            }
            return image;
        }

        /// A sprite of group @p group, on the 4x4 corner of @p path
        SpriteEntry MakeEntry(const char* name, const char* path, const char* group = "ui") {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(path);
            entry.srcRect = Rect(0, 0, 4, 4);
            SpriteAtlasLink link;
            link.name = PoolString::Intern(group);
            entry.atlas = link;
            return entry;
        }

        /// A temp folder whose virtual paths resolve into it; the atlas is written under `<root>/<assets>`
        class TempGame {
        public:
            explicit TempGame(const char* assets = "assets") : _root(TestTempDirectory("SpriteAtlasOutput")), _assets(assets), _resolver{_root} {
                MakeEmptyDirectory(_root);
            }
            ~TempGame() {
                RemoveDirectory(_root);
            }
            TempGame(const TempGame&) = delete;
            TempGame& operator=(const TempGame&) = delete;

            [[nodiscard]] Path Resolve(StringView virtualPath) const {
                return _resolver(virtualPath);
            }

            [[nodiscard]] AtlasIo Io() const {
                return AtlasIo{_root / _assets, _resolver};
            }

            void SavePng(const char* virtualPath, const RgbaImage& image) const {
                const Path file = Resolve(virtualPath);
                MakeDirectory(file.Parent());
                ASSERT_TRUE(SaveRgbaPng(file, image).has_value());
            }

        private:
            struct Resolver {
                Path root;

                Path operator()(StringView virtualPath) const {
                    return root / virtualPath;
                }
            };

            Path _root;
            const char* _assets;
            Resolver _resolver;
        };

        void ExpectSameEntries(const Vector<SpriteEntry>& before, const TextureLibrary& library) {
            ASSERT_EQ(before.size(), library.GetAll().size());
            for (size_t i = 0; i < before.size(); ++i) {
                EXPECT_TRUE(IsSameSpriteEntry(before[i], library.GetAll()[i])) << i;
            }
        }

        /// `WriteAtlas` of "ui" fails with an error that holds @p reason and the atlas path, and changes neither the file nor the library
        void ExpectRefused(TextureLibrary& library, const TempGame& game, StringView reason) {
            const Vector<uint8_t> bytes = ReadFileBytes(game.Resolve(kAtlasFile));
            const Vector<SpriteEntry> before = library.GetAll();

            const auto written = WriteAtlas(library, "ui", PackSettings{}, game.Io());

            ASSERT_FALSE(written.has_value());
            EXPECT_NE(written.error().find(String(reason)), String::npos) << written.error().c_str();
            EXPECT_NE(written.error().find(kAtlasFile), String::npos) << written.error().c_str();
            EXPECT_EQ(ReadFileBytes(game.Resolve(kAtlasFile)), bytes);
            ExpectSameEntries(before, library);
        }

        constexpr StringView kIsSource = "takes its picture from";
        constexpr StringView kIsForeign = "no sprite is packed on";

        std::expected<AtlasWritten, String> Pack(TextureLibrary& library, const TempGame& game) {
            return WriteAtlas(library, "ui", PackSettings{}, game.Io());
        }

        uint8_t FirstRed(const Path& file) {
            const auto image = LoadRgbaImage(file);
            return image && !image->pixels.empty() ? image->pixels[0] : 0;
        }

    }  // namespace

    TEST(SpriteAtlasOutput, AMembersOwnSheetAtTheAtlasPathIsRefusedBeforeItIsRead) {
        TempGame game;
        game.SavePng(kAtlasFile, MakeSolid(64, 10));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Corner", kAtlasFile));

        ExpectRefused(library, game, kIsSource);

        int sizes = 0;
        auto sizeOf = [&sizes](PoolString) -> std::expected<ImageSize, String> {
            ++sizes;
            return ImageSize{64, 64};
        };
        EXPECT_FALSE(PlanAtlas(library, "ui", PackSettings{}, sizeOf).has_value());
        EXPECT_EQ(sizes, 0);
    }

    TEST(SpriteAtlasOutput, AnotherSpellingOfTheAtlasPathIsStillTheAtlas) {
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Corner", "assets/Atlases/UI.png"));
        auto sizeOf = [](PoolString) -> std::expected<ImageSize, String> { return ImageSize{64, 64}; };
        const auto plan = PlanAtlas(library, "ui", PackSettings{}, sizeOf);
        ASSERT_FALSE(plan.has_value());
        EXPECT_NE(plan.error().find(kAtlasFile), String::npos) << plan.error().c_str();

        TempGame game;
        game.SavePng(kAtlasFile, MakeSolid(64, 10));
        library.AddOrUpdate(MakeEntry("Corner", "assets//atlases/ui.png"));
        ExpectRefused(library, game, kIsSource);
    }

    TEST(SpriteAtlasOutput, TheSourceOfAPackedSpriteOfAnotherGroupIsNotReplaced) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        game.SavePng(kAtlasFile, MakeSolid(64, 10));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));
        SpriteEntry icon = MakeEntry("Icon", "assets/atlases/icons.png", "icons");
        SpriteSource source;
        source.texturePath = PoolString::Intern(kAtlasFile);
        source.rect = Rect(0, 0, 4, 4);
        icon.atlas->source = source;
        library.AddOrUpdate(icon);

        ExpectRefused(library, game, kIsSource);
    }

    TEST(SpriteAtlasOutput, APictureNobodyIsPackedOnIsNotReplaced) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));

        game.SavePng(kAtlasFile, MakeSolid(64, 10));
        ExpectRefused(library, game, kIsForeign);

        WriteFile(game.Resolve(kAtlasFile), "not a picture");
        ExpectRefused(library, game, kIsForeign);
    }

    // `ui.png` and `UI.png` are one file on Windows and macOS, so a Pack of one must not write over the other's picture
    TEST(SpriteAtlasOutput, APackDoesNotTakeTheFileOfAGroupInOtherLetters) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        game.SavePng("assets/b.png", MakeSolid(8, 30));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png", "UI"));
        ASSERT_TRUE(WriteAtlas(library, "UI", PackSettings{}, game.Io()).has_value());
        const Vector<uint8_t> bytes = ReadFileBytes(game.Resolve("assets/atlases/UI.png"));
        // Written by hand: no editor lets this group in any more
        SpriteEntry other = MakeEntry("Beta", "assets/b.png", "ui");
        other.atlas->pack = AtlasPackRecord{};
        library.AddOrUpdate(other);
        const Vector<SpriteEntry> before = library.GetAll();

        const auto written = Pack(library, game);

        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find("atlas 'UI'"), String::npos) << written.error().c_str();
        EXPECT_EQ(ReadFileBytes(game.Resolve("assets/atlases/UI.png")), bytes);
        ExpectSameEntries(before, library);
    }

    TEST(SpriteAtlasOutput, AnOrphanFileInOtherLettersIsNotReplaced) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        game.SavePng("assets/atlases/UI.png", MakeSolid(64, 10));
        const Vector<uint8_t> bytes = ReadFileBytes(game.Resolve("assets/atlases/UI.png"));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));
        const Vector<SpriteEntry> before = library.GetAll();

        const auto written = Pack(library, game);

        ASSERT_FALSE(written.has_value());
        EXPECT_NE(written.error().find("atlases/UI.png"), String::npos) << written.error().c_str();
        EXPECT_EQ(ReadFileBytes(game.Resolve("assets/atlases/UI.png")), bytes);
        ExpectSameEntries(before, library);
    }

    TEST(SpriteAtlasOutput, APictureOfALowerLayerIsNotShadowed) {
        const TempGame game("overlay/assets");
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        game.SavePng(kAtlasFile, MakeSolid(64, 10));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));

        ExpectRefused(library, game, kIsForeign);
        EXPECT_FALSE(PathExists(game.Resolve("overlay")));
    }

    TEST(SpriteAtlasOutput, APackRecordDoesNotReplaceAPictureAnUnpackedSpriteDraws) {
        for (const char* group : {"", "icons"}) {
            SCOPED_TRACE(group);
            TempGame game;
            game.SavePng("assets/a.png", MakeSolid(4, 20));
            TextureLibrary library;
            library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));
            ASSERT_TRUE(Pack(library, game).has_value());
            ASSERT_TRUE(UnpackAtlas(library, "ui", [](PoolString) { return true; }).has_value());

            game.SavePng(kAtlasFile, MakeSolid(64, 10));
            SpriteEntry corner = MakeEntry("Corner", kAtlasFile, group);
            if (StringView(group).empty()) {
                corner.atlas.reset();
            }
            library.AddOrUpdate(corner);
            ExpectRefused(library, game, kIsForeign);
        }
    }

    TEST(SpriteAtlasOutput, ARepackReplacesItsOwnFileAlsoAfterUnpack) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));
        ASSERT_TRUE(Pack(library, game).has_value());

        game.SavePng("assets/a.png", MakeSolid(4, 30));
        const auto repacked = Pack(library, game);
        ASSERT_TRUE(repacked.has_value()) << repacked.error().c_str();
        EXPECT_EQ(FirstRed(game.Resolve(kAtlasFile)), 30);

        ASSERT_TRUE(UnpackAtlas(library, "ui", [](PoolString) { return true; }).has_value());
        game.SavePng("assets/a.png", MakeSolid(4, 40));
        const auto again = Pack(library, game);
        ASSERT_TRUE(again.has_value()) << again.error().c_str();
        EXPECT_EQ(FirstRed(game.Resolve(kAtlasFile)), 40);
    }

    TEST(SpriteAtlasOutput, APackWhoseEntriesWereRolledBackCanBeRepeated) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        TextureLibrary library;
        const SpriteEntry unpacked = MakeEntry("Alpha", "assets/a.png");
        library.AddOrUpdate(unpacked);
        ASSERT_TRUE(Pack(library, game).has_value());

        library.AddOrUpdate(unpacked);
        const auto repeated = Pack(library, game);
        EXPECT_TRUE(repeated.has_value()) << repeated.error().c_str();
    }

    TEST(SpriteAtlasOutput, TheRepackOfAnAcceptRefusesAForeignPictureAndSavesNothing) {
        TempGame game;
        game.SavePng("assets/a.png", MakeSolid(4, 20));
        game.SavePng(kAtlasFile, MakeSolid(64, 10));
        TextureLibrary library;
        library.AddOrUpdate(MakeEntry("Alpha", "assets/a.png"));
        const Vector<uint8_t> bytes = ReadFileBytes(game.Resolve(kAtlasFile));
        int saves = 0;
        auto save = [&saves]() {
            ++saves;
            return true;
        };

        const auto stored = RepackGroupAndSave(library, "ui", game.Io(), save);

        ASSERT_FALSE(stored.has_value());
        EXPECT_FALSE(stored.error().atlasWritten);
        EXPECT_NE(stored.error().reason.find(kAtlasFile), String::npos) << stored.error().reason.c_str();
        EXPECT_EQ(saves, 0);
        EXPECT_EQ(ReadFileBytes(game.Resolve(kAtlasFile)), bytes);
    }

}  // namespace BECore::Tests
