// `asset_import` with `replace`: whose word it takes to write over a file of the project, what follows the new content and the way back.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/PngBuilder.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ProjectHistorySession.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kHero = "assets/textures/hero.png";
        constexpr uint32_t kOldWidth = 6;
        constexpr uint32_t kOldHeight = 4;
        constexpr uint32_t kNewSide = 8;

        class AssetImportReplaceTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                _dir = TestTempDirectory("assetimportreplace");
                MakeEmptyDirectory(_dir);
                _project = _dir / "project";
                MakeDirectory(_project / "assets/textures");
                MakeDirectory(_dir / "engine/assets/textures");
                MakeDirectory(_dir / "src");
                WriteFile(_project / "project.xml", R"(<project name="Test" startScene="Main"/>)");
                _fileSystem.AddContentRoot(_dir / "engine");
                ASSERT_TRUE(_fileSystem.SetProjectFolder(_project).has_value());
                _fileSystem.Initialize();

                _agent = _service.OpenLocalClient("agent");
                RegisterControlBuiltins(_service);
                _widget = New<AssetInspectorWidget>();
                _widget->GetHost().SetFileSystem(_fileSystem);
                _widget->GetHost().SetEviction([](StringView) {});
                _widget->GetHost().SetTakeIn([this](PoolString path) { _takenIn.push_back(String(path.ToStringView())); });
                _widget->SetTextureLibrary(_library, [this]() {
                    ++_librarySaves;
                    return true;
                });
                _widget->SetControlService(_service);
                XmlDeserializer deserializer;
                ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
                ASSERT_TRUE(_widget->Initialize(deserializer));
                AgentChanges::GetInstance().Connect({&CoreManager::GetSceneEditHistory(), {}, nullptr, &_service.FileTouches(), {}, [this] { return _autoKeep; }, [this](bool on) { _autoKeep = on; }});
                ProjectHistorySession::GetInstance().Connect(_service, _fileSystem);
            }

            void TearDown() override {
                ProjectHistorySession::GetInstance().Reset();
                AgentChanges::GetInstance().Reset();
                _widget.Reset();
                RemoveDirectory(_dir);
            }

            ControlReply Call(StringView method, StringView params) {
                ControlReply reply;
                _service.Post(MakeRequestText(1, method, params), [&reply](const String& text) { reply = ControlReply(StringView(text)); }, _agent);
                _service.Drain();
                return reply;
            }

            ControlReply Import(StringView source, StringView extra = R"("replace":true)") {
                return Call("asset_import", Format(R"({{"source":"{}"{}{}}})", source, extra.empty() ? "" : ",", extra));
            }

            static void Picture(const Path& file, uint32_t width, uint32_t height, uint8_t shade) {
                RgbaImage image;
                image.width = width;
                image.height = height;
                image.pixels.assign(static_cast<size_t>(width) * height * kBytesPerPixel, shade);
                EXPECT_TRUE(SaveRgbaPng(file, image).has_value());
            }

            String Source(StringView name, uint32_t width = kNewSide, uint32_t height = kNewSide) {
                const Path file = _dir / "src" / name;
                Picture(file, width, height, 90);
                return String(file.View());
            }

            /// A file the person brought: no client wrote it
            void PersonsHero() {
                Picture(_project / kHero, kOldWidth, kOldHeight, 200);
            }

            [[nodiscard]] String Bytes(const Path& file) {
                const auto text = ReadTextFile(file.View());
                return text ? *text : String("<missing>");
            }

            void Restore(const ControlReply& replaced) {
                const Vector<String> written = StringsOf(replaced.Result(), "written");
                ProjectHistory history(_project);
                const auto restored = history.Restore(static_cast<uint64_t>(IntOf(replaced.Result(), "restorePoint").value_or(0)), {written.data(), written.size()}, {}, "back");
                EXPECT_TRUE(restored.has_value()) << restored.error().c_str();
            }

            static Vector<String> StringsOf(JsonView result, StringView key) {
                Vector<String> strings;
                if (const JsonView list = MemberOf(result, key); list.IsValid()) {
                    for (const JsonView item : list.Items()) {
                        String text;
                        item.ReadText(text);
                        strings.push_back(std::move(text));
                    }
                }
                return strings;
            }

            void AddSprite(PoolString name, const Rect& rect, StringView atlas = {}) {
                SpriteEntry entry;
                entry.name = name;
                entry.texturePath = PoolString::Intern(kHero);
                entry.srcRect = rect;
                if (!atlas.empty()) {
                    SpriteAtlasLink link;
                    link.name = PoolString::Intern(atlas);
                    entry.atlas = link;
                }
                _library.AddOrUpdate(entry);
            }

            Path _dir;
            Path _project;
            FileSystem _fileSystem;
            TextureLibrary _library;
            ControlService _service;
            IntrusivePtr<ControlClient> _agent;
            IntrusivePtr<AssetInspectorWidget> _widget;
            Vector<String> _takenIn;
            int _librarySaves = 0;
            bool _autoKeep = false;
        };

    }  // namespace

    TEST_F(AssetImportReplaceTest, APersonsFileTakesTheirWordAndItsOldVersionComesBack) {
        PersonsHero();
        const String before = Bytes(_project / kHero);
        const String source = Source("hero.png");

        const ControlReply asked = Import(source);
        ASSERT_FALSE(asked.IsOk());
        EXPECT_EQ(asked.ErrorCode(), "needs_consent") << asked.ErrorMessage().c_str();
        EXPECT_EQ(Bytes(_project / kHero), before);
        EXPECT_TRUE(_takenIn.empty());

        const ControlReply replaced = Import(source, R"("replace":true,"personAgreed":true)");
        ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(replaced.Result(), "replaced"), true);
        EXPECT_EQ(StringsOf(replaced.Result(), "written"), (Vector<String>{String(kHero)}));
        EXPECT_FALSE(MemberOf(replaced.Result(), "warnings").IsValid());
        EXPECT_EQ(Bytes(_project / kHero), Bytes(Path(source)));
        EXPECT_EQ(_takenIn, (Vector<String>{String(kHero)}));

        Restore(replaced);
        EXPECT_EQ(Bytes(_project / kHero), before);
    }

    TEST_F(AssetImportReplaceTest, AFileAnAgentMadeIsReplacedWithoutAWordAlsoInsideTheBatchThatMadeIt) {
        const ControlReply batch = Call(
            "batch",
            Format(R"({{"calls":[{{"method":"asset_make","params":{{"kind":"circle","name":"hero"}}}},{{"method":"asset_import","params":{{"source":"{}","replace":true}}}}]}})", Source("hero.png")));
        ASSERT_TRUE(batch.IsOk()) << batch.ErrorMessage().c_str();
        const String made = Bytes(_project / kHero);
        ASSERT_EQ(made, Bytes(_dir / "src/hero.png")) << batch.Result().Raw().data();

        const ControlReply again = Import(Source("hero.png", kOldWidth, kOldHeight));
        ASSERT_TRUE(again.IsOk()) << again.ErrorMessage().c_str();
        Restore(again);
        EXPECT_EQ(Bytes(_project / kHero), made);
    }

    TEST_F(AssetImportReplaceTest, TheAutoModeReplacesAPersonsFileWithoutAsking) {
        PersonsHero();
        _autoKeep = true;

        const ControlReply replaced = Import(Source("hero.png"));

        ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        EXPECT_TRUE(MemberOf(replaced.Result(), "restorePoint").IsValid());
    }

    TEST_F(AssetImportReplaceTest, WithNoHistoryNobodyIsKnownToHaveMadeAFileAndGitIsNamedAsTheWayBack) {
        ASSERT_TRUE(Import(Source("hero.png"), "").IsOk());
        ProjectHistorySession::GetInstance().Reset();

        const ControlReply asked = Import(Source("hero.png"));
        ASSERT_FALSE(asked.IsOk());
        EXPECT_EQ(asked.ErrorCode(), "needs_consent");

        const ControlReply replaced = Import(Source("hero.png"), R"("replace":true,"personAgreed":true)");
        ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        EXPECT_FALSE(MemberOf(replaced.Result(), "restorePoint").IsValid());
        const Vector<String> warnings = StringsOf(replaced.Result(), "warnings");
        ASSERT_EQ(warnings.size(), 1u);
        EXPECT_NE(warnings.front().find("git"), String::npos) << warnings.front().c_str();
    }

    TEST_F(AssetImportReplaceTest, AnotherLayersFileAndAnotherSpellingAreNotWrittenOver) {
        Picture(_dir / "engine/assets/textures/shared.png", kOldWidth, kOldHeight, 10);
        Picture(_project / "assets/textures/Hero.png", kOldWidth, kOldHeight, 200);
        const String shared = Bytes(_dir / "engine/assets/textures/shared.png");

        const ControlReply engines = Import(Source("shared.png"), R"("replace":true,"personAgreed":true)");
        ASSERT_FALSE(engines.IsOk());
        EXPECT_EQ(engines.ErrorCode(), "asset_protected") << engines.ErrorMessage().c_str();
        EXPECT_EQ(Bytes(_dir / "engine/assets/textures/shared.png"), shared);
        EXPECT_FALSE(IsFile(_project / "assets/textures/shared.png"));

        const ControlReply spelt = Import(Source("hero.png"), R"("replace":true,"personAgreed":true)");
        ASSERT_FALSE(spelt.IsOk());
        EXPECT_EQ(spelt.ErrorCode(), "asset_exists");
        EXPECT_NE(spelt.ErrorMessage().find("assets/textures/Hero.png"), String::npos) << spelt.ErrorMessage().c_str();

        const ControlReply fresh = Import(Source("new.png"));
        ASSERT_TRUE(fresh.IsOk()) << fresh.ErrorMessage().c_str();
        EXPECT_EQ(BoolOf(fresh.Result(), "replaced"), false);
    }

    TEST_F(AssetImportReplaceTest, ASpriteOfTheWholeOldPictureTakesTheNewSizeAndAPartOfItIsNamed) {
        PersonsHero();
        AddSprite("whole"_intern, Rect(0.0f, 0.0f, kOldWidth, kOldHeight));
        AddSprite("corner"_intern, Rect(0.0f, 0.0f, 2.0f, 2.0f));

        const ControlReply replaced = Import(Source("hero.png"), R"("replace":true,"personAgreed":true)");

        ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        EXPECT_EQ(_library.GetSprite("whole"_intern)->srcRect, Rect(0.0f, 0.0f, kNewSide, kNewSide));
        EXPECT_EQ(_library.GetSprite("corner"_intern)->srcRect, Rect(0.0f, 0.0f, 2.0f, 2.0f));
        EXPECT_EQ(StringsOf(replaced.Result(), "written"), (Vector<String>{String(kHero), "config/TextureLibrary.xml"}));
        const Vector<String> warnings = StringsOf(replaced.Result(), "warnings");
        ASSERT_EQ(warnings.size(), 1u);
        EXPECT_NE(warnings.front().find("'corner'"), String::npos) << warnings.front().c_str();
        EXPECT_EQ(warnings.front().find("'whole'"), String::npos) << warnings.front().c_str();
    }

    TEST_F(AssetImportReplaceTest, APackedSpriteOfTheReplacedPictureHasItsAtlasPackedAgain) {
        PersonsHero();
        AddSprite("whole"_intern, Rect(0.0f, 0.0f, kOldWidth, kOldHeight), "heroes");
        const auto resolve = [this](StringView path) { return _fileSystem.ResolvePath(path); };
        const auto packed = WriteAtlas(_library, "heroes", {}, AtlasIo{_project / "assets", resolve});
        ASSERT_TRUE(packed.has_value()) << packed.error().c_str();

        const ControlReply replaced = Import(Source("hero.png"), R"("replace":true,"personAgreed":true)");

        ASSERT_TRUE(replaced.IsOk()) << replaced.ErrorMessage().c_str();
        const SpriteEntry& entry = *_library.GetSprite("whole"_intern);
        ASSERT_TRUE(IsPackedSprite(entry));
        EXPECT_EQ(entry.atlas->source->rect, Rect(0.0f, 0.0f, kNewSide, kNewSide));
        EXPECT_EQ(entry.srcRect.w, static_cast<float>(kNewSide));
        const String atlas(packed->texturePath.ToStringView());
        EXPECT_EQ(StringsOf(replaced.Result(), "written"), (Vector<String>{String(kHero), atlas, "config/TextureLibrary.xml"}));
        EXPECT_EQ(_takenIn, (Vector<String>{String(kHero), atlas}));
    }

    TEST_F(AssetImportReplaceTest, AFolderGivesItsOwnFilesAndNamesWhatItLeavesOut) {
        MakeDirectory(_dir / "batch/deeper");
        Picture(_dir / "batch/a.png", kNewSide, kNewSide, 90);
        Picture(_dir / "batch/b.png", kNewSide, kNewSide, 90);
        Picture(_dir / "batch/deeper/c.png", kNewSide, kNewSide, 90);
        WriteFile(_dir / "batch/notes.txt", "x");

        const ControlReply imported = Call("asset_import", Format(R"({{"source":"{}"}})", (_dir / "batch").View()));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(imported.Result(), "imported"), 2);
        EXPECT_EQ(IntOf(imported.Result(), "failed"), 0);
        EXPECT_EQ(StringsOf(imported.Result(), "written"), (Vector<String>{"assets/textures/a.png", "assets/textures/b.png"}));
        EXPECT_EQ(StringsOf(imported.Result(), "skipped"), (Vector<String>{"deeper/", "notes.txt"}));
        EXPECT_EQ(IntOf(imported.Result(), "skippedCount"), 2);
        EXPECT_FALSE(MemberOf(imported.Result(), "restorePoint").IsValid());
    }

    TEST_F(AssetImportReplaceTest, AFolderOfManyOtherFilesListsTheFirstOfThemAndCountsAll) {
        constexpr int kOtherFiles = 60;
        MakeDirectory(_dir / "many");
        for (int i = 0; i < kOtherFiles; ++i) {
            WriteFile(_dir / "many" / "note{:02}.txt"_format(i), "x");
        }

        const ControlReply imported = Call("asset_import", Format(R"({{"source":"{}"}})", (_dir / "many").View()));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        const Vector<String> skipped = StringsOf(imported.Result(), "skipped");
        ASSERT_EQ(skipped.size(), 50u);
        EXPECT_EQ(skipped.front(), "note00.txt");
        EXPECT_EQ(skipped.back(), "note49.txt");
        EXPECT_EQ(IntOf(imported.Result(), "skippedCount"), kOtherFiles);
    }

    TEST_F(AssetImportReplaceTest, ARefusedFileOfAListStopsNoneOfTheOthersAndOnePointTakesTheCallBack) {
        ASSERT_TRUE(Import(Source("own.png"), "").IsOk());
        const String own = Bytes(_project / "assets/textures/own.png");
        PersonsHero();
        const String hero = Bytes(_project / kHero);
        WriteFile(_dir / "src/bad.png", "no picture");
        MakeDirectory(_dir / "other");
        Picture(_dir / "other/fresh.png", kNewSide, kNewSide, 1);
        const String list = Format(R"(["{0}","{1}","{2}","{3}","{4}"])", Source("own.png", kOldWidth, kOldHeight), Source("hero.png"), (_dir / "src/bad.png").View(), Source("fresh.png"),
                                   (_dir / "other/fresh.png").View());

        const ControlReply imported = Call("asset_import", Format(R"({{"sources":{},"replace":true}})", list));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_EQ(IntOf(imported.Result(), "imported"), 2);
        EXPECT_EQ(IntOf(imported.Result(), "failed"), 3);
        Vector<String> codes;
        for (const JsonView result : MemberOf(imported.Result(), "results").Items()) {
            codes.push_back(StringOf(MemberOf(result, "error"), "code"));
        }
        EXPECT_EQ(codes, (Vector<String>{"", "needs_consent", "unsupported_asset", "", "asset_exists"}));
        EXPECT_EQ(Bytes(_project / kHero), hero);

        Restore(imported);
        EXPECT_EQ(Bytes(_project / "assets/textures/own.png"), own);
        EXPECT_FALSE(IsFile(_project / "assets/textures/fresh.png"));
    }

    TEST_F(AssetImportReplaceTest, ABatchTakesNoMemberOfOneFileAndNoMoreFilesThanItsLimit) {
        const String file = Source("a.png");
        for (const StringView member : {StringView(R"("name":"b")"), StringView(R"("sprite":"b")"), StringView(R"("heightMap":true)"), StringView(R"("source":"/x.png")")}) {
            const ControlReply refused = Call("asset_import", Format(R"({{"sources":["{}"],{}}})", file, member));
            EXPECT_EQ(refused.ErrorCode(), "invalid_params") << refused.ErrorMessage().c_str();
        }
        String list = Format(R"(["{}")", file);
        for (size_t i = 0; i < kMaxImportBatch; ++i) {
            list.append(Format(R"(,"{}")", file));
        }
        const ControlReply over = Call("asset_import", Format(R"({{"sources":{}]}})", list));
        EXPECT_EQ(over.ErrorCode(), "invalid_params") << over.ErrorMessage().c_str();
        EXPECT_FALSE(IsFile(_project / "assets/textures/a.png"));
    }

}  // namespace BECore::Tests
