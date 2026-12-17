#include <BECore/Config/XmlDocument.h>
#include <BECore/Control/ControlActivity.h>
#include <BECore/Control/ControlBuiltins.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/SubscriptionHolder.h>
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

        String Params(StringView source, StringView extra = {}) {
            return Format("{{\"source\":\"{}\"{}{}}}", source, extra.empty() ? "" : ",", extra);
        }

    }  // namespace

    /// `asset_list` and `asset_import` of a widget over a game folder of its own, a sprite library over a temporary file and a folder of sources outside the content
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
            MakeDirectory(_dir / "src");
            WriteFile(_dir / "game" / "assets/old.ttf", "x");
            _fileSystem.AddContentRoot(_dir / "game");
            _fileSystem.Initialize();
            _file.library = &_library;
            _file.file = _dir / "library.xml";
            RegisterControlBuiltins(_service);

            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetEviction([this](StringView path) { _evicted.push_back(String(path)); });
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
        MakeDirectory(_dir / "src" / "folder.png");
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
            {Params(String((_dir / "src" / "folder.png").View())), "source_not_found"},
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

    TEST_F(AssetFilesControlTest, BothMethodsAreDescribedAndGoWithTheWidget) {
        const ControlReply methods = Call("list_methods");
        ASSERT_TRUE(methods.IsOk());
        for (const StringView name : {"asset_list", "asset_import"}) {
            const String needle = Format("\"name\":\"{}\"", name);
            EXPECT_NE(methods.Text().find(needle), StringView::npos) << name.data();
        }
        EXPECT_NE(methods.Text().find("\"name\":\"source\""), StringView::npos);

        _widget.Reset();

        EXPECT_EQ(Call("asset_list").ErrorCode(), "unknown_method");
        EXPECT_EQ(Call("asset_import", Params("/x.png")).ErrorCode(), "unknown_method");
    }

    TEST_F(AssetFilesControlTest, TheJournalHoldsTheImportUnderItsClientAndNotTheList) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto post = [&](StringView method, StringView params) {
            _service.Post(MakeRequestText(1, method, params), [](const String&) {}, client);
            _service.Drain();
        };

        post("asset_list", "{}");
        post("asset_import", Params(PictureSource("hero.png")));

        ASSERT_EQ(_service.Activity().Size(), 1u);
        EXPECT_EQ(_service.Activity().At(0).method, "asset_import");
        EXPECT_EQ(_service.Activity().At(0).client.Get(), client.Get());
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
