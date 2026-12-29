#include <BECore/Audio/AudioDecode.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Format/Format.h>
#include <BECore/Model/GltfImport.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <Common/DamagedFont.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/PngBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>
#include <Fuzz/FuzzFontSeeds.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/TextureEditor/SpriteImage.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kPictureWidth = 6;
        constexpr uint32_t kPictureHeight = 4;
        constexpr uint32_t kSampleRate = 8000;
        constexpr size_t kSampleCount = 80;

        /// The bytes of a file that only begins like one of the format @p magic names
        String MagicFile(StringView magic) {
            return Format("{}{}", magic, "............");
        }

        /// The bytes of a small sound font
        String FontBytes() {
            const Fuzz::FuzzBytes bytes = Fuzz::MakeFontSeed().Build();
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        /// A model of one mesh with one triangle, plus @p extraPrimitives (JSON of more primitives, a point one makes a warning)
        String ModelBytes(StringView extraPrimitives = {}) {
            GlbBuilder glb;
            const uint32_t triangle = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
            const String members = Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{0}}}}}{1}]}}])", triangle,
                                          extraPrimitives.empty() ? String() : Format(R"(,{{"attributes":{{"POSITION":{}}},{}}})", triangle, extraPrimitives));
            const Vector<uint8_t> bytes = glb.Build(members);
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        /// A grayscale PNG of 16 bits of @p samples, row by row from the top
        String GrayPng16(uint32_t width, uint32_t height, Span<const uint16_t> samples) {
            Vector<uint8_t> rows;
            for (const uint16_t sample : samples) {
                rows.push_back(static_cast<uint8_t>(sample >> 8));
                rows.push_back(static_cast<uint8_t>(sample & 0xFF));
            }
            return BuildPng(width, height, 16, kPngGray, {rows.data(), rows.size()});
        }

        /// A black PNG of @p width x @p height pixels of @p bytesPerPixel
        String BlankPng(uint32_t width, uint32_t height, uint8_t bitDepth, uint8_t colorType, size_t bytesPerPixel) {
            const Vector<uint8_t> rows(size_t{width} * height * bytesPerPixel, 0);
            return BuildPng(width, height, bitDepth, colorType, {rows.data(), rows.size()});
        }

        /// What a save of the library writes: its sprites into the file the test reads back
        struct LibrarySave {
            TextureLibrary* library = nullptr;
            Path file;
            bool succeed = true;
            int calls = 0;

            bool operator()() {
                ++calls;
                if (!succeed) {
                    return false;
                }
                XmlDocument document;
                return document.LoadFromString("<config/>") && library->WriteInto(document.GetRoot().GetPugiNode()) && document.SaveToFile(file);
            }
        };

        struct EvictLog {
            Vector<String> paths;

            void operator()(StringView path) {
                paths.push_back(String(path));
            }
        };

        struct ReloadLog {
            Vector<PoolString> paths;

            void operator()(PoolString path) {
                paths.push_back(path);
            }
        };

    }  // namespace

    /// The import over a temporary game and engine laid out as a game is, and a folder of sources outside both
    class AssetImportTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assetimport");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "game" / "assets");
            MakeDirectory(_dir / "game" / "config");
            MakeDirectory(_dir / "game" / "engine" / "assets");
            MakeDirectory(_dir / "game" / "engine" / "config");
            MakeDirectory(_dir / "src");
            _save.library = &_library;
            _save.file = _dir / "library.xml";
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        /// Made after the files are laid out: a folder that appears later is in no layer
        const FileSystem& Files() {
            if (!_made) {
                _fileSystem.AddContentRoot(_dir / "game" / "engine");
                _fileSystem.AddContentRoot(_dir / "game");
                _fileSystem.Initialize();
                _made = true;
            }
            return _fileSystem;
        }

        [[nodiscard]] Path InGame(StringView file) const {
            return _dir / "game" / file;
        }

        /// A source file of @p text outside the content; its absolute path
        String Source(StringView name, StringView text) {
            const Path file = _dir / "src" / name;
            WriteFile(file, text);
            return String(file.View());
        }

        String PictureSource(StringView name) {
            RgbaImage image;
            image.width = kPictureWidth;
            image.height = kPictureHeight;
            image.pixels.assign(static_cast<size_t>(kPictureWidth) * kPictureHeight * kBytesPerPixel, 200);
            const Path file = _dir / "src" / name;
            EXPECT_TRUE(SaveRgbaPng(file, image).has_value());
            return String(file.View());
        }

        String SoundSource(StringView name) {
            const auto wav = EncodeWav(Vector<float>(kSampleCount, 0.25f), AudioFormat{kSampleRate, 1}, WavSampleFormat::Pcm16);
            EXPECT_TRUE(wav.has_value());
            return Source(name, StringView(reinterpret_cast<const char*>(wav->data()), wav->size()));
        }

        std::expected<AssetImported, AssetImportError> Import(const AssetImportRequest& request) {
            return ImportAsset(Files(), request, AssetImportServices{&_library, _save, _evicted, _reloaded});
        }

        /// Every file and folder under the game with its size: what a refusal must leave as it was
        Vector<String> Snapshot() {
            Vector<String> entries;
            for (const StringView root : {StringView("game"), StringView("src")}) {
                const Path folder = _dir / root;
                const auto walked = WalkDirectory(folder.View(), WalkMode::Tree, [&](StringView relative, FileKind kind) {
                    const Optional<FileInfo> info = GetFileInfo((folder / relative).View());
                    entries.push_back(Format("{}/{} {} {}", root, relative, static_cast<int>(kind), info ? info->size : 0));
                    return true;
                });
                EXPECT_TRUE(walked.has_value());
            }
            eastl::sort(entries.begin(), entries.end());
            return entries;
        }

        /// The import is refused with @p code and a sentence that holds @p part, and the disk, the library, the saves and the cache are as they were
        void ExpectRefused(const AssetImportRequest& request, AssetImportCode code, StringView part = {}) {
            Files();
            const Vector<String> before = Snapshot();
            const size_t sprites = _library.GetAll().size();
            const auto imported = Import(request);
            ASSERT_FALSE(imported.has_value()) << "imported " << request.source.c_str() << " as " << imported->path.c_str();
            EXPECT_EQ(imported.error().code, code) << imported.error().message.c_str();
            EXPECT_NE(imported.error().message.find(String(part)), String::npos) << imported.error().message.c_str() << " lacks " << String(part).c_str();
            EXPECT_EQ(Snapshot(), before);
            EXPECT_EQ(_library.GetAll().size(), sprites);
            EXPECT_EQ(_save.calls, 0);
            EXPECT_TRUE(_evicted.paths.empty());
        }

        static AssetImportRequest Request(StringView source, StringView folder = {}, StringView name = {}, StringView sprite = {}) {
            return AssetImportRequest{String(source), String(folder), String(name), String(sprite)};
        }

        Path _dir;
        FileSystem _fileSystem;
        bool _made = false;
        TextureLibrary _library;
        LibrarySave _save;
        EvictLog _evicted;
        ReloadLog _reloaded;
    };

    TEST_F(AssetImportTest, EachKindLandsUnderItsDefaultFolder) {
        const String picture = PictureSource("hero.png");
        const String sound = SoundSource("boom.wav");
        const String font = Source("serif.ttf", FontBytes());
        const String model = Source("rock.glb", ModelBytes());

        const auto png = Import(Request(picture));
        const auto wav = Import(Request(sound));
        const auto ttf = Import(Request(font));
        const auto glb = Import(Request(model));

        ASSERT_TRUE(png.has_value()) << png.error().message.c_str();
        ASSERT_TRUE(wav.has_value()) << wav.error().message.c_str();
        ASSERT_TRUE(ttf.has_value()) << ttf.error().message.c_str();
        ASSERT_TRUE(glb.has_value()) << glb.error().message.c_str();
        EXPECT_EQ(png->path, "assets/textures/hero.png");
        EXPECT_EQ(png->kind, AssetKind::Texture);
        EXPECT_EQ(png->width, kPictureWidth);
        EXPECT_EQ(png->height, kPictureHeight);
        EXPECT_EQ(wav->path, "assets/sounds/boom.wav");
        EXPECT_EQ(wav->kind, AssetKind::Sound);
        EXPECT_FALSE(wav->width.has_value());
        EXPECT_EQ(ttf->path, "assets/fonts/serif.ttf");
        EXPECT_EQ(ttf->kind, AssetKind::Font);
        EXPECT_EQ(glb->path, "assets/models/rock.glb");
        EXPECT_EQ(glb->kind, AssetKind::Model);
        EXPECT_EQ(ReadFileBytes(InGame("assets/textures/hero.png")), ReadFileBytes(Path(picture)));
        EXPECT_EQ(png->bytes, ReadFileBytes(Path(picture)).size());
        EXPECT_EQ(ReadFile(InGame("assets/fonts/serif.ttf")), ReadFile(Path(font)));
        EXPECT_EQ(_evicted.paths.size(), 4u);
        EXPECT_EQ(_evicted.paths.front(), "assets/textures/hero.png");
        EXPECT_TRUE(_reloaded.paths.empty());
        EXPECT_EQ(_save.calls, 0);
        EXPECT_EQ(_library.GetAll().size(), 0u);
    }

    TEST_F(AssetImportTest, TheFolderAndTheNameAreTheCallers) {
        const String picture = PictureSource("Shot 1.PNG");

        const auto imported = Import(Request(picture, "assets/ui/icons/", "hero.v2"));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->path, "assets/ui/icons/hero.v2.png");
        EXPECT_TRUE(IsFile(InGame("assets/ui/icons/hero.v2.png")));
        EXPECT_TRUE(IsFile(Path(picture)));
        EXPECT_TRUE(Import(Request(SoundSource("a.wav"), "assets")).has_value());
        EXPECT_TRUE(IsFile(InGame("assets/a.wav")));
    }

    TEST_F(AssetImportTest, ASourceThroughASymbolicLinkIsReadAndItsNameIsNotNeeded) {
        const String picture = PictureSource("real.png");
        CreateSymlink(_dir / "src" / "link.png", Path(picture));

        const auto imported = Import(Request(String((_dir / "src" / "link.png").View())));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->path, "assets/textures/link.png");
        EXPECT_EQ(ReadFileBytes(InGame("assets/textures/link.png")), ReadFileBytes(Path(picture)));
    }

    TEST_F(AssetImportTest, ASpriteEntryIsStoredAndSaved) {
        const String picture = PictureSource("hero.png");

        const auto imported = Import(Request(picture, "", "", "Hero"));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->sprite, "Hero");
        EXPECT_TRUE(imported->savedLibrary);
        EXPECT_EQ(_save.calls, 1);
        const SpriteEntry* entry = _library.GetSprite("Hero"_intern);
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->texturePath.ToStringView(), "assets/textures/hero.png");
        EXPECT_EQ(entry->srcRect.w, static_cast<float>(kPictureWidth));
        EXPECT_EQ(entry->srcRect.h, static_cast<float>(kPictureHeight));
        const String saved = ReadFile(_save.file);
        EXPECT_NE(saved.find("Hero"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("assets/textures/hero.png"), String::npos) << saved.c_str();
    }

    TEST_F(AssetImportTest, AFailedSaveOfTheLibraryRemovesTheCopyAndKeepsTheLibrary) {
        const String picture = PictureSource("hero.png");
        _save.succeed = false;
        Files();
        const Vector<String> before = Snapshot();

        const auto imported = Import(Request(picture, "", "", "Hero"));

        ASSERT_FALSE(imported.has_value());
        EXPECT_EQ(imported.error().code, AssetImportCode::ImportFailed);
        EXPECT_NE(imported.error().message.find("removed"), String::npos) << imported.error().message.c_str();
        EXPECT_FALSE(IsFile(InGame("assets/textures/hero.png")));
        EXPECT_EQ(_library.GetSprite("Hero"_intern), nullptr);
        EXPECT_EQ(_save.calls, 1);
        // The folder the call made is the only thing that stays
        for (const String& entry : Snapshot()) {
            EXPECT_TRUE(eastl::find(before.begin(), before.end(), entry) != before.end() || entry.find("game/assets/textures ") != String::npos) << entry.c_str();
        }
    }

    TEST_F(AssetImportTest, TheCheckWritesNothingAndSaysWhereTheFileWouldLand) {
        const String picture = PictureSource("hero.png");
        Files();
        const Vector<String> before = Snapshot();

        const auto plan = CheckAssetImport(Files(), Request(picture, "assets/ui", "", "Hero"), &_library);

        ASSERT_TRUE(plan.has_value()) << plan.error().message.c_str();
        EXPECT_EQ(plan->path, "assets/ui/hero.png");
        EXPECT_EQ(plan->target, InGame("assets/ui/hero.png"));
        EXPECT_EQ(plan->kind, AssetKind::Texture);
        EXPECT_EQ(plan->sprite, "Hero");
        EXPECT_EQ(Snapshot(), before);
    }

    TEST_F(AssetImportTest, ASourceThatIsNoUsableFileIsRefused) {
        const String picture = PictureSource("hero.png");
        MakeDirectory(_dir / "src" / "folder.png");

        ExpectRefused(Request("hero.png"), AssetImportCode::InvalidParams, "absolute");
        ExpectRefused(Request(""), AssetImportCode::InvalidParams, "absolute");
        // A temp path may be longer than a message quotes, so only the sentence is looked for
        ExpectRefused(Request(String((_dir / "src" / "missing.png").View())), AssetImportCode::SourceNotFound, "not an existing file");
        ExpectRefused(Request(String((_dir / "src" / "folder.png").View())), AssetImportCode::SourceNotFound, "not an existing file");
        ExpectRefused(Request(String((_dir / "src" / "missing.txt").View())), AssetImportCode::SourceNotFound, "not an existing file");
        ExpectRefused(Request(String((_dir / "src").View())), AssetImportCode::SourceNotFound, "not an existing file");
    }

    TEST_F(AssetImportTest, ARefusalQuotesOnlyTheStartOfALongText) {
        const String picture = PictureSource("hero.png");
        const String tail(200, 'x');

        const auto missing = Import(Request(String((_dir / "src").View()) + "/" + tail));
        AssetImportRequest named = Request(picture);
        named.name = tail + " ";
        const auto refused = Import(named);

        ASSERT_FALSE(missing.has_value());
        EXPECT_EQ(missing.error().message.find(tail), String::npos) << missing.error().message.c_str();
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error().message.find(tail), String::npos) << refused.error().message.c_str();
    }

    TEST_F(AssetImportTest, AFileTooBigIsRefusedBeforeItIsRead) {
        const String big = Source("big.png", "x");
        ResizeFile(Path(big), kMaxImportBytes + 1);

        ExpectRefused(Request(big), AssetImportCode::InvalidParams, "an import takes");
    }

    TEST_F(AssetImportTest, AKindThatIsNotImportedNamesTheRightDoor) {
        ExpectRefused(Request(Source("run.luau", "print(1)")), AssetImportCode::UnsupportedAsset, "script_write");
        ExpectRefused(Request(Source("run.lua", "print(1)")), AssetImportCode::UnsupportedAsset, "script_write");
        ExpectRefused(Request(Source("menu.ui.xml", "<ui/>")), AssetImportCode::UnsupportedAsset, "doc_*");
        ExpectRefused(Request(Source("SceneConfig.xml", "<scene/>")), AssetImportCode::UnsupportedAsset, "scene_*");
        ExpectRefused(Request(Source("hero.png.artgen.json", "{}")), AssetImportCode::UnsupportedAsset);
        ExpectRefused(Request(Source("notes.txt", "x")), AssetImportCode::UnsupportedAsset, ".glb");
        ExpectRefused(Request(Source("noext", "x")), AssetImportCode::UnsupportedAsset);
    }

    TEST_F(AssetImportTest, AFileThatIsNotWhatItsExtensionSaysIsRefused) {
        ExpectRefused(Request(Source("fake.png", "this is text")), AssetImportCode::UnsupportedAsset, "picture");
        ExpectRefused(Request(Source("fake.wav", "this is text")), AssetImportCode::UnsupportedAsset, "sound");
        ExpectRefused(Request(Source("fake.ttf", "this is text")), AssetImportCode::UnsupportedAsset, "font");
        ExpectRefused(Request(Source("fake.otf", "")), AssetImportCode::UnsupportedAsset, "font");
        ExpectRefused(Request(Source("fake.glb", "gl")), AssetImportCode::UnsupportedAsset, "model");
        ExpectRefused(Request(Source("magic.glb", MagicFile("glTF"))), AssetImportCode::UnsupportedAsset, "model");
    }

    TEST_F(AssetImportTest, ADamagedFontIsRefusedWithTheReasonOfTheCheck) {
        const Vector<uint8_t> bytes = DamageFont(ReadFileBytes(Path(BagiContentRoots::kEngine) / "assets/fonts/Inter-Regular.ttf"));
        const String font = Source("broken.ttf", StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        ExpectRefused(Request(font), AssetImportCode::UnsupportedAsset, "'broken.ttf' is not a font the engine reads: the units per em are out of range");
    }

    TEST_F(AssetImportTest, AHeightMapLandsUnderTheTerrainFolderWithItsSamplesASide) {
        constexpr uint32_t kSide = 5;
        const auto flat = MakeFlatR16(kSide);
        ASSERT_TRUE(flat.has_value());
        const String source = Source("hill.R16", StringView(reinterpret_cast<const char*>(flat->data()), flat->size()));

        const auto imported = Import(Request(source));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->path, "assets/terrain/hill.r16");
        EXPECT_EQ(imported->kind, AssetKind::HeightMap);
        EXPECT_EQ(imported->width, kSide);
        EXPECT_EQ(imported->height, kSide);
        EXPECT_EQ(ReadFileBytes(InGame("assets/terrain/hill.r16")), ReadFileBytes(Path(source)));
        ASSERT_EQ(_reloaded.paths.size(), 1u);
        EXPECT_EQ(_reloaded.paths.front(), "assets/terrain/hill.r16"_intern);
    }

    TEST_F(AssetImportTest, BytesThatAreNoSquareOfSixteenBitSamplesWithASideOfAPowerOfTwoPlusOneAreNoHeightMap) {
        // 4 x 4 samples, a whole square of a wrong side; then 3 x 3 and a byte more
        ExpectRefused(Request(Source("four.r16", String(32, '\0'))), AssetImportCode::UnsupportedAsset, "2^m + 1");
        ExpectRefused(Request(Source("odd.r16", String(19, '\0'))), AssetImportCode::UnsupportedAsset, "2^m + 1");
        ExpectRefused(Request(Source("empty.r16", "")), AssetImportCode::UnsupportedAsset, "2^m + 1");
    }

    TEST_F(AssetImportTest, AGrayscalePngOfSixteenBitsBecomesAHeightMapOfTheSameValuesFromTheTopRow) {
        const Array<uint16_t, 9> samples = {0x0000, 0x0001, 0x1234, 0x7FFF, 0x8000, 0xABCD, 0x00FF, 0xFF00, 0xFFFF};
        AssetImportRequest request = Request(Source("hill.PNG", GrayPng16(3, 3, {samples.data(), samples.size()})));
        request.heightMap = true;

        const auto imported = Import(request);

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->path, "assets/terrain/hill.r16");
        EXPECT_EQ(imported->kind, AssetKind::HeightMap);
        EXPECT_EQ(imported->width, 3);
        EXPECT_EQ(imported->bytes, 18);
        // Little-endian, the first row of the picture first: the -Z edge
        const Vector<uint8_t> expected = {0x00, 0x00, 0x01, 0x00, 0x34, 0x12, 0xFF, 0x7F, 0x00, 0x80, 0xCD, 0xAB, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF};
        EXPECT_EQ(ReadFileBytes(InGame("assets/terrain/hill.r16")), expected);
    }

    TEST_F(AssetImportTest, APictureThatIsNoSquareSixteenBitGrayscaleOfAHeightFieldsSideMakesNoHeightMap) {
        const auto refused = [this](StringView name, const String& bytes, AssetImportCode code, StringView part) {
            AssetImportRequest request = Request(Source(name, bytes));
            request.heightMap = true;
            ExpectRefused(request, code, part);
        };

        refused("eight.png", BlankPng(3, 3, 8, kPngGray, 1), AssetImportCode::UnsupportedAsset, "8 bits");
        refused("colour.png", BlankPng(3, 3, 16, kPngRgb, 6), AssetImportCode::UnsupportedAsset, "colour");
        refused("alpha.png", BlankPng(3, 3, 16, kPngGrayAlpha, 4), AssetImportCode::UnsupportedAsset, "alpha");
        refused("even.png", BlankPng(4, 4, 16, kPngGray, 2), AssetImportCode::UnsupportedAsset, "4x4");
        refused("wide.png", BlankPng(5, 3, 16, kPngGray, 2), AssetImportCode::UnsupportedAsset, "5x3");
        refused("text.png", "this is text", AssetImportCode::UnsupportedAsset, "no PNG");
        refused("photo.jpg", "this is text", AssetImportCode::InvalidParams, "heightMap");
        refused("boom.wav", "this is text", AssetImportCode::InvalidParams, "heightMap");
    }

    TEST_F(AssetImportTest, AHeightMapOfAPictureTakesNoSpriteAndAHeightMapSourceIsTakenAsItIs) {
        AssetImportRequest withSprite = Request(Source("hill.png", BlankPng(3, 3, 16, kPngGray, 2)), {}, {}, "hill");
        withSprite.heightMap = true;
        ExpectRefused(withSprite, AssetImportCode::InvalidParams, "sprite");

        AssetImportRequest map = Request(Source("flat.r16", String(18, '\0')));
        map.heightMap = true;
        const auto imported = Import(map);

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->path, "assets/terrain/flat.r16");
    }

    TEST_F(AssetImportTest, AModelIsImportedWithWhatTheEngineMakesOfIt) {
        const String model = Source("rock.glb", ModelBytes());

        const auto imported = Import(Request(model));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        const ModelReport& report = Require(imported->model);
        EXPECT_EQ(report.counts.meshes, 1u);
        EXPECT_EQ(report.counts.triangles, 1u);
        EXPECT_EQ(report.counts.vertices, 3u);
        EXPECT_TRUE(report.warnings.empty());
        EXPECT_EQ(ReadFile(InGame("assets/models/rock.glb")), ReadFile(Path(model)));
    }

    TEST_F(AssetImportTest, AModelWithAWarningIsImportedAndListsIt) {
        const String model = Source("points.glb", ModelBytes(R"("mode":0)"));

        const auto imported = Import(Request(model));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(Require(imported->model).warnings.size(), 1u);
    }

    TEST_F(AssetImportTest, AModelTheImporterRefusesIsRefusedWithItsSentenceAndNothingIsWritten) {
        const Vector<uint8_t> draco = GlbBuilder().Build(R"("extensionsRequired":["KHR_draco_mesh_compression"])");
        const Vector<uint8_t> twoBuffers = GlbBuilder().Build(R"("buffers":[{"byteLength":4},{"byteLength":4}])");
        for (const Vector<uint8_t>* bytes : {&draco, &twoBuffers}) {
            const auto refused = ImportGlb({bytes->data(), bytes->size()});
            ASSERT_FALSE(refused.has_value());
            ExpectRefused(Request(Source("bad.glb", String(reinterpret_cast<const char*>(bytes->data()), bytes->size()))), AssetImportCode::UnsupportedAsset, StringView(refused.error()));
        }
    }

    TEST_F(AssetImportTest, AFolderOutsideTheAssetsIsRefused) {
        const String picture = PictureSource("hero.png");

        for (const char* folder : {"assets/../config", "../assets", "assets/..", "config", "config/ui", "assets2", "assetsx/ui", "/abs/assets", "assets\\ui", "assets//ui", "assets/a b",
                                   "assets/ui/./x", "assets/.hidden", "C:/assets", "textures", "a/assets", "/"}) {
            ExpectRefused(Request(picture, folder), AssetImportCode::InvalidParams, "assets");
        }
        ExpectRefused(Request(picture, "assets/a/b/c/d/e/f/g/h/i"), AssetImportCode::InvalidParams, "deep");
        EXPECT_TRUE(Import(Request(picture, "assets/a/b/c/d/e/f/g/h")).has_value());
    }

    TEST_F(AssetImportTest, AFolderInAnotherCaseIsTakenInTheDisksSpelling) {
        MakeDirectory(InGame("assets/textures"));
        MakeDirectory(_dir / "game" / "engine" / "assets" / "Shared" / "Icons");
        const String picture = PictureSource("hero.png");

        const auto own = Import(Request(picture, "assets/Textures/New", "", "Hero"));
        const auto lower = Import(Request(picture, "assets/shared/icons"));

        ASSERT_TRUE(own.has_value()) << own.error().message.c_str();
        ASSERT_TRUE(lower.has_value()) << lower.error().message.c_str();
        EXPECT_EQ(own->path, "assets/textures/New/hero.png");
        EXPECT_EQ(Require(_library.GetSprite("Hero"_intern)).texturePath.ToStringView(), "assets/textures/New/hero.png");
        EXPECT_TRUE(IsFile(InGame("assets/textures/New/hero.png")));
        EXPECT_EQ(lower->path, "assets/Shared/Icons/hero.png");
        EXPECT_TRUE(IsFile(InGame("assets/Shared/Icons/hero.png")));
    }

    TEST_F(AssetImportTest, AFolderTwoLayersSpellDifferentlyIsTakenAsTheHigherOneSpellsIt) {
        MakeDirectory(InGame("assets/textures"));
        MakeDirectory(_dir / "game" / "engine" / "assets" / "Textures");

        const auto imported = Import(Request(PictureSource("hero.png"), "assets/Textures", "", "Hero"));

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_EQ(imported->path, "assets/textures/hero.png");
        EXPECT_EQ(Require(_library.GetSprite("Hero"_intern)).texturePath.ToStringView(), "assets/textures/hero.png");
        EXPECT_TRUE(IsFile(InGame("assets/textures/hero.png")));
    }

    TEST_F(AssetImportTest, ANameThatIsNoFileNameIsRefused) {
        const String picture = PictureSource("hero.png");
        const String spaced = PictureSource("my photo.png");

        for (const char* name : {"a b", "a/b", "..", ".x", "x.", "a..b", "a\\b", "ü", "a:b"}) {
            ExpectRefused(Request(picture, "", name), AssetImportCode::InvalidParams, "name");
        }
        ExpectRefused(Request(picture, "", String(kMaxImportNameLength + 1, 'a')), AssetImportCode::InvalidParams, "name");
        ExpectRefused(Request(spaced), AssetImportCode::InvalidParams, "give name");
        EXPECT_TRUE(Import(Request(spaced, "", "my_photo")).has_value());
    }

    TEST_F(AssetImportTest, ANameAnyLayerHasIsRefusedAndNothingIsReplaced) {
        const String picture = PictureSource("hero.png");
        WriteFile(InGame("assets/textures/hero.png"), "game");
        WriteFile(_dir / "game" / "engine" / "assets" / "textures" / "moon.png", "engine");
        WriteFile(InGame("assets/textures/Star.png"), "case");

        ExpectRefused(Request(picture), AssetImportCode::AssetExists, "taken");
        ExpectRefused(Request(picture, "", "moon"), AssetImportCode::AssetExists, "taken");
        ExpectRefused(Request(picture, "", "star"), AssetImportCode::AssetExists, "taken");
        ExpectRefused(Request(picture, "", "STAR"), AssetImportCode::AssetExists, "taken");
        EXPECT_EQ(ReadFile(InGame("assets/textures/hero.png")), "game");
        EXPECT_TRUE(Import(Request(picture, "", "other")).has_value());
    }

    TEST_F(AssetImportTest, ASpriteNameTheLibraryHasIsRefusedBeforeAnythingIsWritten) {
        const String picture = PictureSource("hero.png");
        SpriteEntry taken;
        taken.name = "Hero"_intern;
        taken.texturePath = "assets/old.png"_intern;
        _library.AddOrUpdate(taken);

        ExpectRefused(Request(picture, "", "", "Hero"), AssetImportCode::SpriteExists, "Hero");
    }

    TEST_F(AssetImportTest, ASpriteNameTheLibraryHasInOtherLettersIsRefused) {
        const String picture = PictureSource("hero.png");
        SpriteEntry taken;
        taken.name = "Hero"_intern;
        taken.texturePath = "assets/old.png"_intern;
        _library.AddOrUpdate(taken);

        ExpectRefused(Request(picture, "", "", "hero"), AssetImportCode::SpriteExists, "from 'Hero'");
    }

    TEST_F(AssetImportTest, ASpriteEntryThatCannotBeMadeIsRefused) {
        const String picture = PictureSource("hero.png");
        const String sound = SoundSource("boom.wav");

        ExpectRefused(Request(sound, "", "", "Boom"), AssetImportCode::InvalidParams, "picture");
        ExpectRefused(Request(picture, "", "", "a b"), AssetImportCode::InvalidParams, "sprite name");
        ExpectRefused(Request(picture, "", "", "a.b"), AssetImportCode::InvalidParams, "sprite name");
        ExpectRefused(Request(picture, "", "", String(kMaxSpriteNameLength + 1, 'a')), AssetImportCode::InvalidParams, "sprite name");

        const auto withoutLibrary = ImportAsset(Files(), Request(picture, "", "", "Hero"), AssetImportServices{nullptr, _save, _evicted, _reloaded});
        ASSERT_FALSE(withoutLibrary.has_value());
        EXPECT_EQ(withoutLibrary.error().code, AssetImportCode::InvalidParams);
        EXPECT_FALSE(IsFile(InGame("assets/textures/hero.png")));
    }

    TEST_F(AssetImportTest, AFolderThatIsALinkNeverLeadsTheWriteOutsideTheAssets) {
        const String picture = PictureSource("hero.png");
        MakeDirectory(_dir / "outside");
        CreateSymlink(InGame("assets/shared"), _dir / "outside");

        ExpectRefused(Request(picture, "assets/shared"), AssetImportCode::ImportFailed, "symbolic link");
        ExpectRefused(Request(picture, "assets/shared/deeper"), AssetImportCode::ImportFailed, "symbolic link");
        EXPECT_FALSE(PathExists(_dir / "outside" / "hero.png"));
        EXPECT_FALSE(PathExists(_dir / "outside" / "deeper"));
    }

    TEST_F(AssetImportTest, WithAContentOverlayTheFileLandsInTheOverlay) {
        const String picture = PictureSource("hero.png");
        FileSystem overlaid;
        overlaid.AddContentRoot(_dir / "game" / "engine");
        overlaid.AddContentRoot(_dir / "game");
        const auto set = overlaid.SetContentOverlay(_dir / "overlay");
        ASSERT_TRUE(set.has_value()) << set.error().c_str();
        overlaid.Initialize();

        const auto imported = ImportAsset(overlaid, Request(picture), AssetImportServices{&_library, _save, _evicted, _reloaded});

        ASSERT_TRUE(imported.has_value()) << imported.error().message.c_str();
        EXPECT_TRUE(IsFile(_dir / "overlay" / "assets" / "textures" / "hero.png"));
        EXPECT_FALSE(PathExists(InGame("assets/textures/hero.png")));
        EXPECT_TRUE(overlaid.Exists("assets/textures/hero.png"));
    }

    TEST_F(AssetImportTest, ANameTheOverlayHasIsTaken) {
        const String picture = PictureSource("hero.png");
        WriteFile(_dir / "overlay" / "assets" / "textures" / "hero.png", "overlay");
        FileSystem overlaid;
        overlaid.AddContentRoot(_dir / "game" / "engine");
        overlaid.AddContentRoot(_dir / "game");
        ASSERT_TRUE(overlaid.SetContentOverlay(_dir / "overlay").has_value());
        overlaid.Initialize();

        const auto imported = ImportAsset(overlaid, Request(picture), AssetImportServices{&_library, _save, _evicted, _reloaded});

        ASSERT_FALSE(imported.has_value());
        EXPECT_EQ(imported.error().code, AssetImportCode::AssetExists);
        EXPECT_EQ(ReadFile(_dir / "overlay" / "assets" / "textures" / "hero.png"), "overlay");
    }

}  // namespace BECore::Tests
