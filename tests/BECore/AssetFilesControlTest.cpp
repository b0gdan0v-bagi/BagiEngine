#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlFileTouches.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/SyntheticTree.h>
#include <BECore/Terrain/TerrainShaping.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/GlbBuilder.h>
#include <Common/PngBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetInspector/AssetFilesControl.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/TextureEditor/SpriteImage.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kPictureWidth = 6;
        constexpr uint32_t kPictureHeight = 4;

        /// What the widget's library save does here: the sprites into a file the test reads back
        struct LibraryFile {
            TextureLibrary* library = nullptr;
            Path file;
            bool succeed = true;

            bool operator()() const {
                if (!succeed) {
                    return false;
                }
                XmlDocument document;
                return document.LoadFromString("<config/>") && library->WriteInto(document.GetRoot().GetPugiNode()) && document.SaveToFile(file);
            }
        };

        struct RescanRecorder : SubscriptionHolder {
            RescanRecorder() {
                Subscribe<EditorCommandEvent, &RescanRecorder::OnCommand>(this);
            }

            void OnCommand(const EditorCommandEvent& event) {
                rescans += event.commandId == EditorCommandIds::kAssetBrowserRescan ? 1 : 0;
            }

            int rescans = 0;
        };

        struct MoveRecorder : SubscriptionHolder {
            MoveRecorder() {
                Subscribe<AssetMovedEvent, &MoveRecorder::OnMoved>(this);
            }

            void OnMoved(const AssetMovedEvent& event) {
                gone.push_back(String(event.oldPath.ToStringView()));
                EXPECT_TRUE(event.newPath.Empty());
            }

            Vector<String> gone;
        };

        /// A model of one mesh with one triangle; @p pointPrimitive adds a primitive of points, which the import skips with a warning
        String ModelBytes(bool pointPrimitive = false) {
            GlbBuilder glb;
            const uint32_t triangle = glb.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
            const String points = pointPrimitive ? Format(R"(,{{"attributes":{{"POSITION":{}}},"mode":0}})", triangle) : String();
            const Vector<uint8_t> bytes = glb.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}}}}{}]}}])", triangle, points));
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        String GridModelBytes() {
            const Vector<uint8_t> bytes = MakeGridGlb();
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        String RefusedModelBytes() {
            const Vector<uint8_t> bytes = GlbBuilder().Build(R"("extensionsRequired":["KHR_draco_mesh_compression"])");
            return String(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        String Params(StringView source, StringView extra = {}) {
            return Format("{{\"source\":\"{}\"{}{}}}", source, extra.empty() ? "" : ",", extra);
        }

    }  // namespace

    /// `asset_list`, `asset_import`, `asset_delete` and `model_check` of a widget over a game folder of its own, a sprite library over a temporary file and a folder of sources outside the content
    class AssetFilesControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("assetfilescontrol");
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "game" / "assets");
            MakeDirectory(_dir / "game" / "config");
            MakeDirectory(_dir / "engine" / "assets");
            MakeDirectory(_dir / "src");
            WriteFile(_dir / "game" / "assets/old.ttf", "x");
            // As a game on the engine: the game's root is the top layer and the only one a delete touches
            _fileSystem.AddContentRoot(_dir / "engine");
            _fileSystem.AddContentRoot(_dir / "game");
            _fileSystem.Initialize();
            _file.library = &_library;
            _file.file = _dir / "library.xml";
            RegisterControlBuiltins(_service);

            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetEviction([this](StringView path) { _evicted.push_back(String(path)); });
            _widget->GetHost().SetModelReload([this](PoolString path) { _reloaded.push_back(String(path.ToStringView())); });
            _widget->SetTextureLibrary(_library, [this]() { return _file(); });
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            RemoveDirectory(_dir);
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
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

        String Source(StringView name, StringView text) {
            const Path file = _dir / "src" / name;
            WriteFile(file, text);
            return String(file.View());
        }

        Path _dir;
        FileSystem _fileSystem;
        TextureLibrary _library;
        LibraryFile _file;
        Vector<String> _evicted;
        Vector<String> _reloaded;
        ControlService _service;
        IntrusivePtr<AssetInspectorWidget> _widget;
    };

    TEST_F(AssetFilesControlTest, AnImportedPictureIsListedAndNeedsNoSpriteEntry) {
        const ControlReply imported = Call("asset_import", Params(PictureSource("hero.png")));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(imported.Result(), "path"), "assets/textures/hero.png");
        EXPECT_EQ(StringOf(imported.Result(), "kind"), "Texture");
        EXPECT_EQ(IntOf(imported.Result(), "width"), kPictureWidth);
        EXPECT_EQ(IntOf(imported.Result(), "height"), kPictureHeight);
        EXPECT_EQ(BoolOf(imported.Result(), "savedLibrary"), false);
        EXPECT_FALSE(MemberOf(imported.Result(), "sprite").IsValid());
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/textures/hero.png"));
        EXPECT_TRUE(_library.GetAll().empty());
        EXPECT_EQ(_evicted, (Vector<String>{"assets/textures/hero.png"}));

        const ControlReply listed = Call("asset_list", R"({"kind":"texture"})");
        ASSERT_TRUE(listed.IsOk()) << listed.ErrorMessage().c_str();
        EXPECT_EQ(listed.Result().Raw(), R"({"assets":[{"kind":"Texture","path":"assets/textures/hero.png","sprites":[]}],"total":1,"truncated":false})");
    }

    TEST_F(AssetFilesControlTest, ASpriteNameMakesAnEntryThatTheLibraryFileHoldsAndTheListingNames) {
        const ControlReply imported = Call("asset_import", Params(PictureSource("hero.png"), R"("folder":"assets/art","name":"queen","sprite":"queen_idle")"));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(imported.Result(), "path"), "assets/art/queen.png");
        EXPECT_EQ(StringOf(imported.Result(), "sprite"), "queen_idle");
        EXPECT_EQ(BoolOf(imported.Result(), "savedLibrary"), true);
        const SpriteEntry* const entry = _library.GetSprite("queen_idle"_intern);
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->texturePath.ToStringView(), "assets/art/queen.png");
        EXPECT_NE(ReadFile(_file.file).find("queen_idle"), String::npos);

        const ControlReply listed = Call("asset_list", R"({"folder":"assets/art"})");
        EXPECT_EQ(listed.Result().Raw(), R"({"assets":[{"kind":"Texture","path":"assets/art/queen.png","sprites":["queen_idle"]}],"total":1,"truncated":false})");
    }

    TEST_F(AssetFilesControlTest, EachRefusalHasItsCodeOverTheWireAndLeavesTheContentAlone) {
        const String picture = PictureSource("hero.png");
        const String script = Source("run.luau", "print(1)");
        const String font = Source("serif.ttf", String("\0\1\0\0............", 16));
        ASSERT_TRUE(Call("asset_import", Params(picture, R"("sprite":"hero")")).IsOk());
        const size_t sprites = _library.GetAll().size();
        _evicted.clear();

        struct Case {
            String params;
            StringView code;
        };
        const Vector<Case> cases = {
            {Params("relative/hero.png"), "invalid_params"},
            {Params(Format("{}/missing.png", (_dir / "src").View())), "source_not_found"},
            {Params(script), "unsupported_asset"},
            {Params(picture), "asset_exists"},
            {Params(picture, R"("name":"other","sprite":"hero")"), "sprite_exists"},
            {Params(font, R"("sprite":"serif")"), "invalid_params"},
            {Params(picture, R"("folder":"assets/../config","name":"other")"), "invalid_params"},
            {Params(picture, R"("name":"bad name")"), "invalid_params"},
            {R"({"name":"x"})", "invalid_params"},
            {Params(picture, R"("name":7)"), "invalid_params"},
        };
        for (const Case& item : cases) {
            const ControlReply reply = Call("asset_import", item.params);
            EXPECT_EQ(reply.ErrorCode(), item.code) << item.params.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_FALSE(reply.ErrorMessage().empty());
        }
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/textures/other.png"));
        EXPECT_EQ(_library.GetAll().size(), sprites);
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetFilesControlTest, AnImportedModelAnswersWhatTheEngineMadeOfIt) {
        const ControlReply imported = Call("asset_import", Params(Source("rock.glb", ModelBytes())));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(imported.Result(), "path"), "assets/models/rock.glb");
        const JsonView model = MemberOf(imported.Result(), "model");
        EXPECT_EQ(IntOf(model, "meshes"), 1);
        EXPECT_EQ(IntOf(model, "triangles"), 1);
        EXPECT_EQ(IntOf(model, "vertices"), 3);
        EXPECT_EQ(RawOf(model, "warnings"), "[]");
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/models/rock.glb"));
        EXPECT_FALSE(MemberOf(Call("asset_import", Params(PictureSource("hero.png"))).Result(), "model").IsValid());
    }

    TEST_F(AssetFilesControlTest, AnImportedModelWithAWarningListsIt) {
        const ControlReply imported = Call("asset_import", Params(Source("points.glb", ModelBytes(true))));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(MemberOf(MemberOf(imported.Result(), "model"), "warnings").Size(), 1u);
    }

    TEST_F(AssetFilesControlTest, AModelTheEngineRefusesIsNotImported) {
        const ControlReply reply = Call("asset_import", Params(Source("bad.glb", RefusedModelBytes())));

        EXPECT_EQ(reply.ErrorCode(), AssetFilesControlErrors::kUnsupportedAsset);
        EXPECT_NE(reply.ErrorMessage().find("KHR_draco_mesh_compression"), String::npos) << reply.ErrorMessage().c_str();
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/models/bad.glb"));
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetFilesControlTest, ModelCheckAnswersACountedFileOfThisMachineAndWritesNothing) {
        const ControlReply reply = Call("model_check", Params(Source("rock.glb", ModelBytes(true))));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "ok"), true);
        EXPECT_FALSE(MemberOf(reply.Result(), "error").IsValid());
        const JsonView model = MemberOf(reply.Result(), "model");
        EXPECT_EQ(IntOf(model, "meshes"), 1);
        EXPECT_EQ(IntOf(model, "triangles"), 1);
        EXPECT_EQ(IntOf(model, "materials"), 0);
        EXPECT_EQ(MemberOf(model, "warnings").Size(), 1u);
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/models/rock.glb"));
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetFilesControlTest, ModelCheckOfARefusedFileIsAnAnswerWithTheSentence) {
        const ControlReply reply = Call("model_check", Params(Source("bad.glb", RefusedModelBytes())));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "ok"), false);
        EXPECT_NE(StringOf(reply.Result(), "error").find("KHR_draco_mesh_compression"), String::npos) << String(reply.Text()).c_str();
        EXPECT_FALSE(MemberOf(reply.Result(), "model").IsValid());
        EXPECT_TRUE(_library.GetAll().empty());
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/models/bad.glb"));
    }

    TEST_F(AssetFilesControlTest, ModelCheckReadsAVirtualPathOfTheGame) {
        MakeDirectory(_dir / "game" / "assets" / "models");
        WriteFile(_dir / "game" / "assets/models/inside.glb", ModelBytes());
        _fileSystem.Initialize();

        const ControlReply reply = Call("model_check", Params("assets/models/inside.glb"));

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(reply.Result(), "ok"), true);
        EXPECT_EQ(IntOf(MemberOf(reply.Result(), "model"), "meshes"), 1);
    }

    TEST_F(AssetFilesControlTest, ModelCheckRefusesWhatIsNoModelFileOfThisMachineOrTheGame) {
        const String picture = PictureSource("hero.png");
        const String big = Source("big.glb", "x");
        ResizeFile(Path(big), kMaxImportBytes + 1);
        struct Case {
            String params;
            StringView code;
        };
        const Vector<Case> cases = {
            {Params(Format("{}/missing.glb", (_dir / "src").View())), "source_not_found"},
            {Params("assets/models/missing.glb"), "source_not_found"},
            {Params(picture), "unsupported_asset"},
            {Params("relative/rock.glb"), "invalid_params"},
            {Params("config/rock.glb"), "invalid_params"},
            {Params("assets/../config/rock.glb"), "invalid_params"},
            {Params(big), "invalid_params"},
            {R"({})", "invalid_params"},
            {R"({"source":7})", "invalid_params"},
            {Params("/x.glb", R"("folder":"assets")"), "invalid_params"},
        };
        for (const Case& item : cases) {
            const ControlReply reply = Call("model_check", item.params);
            EXPECT_EQ(reply.ErrorCode(), item.code) << item.params.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_FALSE(reply.ErrorMessage().empty());
        }
    }

    TEST_F(AssetFilesControlTest, LevelsAreMadeInPlaceReloadedAndRemovedAgain) {
        MakeDirectory(_dir / "game" / "assets/models");
        WriteFile(_dir / "game" / "assets/models/tree.glb", GridModelBytes());
        const auto triangles = [](JsonView levels, size_t level) {
            size_t index = 0;
            for (const JsonView item : levels.Items()) {
                if (index++ == level) {
                    return IntOf(item, "triangles");
                }
            }
            return decltype(IntOf(levels, "triangles")){};
        };

        const ControlReply made = Call("model_make_lods", R"({"path":"assets/models/tree.glb"})");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        const JsonView levels = MemberOf(made.Result(), "levels");
        ASSERT_EQ(levels.Size(), 3u);
        EXPECT_EQ(triangles(levels, 0), 128);
        EXPECT_LT(triangles(levels, 1), 128);
        EXPECT_EQ(_reloaded, (Vector<String>{"assets/models/tree.glb"}));
        const ControlReply checked = Call("model_check", Params("assets/models/tree.glb"));
        EXPECT_EQ(MemberOf(MemberOf(checked.Result(), "model"), "levels").Size(), 3u);

        const ControlReply removed = Call("model_make_lods", R"({"path":"assets/models/tree.glb","levels":1})");
        ASSERT_TRUE(removed.IsOk()) << removed.ErrorMessage().c_str();
        EXPECT_EQ(MemberOf(removed.Result(), "levels").Size(), 1u);
        const ControlReply after = Call("model_check", Params("assets/models/tree.glb"));
        EXPECT_EQ(IntOf(MemberOf(after.Result(), "model"), "triangles"), 128);
    }

    TEST_F(AssetFilesControlTest, LevelsMadeElsewhereAreReplacedOnlyWhenAsked) {
        MakeDirectory(_dir / "game" / "assets/models");
        const Vector<uint8_t> foreign = MakeForeignLodGlb();
        const Path file = _dir / "game" / "assets/models/foreign.glb";
        WriteFile(file, StringView(reinterpret_cast<const char*>(foreign.data()), foreign.size()));

        const ControlReply refused = Call("model_make_lods", R"({"path":"assets/models/foreign.glb"})");
        EXPECT_EQ(refused.ErrorCode(), "unsupported_asset");
        EXPECT_TRUE(Contains(refused.ErrorMessage(), "replace")) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFileBytes(file), foreign);

        const ControlReply replaced = Call("model_make_lods", R"({"path":"assets/models/foreign.glb","replace":true})");
        ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        EXPECT_EQ(MemberOf(replaced.Result(), "levels").Size(), 3u);
        EXPECT_EQ(MemberOf(replaced.Result(), "warnings").Size(), 1u);
    }

    TEST_F(AssetFilesControlTest, ARefusedRequestForLevelsLeavesTheFileAsItWas) {
        const String grid = GridModelBytes();
        MakeDirectory(_dir / "game" / "assets/models");
        MakeDirectory(_dir / "engine" / "assets/models");
        WriteFile(_dir / "game" / "assets/models/tree.glb", grid);
        WriteFile(_dir / "game" / "assets/models/small.glb", ModelBytes());
        WriteFile(_dir / "engine" / "assets/models/shared.glb", grid);

        const struct {
            StringView params;
            StringView code;
        } cases[] = {
            {R"({"path":"assets/models/tree.glb","ratios":[0.2,0.5]})", "invalid_params"},
            {R"({"path":"assets/models/tree.glb","screenSizes":["a"]})", "invalid_params"},
            {R"({"path":"assets/models/tree.glb","ratios":[1e300]})", "invalid_params"},
            {R"({"path":"assets/models/tree.glb","levels":1.5})", "invalid_params"},
            {R"({"path":"assets/models/tree.glb","count":2})", "invalid_params"},
            {R"({"path":"assets/models/tree.glb","replace":1})", "invalid_params"},
            {R"({"path":"models/tree.glb"})", "invalid_params"},
            {R"({"path":"assets/old.ttf"})", "unsupported_asset"},
            {R"({"path":"assets/models/small.glb"})", "unsupported_asset"},
            {R"({"path":"assets/models/none.glb"})", "asset_not_found"},
            {R"({"path":"assets/models/shared.glb"})", "asset_protected"},
        };
        for (const auto& item : cases) {
            const ControlReply reply = Call("model_make_lods", item.params);
            EXPECT_EQ(reply.ErrorCode(), item.code) << String(item.params).c_str() << ": " << reply.ErrorMessage().c_str();
        }
        EXPECT_EQ(ReadFile(_dir / "game" / "assets/models/tree.glb"), grid);
        EXPECT_EQ(ReadFile(_dir / "engine" / "assets/models/shared.glb"), grid);
        EXPECT_TRUE(_reloaded.empty());
    }

    TEST_F(AssetFilesControlTest, ALibraryThatDoesNotSaveIsImportFailedAndTheCopyIsGone) {
        _file.succeed = false;

        const ControlReply reply = Call("asset_import", Params(PictureSource("hero.png"), R"("sprite":"hero")"));

        EXPECT_EQ(reply.ErrorCode(), AssetFilesControlErrors::kImportFailed);
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/textures/hero.png"));
    }

    TEST_F(AssetFilesControlTest, ListedKindsFoldersLimitsAndBadParamsAreAnswered) {
        ASSERT_TRUE(Call("asset_import", Params(PictureSource("hero.png"))).IsOk());

        const ControlReply fonts = Call("asset_list", R"({"kind":"Font","name":"OLD"})");
        EXPECT_EQ(fonts.Result().Raw(), R"({"assets":[{"kind":"Font","path":"assets/old.ttf"}],"total":1,"truncated":false})");
        const ControlReply cut = Call("asset_list", R"({"limit":1})");
        EXPECT_EQ(IntOf(cut.Result(), "total"), 2);
        EXPECT_EQ(BoolOf(cut.Result(), "truncated"), true);

        const ControlReply kind = Call("asset_list", R"({"kind":"Texure"})");
        EXPECT_EQ(kind.ErrorCode(), "invalid_params");
        EXPECT_NE(kind.ErrorMessage().find("Texture, Font, Sound"), String::npos) << kind.ErrorMessage().c_str();
        EXPECT_EQ(Call("asset_list", R"({"limit":0})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("asset_list", R"({"limit":"3"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("asset_list", R"({"kind":3})").ErrorCode(), "invalid_params");
        const ControlReply unknown = Call("asset_list", R"({"king":"Font"})");
        EXPECT_EQ(unknown.ErrorCode(), "invalid_params");
        EXPECT_NE(unknown.ErrorMessage().find("king"), String::npos);
        const ControlReply unknownImport = Call("asset_import", R"({"source":"/x","sprites":"a"})");
        EXPECT_EQ(unknownImport.ErrorCode(), "invalid_params");
        EXPECT_NE(unknownImport.ErrorMessage().find("sprites"), String::npos);
    }

    TEST_F(AssetFilesControlTest, AFileNothingNamesIsDeletedAndTheViewsAreTold) {
        ASSERT_TRUE(Call("asset_import", Params(PictureSource("hero.png"))).IsOk());
        MakeDirectory(_dir / "game" / "assets" / "scripts");
        WriteFile(_dir / "game" / "assets/scripts/dead.luau", "return {}");
        _evicted.clear();
        MoveRecorder moves;
        RescanRecorder recorder;

        const ControlReply picture = Call("asset_delete", R"({"path":"assets/textures/hero.png"})");
        const ControlReply script = Call("asset_delete", R"({"path":"assets/scripts/dead.luau"})");

        ASSERT_TRUE(picture.IsOk()) << picture.ErrorMessage().c_str();
        EXPECT_EQ(picture.Result().Raw(), R"({"lowerLayerShows":false,"path":"assets/textures/hero.png"})");
        ASSERT_TRUE(script.IsOk()) << script.ErrorMessage().c_str();
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/textures/hero.png"));
        EXPECT_FALSE(IsFile(_dir / "game" / "assets/scripts/dead.luau"));
        const Vector<String> deleted = {"assets/textures/hero.png", "assets/scripts/dead.luau"};
        EXPECT_EQ(_evicted, deleted);
        EXPECT_EQ(moves.gone, deleted);
        EXPECT_EQ(recorder.rescans, 2);
    }

    TEST_F(AssetFilesControlTest, AFileThatContentOrAScriptNamesStaysAndTheRefusalListsTheUsers) {
        ASSERT_TRUE(Call("asset_import", Params(PictureSource("hero.png"))).IsOk());
        MakeDirectory(_dir / "game" / "assets" / "scripts");
        WriteFile(_dir / "game" / "assets/scripts/hit.wav.luau", "return {}");
        WriteFile(_dir / "game" / "assets/scripts/play.luau", "local font = \"assets/OLD.ttf\"");
        WriteFile(_dir / "game" / "config/Deck.xml", "<config><card back=\"assets/textures/hero.png\"/></config>");

        const ControlReply byContent = Call("asset_delete", R"({"path":"assets/textures/hero.png"})");
        const ControlReply byScript = Call("asset_delete", R"({"path":"assets/old.ttf"})");

        EXPECT_EQ(byContent.ErrorCode(), AssetFilesControlErrors::kAssetInUse);
        EXPECT_NE(byContent.ErrorMessage().find("config/Deck.xml line 1"), String::npos) << byContent.ErrorMessage().c_str();
        EXPECT_EQ(byScript.ErrorCode(), AssetFilesControlErrors::kAssetInUse);
        EXPECT_NE(byScript.ErrorMessage().find("assets/scripts/play.luau line 1"), String::npos) << byScript.ErrorMessage().c_str();
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/textures/hero.png"));
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/old.ttf"));
    }

    TEST_F(AssetFilesControlTest, AHeightMapThatATileNamesIsKeptUntilTheTileLetsGo) {
        const auto flat = MakeFlatR16(3);
        ASSERT_TRUE(flat.has_value());
        ASSERT_TRUE(Call("asset_import", Params(Source("hill.r16", StringView(reinterpret_cast<const char*>(flat->data()), flat->size())))).IsOk());
        WriteFile(_dir / "game" / "config/Ground.xml", "<node><component type=\"TerrainComponent\" heightMap=\"assets/terrain/hill.r16\"/></node>");

        const ControlReply listed = Call("asset_list", R"({"kind":"heightmap"})");
        const ControlReply used = Call("asset_delete", R"({"path":"assets/terrain/hill.r16"})");

        EXPECT_EQ(listed.Result().Raw(), R"({"assets":[{"kind":"HeightMap","path":"assets/terrain/hill.r16"}],"total":1,"truncated":false})");
        EXPECT_EQ(used.ErrorCode(), AssetFilesControlErrors::kAssetInUse);
        EXPECT_NE(used.ErrorMessage().find("config/Ground.xml line 1"), String::npos) << used.ErrorMessage().c_str();

        WriteFile(_dir / "game" / "config/Ground.xml", "<node/>");
        EXPECT_TRUE(Call("asset_delete", R"({"path":"assets/terrain/hill.r16"})").IsOk());
        EXPECT_FALSE(PathExists(_dir / "game" / "assets/terrain/hill.r16"));
    }

    TEST_F(AssetFilesControlTest, ASourceThatCannotBeReadKeepsTheFile) {
        WriteFile(_dir / "game" / "config/Wide.xml", String("<\0c\0", 4));

        const ControlReply reply = Call("asset_delete", R"({"path":"assets/old.ttf"})");

        EXPECT_EQ(reply.ErrorCode(), AssetFilesControlErrors::kCheckIncomplete);
        EXPECT_NE(reply.ErrorMessage().find("config/Wide.xml"), String::npos) << reply.ErrorMessage().c_str();
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/old.ttf"));
    }

    TEST_F(AssetFilesControlTest, AnUnsavedDocumentKeepsEveryFile) {
        const EditorDocumentsHandle dirty = CoreManager::GetEditorDocuments().Add([](Vector<EditorDocumentState>& out) {
            EditorDocumentState state;
            state.id = "scene:Main";
            state.dirty = true;
            out.push_back(std::move(state));
        });

        const ControlReply reply = Call("asset_delete", R"({"path":"assets/old.ttf"})");

        EXPECT_EQ(reply.ErrorCode(), AssetFilesControlErrors::kUnsavedChanges);
        EXPECT_NE(reply.ErrorMessage().find("scene:Main"), String::npos) << reply.ErrorMessage().c_str();
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/old.ttf"));
    }

    TEST_F(AssetFilesControlTest, WhatIsNoFileOfTheGamesAssetsIsNotDeleted) {
        WriteFile(_dir / "engine" / "assets/base.ttf", "x");
        WriteFile(_dir / "game" / "config/UIStrings.xml", "<strings/>");
        WriteFile(_dir / "game" / "assets/notes.txt", "x");
        _fileSystem.Initialize();

        struct Case {
            String path;
            StringView code;
        };
        const Vector<Case> cases = {
            {"assets/base.ttf", AssetFilesControlErrors::kAssetProtected},
            {"assets/notes.txt", AssetFilesControlErrors::kAssetProtected},
            {"assets/OLD.ttf", AssetInspectorControlErrors::kAssetNotFound},
            {"assets/missing.ttf", AssetInspectorControlErrors::kAssetNotFound},
            {"assets/../config/UIStrings.xml", AssetInspectorControlErrors::kAssetNotFound},
            {"config/UIStrings.xml", "invalid_params"},
        };
        for (const Case& item : cases) {
            const ControlReply reply = Call("asset_delete", Format("{{\"path\":\"{}\"}}", item.path));
            EXPECT_EQ(reply.ErrorCode(), item.code) << item.path.c_str() << ": " << reply.ErrorMessage().c_str();
            EXPECT_FALSE(reply.ErrorMessage().empty());
        }
        EXPECT_EQ(Call("asset_delete", R"({"path":"assets/old.ttf","force":true})").ErrorCode(), "invalid_params");
        EXPECT_TRUE(IsFile(_dir / "engine" / "assets/base.ttf"));
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/notes.txt"));
        EXPECT_TRUE(IsFile(_dir / "game" / "assets/old.ttf"));
        EXPECT_TRUE(IsFile(_dir / "game" / "config/UIStrings.xml"));
        EXPECT_TRUE(_evicted.empty());
    }

    TEST_F(AssetFilesControlTest, AMadeFileIsAnsweredAsAnImportAndAMemberOfTheOtherSortIsRefused) {
        const ControlReply made = Call("asset_make", R"({"kind":"circle","name":"ball","size":16,"sprite":"ball"})");

        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(made.Result(), "path"), "assets/textures/ball.png");
        EXPECT_EQ(IntOf(made.Result(), "width"), 16);
        EXPECT_EQ(StringOf(made.Result(), "sprite"), "ball");
        EXPECT_EQ(_evicted, (Vector<String>{"assets/textures/ball.png"}));

        EXPECT_EQ(Call("asset_make", R"({"kind":"circle","name":"ball"})").ErrorCode(), "asset_exists");
        EXPECT_EQ(Call("asset_make", R"({"kind":"beep","name":"b","size":16})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("asset_make", R"({"kind":"beep","name":"b","pitch":"high"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("asset_make", R"({"kind":"beep"})").ErrorCode(), "invalid_params");
    }

    TEST_F(AssetFilesControlTest, AHeightMapIsMadeFlatAndImportedFromASixteenBitPicture) {
        const Vector<uint8_t> black(size_t{5} * 5 * 2, 0);
        const String picture = Source("ridge.png", BuildPng(5, 5, 16, kPngGray, {black.data(), black.size()}));

        const ControlReply made = Call("asset_make", R"({"kind":"heightmap","name":"ground","size":5})");
        const ControlReply imported = Call("asset_import", Params(picture, R"("heightMap":true)"));

        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(made.Result(), "path"), "assets/terrain/ground.r16");
        EXPECT_EQ(StringOf(made.Result(), "kind"), "HeightMap");
        EXPECT_EQ(IntOf(made.Result(), "width"), 5);
        EXPECT_EQ(StringOf(imported.Result(), "path"), "assets/terrain/ridge.r16");
        EXPECT_EQ(StringOf(imported.Result(), "kind"), "HeightMap");
        EXPECT_EQ(Call("asset_import", Params(picture, R"("name":"b","heightMap":"yes")")).ErrorCode(), "invalid_params");
        // Without the flag a picture stays a picture
        EXPECT_EQ(StringOf(Call("asset_import", Params(picture)).Result(), "path"), "assets/textures/ridge.png");
    }

    TEST_F(AssetFilesControlTest, TheMethodsAreDescribedAndGoWithTheWidget) {
        const ControlReply methods = Call("list_methods");
        ASSERT_TRUE(methods.IsOk());
        for (const StringView name : {"asset_list", "asset_import", "asset_make", "asset_delete", "model_check"}) {
            const String needle = Format("\"name\":\"{}\"", name);
            EXPECT_NE(methods.Text().find(needle), StringView::npos) << name.data();
        }
        EXPECT_NE(methods.Text().find("\"name\":\"source\""), StringView::npos);

        _widget.Reset();

        EXPECT_EQ(Call("asset_list").ErrorCode(), "unknown_method");
        EXPECT_EQ(Call("asset_import", Params("/x.png")).ErrorCode(), "unknown_method");
        EXPECT_EQ(Call("asset_make").ErrorCode(), "unknown_method");
        EXPECT_EQ(Call("asset_delete", R"({"path":"assets/old.ttf"})").ErrorCode(), "unknown_method");
        EXPECT_EQ(Call("model_check", Params("/x.glb")).ErrorCode(), "unknown_method");
    }

    TEST_F(AssetFilesControlTest, TheJournalHoldsTheImportUnderItsClientAndNotTheList) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto post = [&](StringView method, StringView params) {
            _service.Post(MakeRequestText(1, method, params), [](const String&) {}, client);
            _service.Drain();
        };

        post("asset_list", "{}");
        post("model_check", Params(Source("rock.glb", ModelBytes())));
        post("asset_import", Params(PictureSource("hero.png")));

        ASSERT_EQ(_service.Activity().Size(), 1u);
        EXPECT_EQ(_service.Activity().At(0).method, "asset_import");
        EXPECT_EQ(_service.Activity().At(0).client.Get(), client.Get());
    }

    TEST_F(AssetFilesControlTest, AnImportedAndAMadeFileAreRecordedAsWritesOfTheirClient) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto post = [&](StringView method, StringView params) {
            _service.Post(MakeRequestText(1, method, params), [](const String&) {}, client);
            _service.Drain();
        };

        post("asset_import", Params(PictureSource("hero.png")));
        post("asset_make", R"({"kind":"circle","name":"ball"})");
        post("asset_make", R"({"kind":"circle","name":"ball"})");

        ASSERT_EQ(_service.FileTouches().Size(), 2u);
        EXPECT_EQ(_service.FileTouches().At(0).path, "assets/textures/hero.png");
        EXPECT_EQ(_service.FileTouches().At(1).path, "assets/textures/ball.png");
        EXPECT_EQ(_service.FileTouches().At(1).client.Get(), client.Get());
        EXPECT_TRUE(_service.FileTouches().At(1).pastUndo);

        post("asset_delete", R"({"path":"assets/textures/hero.png"})");

        ASSERT_EQ(_service.FileTouches().Size(), 2u);
        EXPECT_EQ(_service.FileTouches().At(1).path, "assets/textures/hero.png");
        EXPECT_TRUE(_service.FileTouches().At(1).pastUndo);
    }

    TEST_F(AssetFilesControlTest, MadeLevelsOfDetailAreRecordedAsAWriteOfTheirClient) {
        MakeDirectory(_dir / "game" / "assets/models");
        WriteFile(_dir / "game" / "assets/models/tree.glb", GridModelBytes());
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto post = [&](StringView params) {
            _service.Post(MakeRequestText(1, "model_make_lods", params), [](const String&) {}, client);
            _service.Drain();
        };

        post(R"({"path":"assets/models/none.glb"})");
        EXPECT_EQ(_service.FileTouches().Size(), 0u);

        post(R"({"path":"assets/models/tree.glb"})");
        ASSERT_EQ(_service.FileTouches().Size(), 1u);
        EXPECT_EQ(_service.FileTouches().At(0).path, "assets/models/tree.glb");
        EXPECT_EQ(_service.FileTouches().At(0).client.Get(), client.Get());
        EXPECT_TRUE(_service.FileTouches().At(0).pastUndo);
    }

    TEST_F(AssetFilesControlTest, AnImportAsksTheBrowserToListAgainWhereNoWatchReportsIt) {
        RescanRecorder recorder;
        ASSERT_FALSE(_widget->GetHost().IsWatching());

        ASSERT_TRUE(Call("asset_import", Params(PictureSource("hero.png"))).IsOk());
        EXPECT_EQ(recorder.rescans, 1);

        EXPECT_FALSE(Call("asset_import", Params(PictureSource("hero.png"))).IsOk());
        EXPECT_EQ(recorder.rescans, 1);
    }

}  // namespace BECore::Tests
