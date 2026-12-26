// `doc_open {create}` for the files of the Config Editor's source: a bindings document, a config of a type this program knows and a document of a
// content root.

#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/ConfigDocumentClient.h>
#include <BECore/ContentRootEditorTest.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Widgets/ConfigEditor/ConfigDocumentSource.h>
#include <Widgets/ConfigEditor/ConfigDocumentStore.h>

namespace BECore::Tests {

    class ConfigDocumentCreateTest : public ConfigDocumentClientTest {
    protected:
        void SetUp() override {
            ConfigDocumentClientTest::SetUp();
            // A content root without the folder mounts no `config`
            MakeDirectory(_base / "config");
        }

        ControlReply Create(StringView path, StringView kind) {
            return Call("doc_open", Format(R"({{"path":"{}","create":"{}"}})", path, kind));
        }
    };

    TEST_F(ConfigDocumentCreateTest, ANewBindingsDocumentTakesARuleSavesLinksAndChecksClean) {
        Start();
        const ControlReply made = Create("config/NewRules.xml", "bindings");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();

        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:NewRules","path":"bindings","value":{"on":"ActionEvent","call":"ui.Act","args":"'Ping', ''"}})").IsOk());
        const ControlReply saved = Save("config:NewRules");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();

        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(ReadFile(File("NewRules.xml"))));
        const auto linked = ReadBindings(reader, "NewRules");
        ASSERT_TRUE(linked.has_value()) << linked.error().front().c_str();
        EXPECT_EQ((*linked)->bindings.size(), 1u);

        const ControlReply checked = Call("content_validate", R"({"document":"config:NewRules"})");
        ASSERT_TRUE(checked.IsOk()) << checked.ErrorMessage().c_str();
        // Warnings say what this content root lacks to check against
        EXPECT_EQ(RawOf(checked.Result(), "findings").find(R"("severity":"Error")"), String::npos) << RawOf(checked.Result(), "findings").c_str();
    }

    TEST_F(ConfigDocumentCreateTest, AConfigOfAKnownTypeIsMadeAtItsDefaultsAndKeepsWhatIsWritten) {
        Start();
        const ControlReply made = Create("config/AppParticlePresets.xml", "config");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(Get("config:AppParticlePresets", "presets[0].name"), "not_found");

        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:AppParticlePresets","path":"presets","value":{"name":"Smoke"}})").IsOk());
        ASSERT_TRUE(Save("config:AppParticlePresets").IsOk());
        // The element of the list is spelled as the file's own reader takes it
        EXPECT_NE(ReadFile(File("AppParticlePresets.xml")).find("<preset name=\"Smoke\""), String::npos) << ReadFile(File("AppParticlePresets.xml")).c_str();
    }

    TEST_F(ConfigDocumentCreateTest, ARefusedCreateWritesNothing) {
        WriteConfig("Held.xml", "<Bindings/>\n");
        // A node file holds its name too: every config is found by file name
        WriteConfig("nodes/Hud.xml", "<node name=\"Hud\"/>\n");
        Start();

        EXPECT_EQ(Create("config/Held.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("config/Hud.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("config/Unknown.xml", "config").ErrorCode(), ControlErrors::kInvalidParams) << "no type claims the name";
        EXPECT_EQ(Create("config/AppParticlePresets.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams) << "the name is another type's";
        EXPECT_EQ(Create("config/sub/Rules.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("assets/Rules.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("config/../Rules.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);

        EXPECT_EQ(ReadFile(File("Held.xml")), "<Bindings/>\n");
        for (const StringView name : {"Hud.xml", "Unknown.xml", "AppParticlePresets.xml", "sub/Rules.xml", "Rules.xml"}) {
            EXPECT_FALSE(IsFile(File(name))) << String(name).c_str();
        }
    }

    /// The Config Editor's source over a content root of the test's own, in a temporary folder
    class ContentDocumentCreateTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _base = AbsoluteNormalPath(TestTempDirectory("content_doc_create"));
            MakeEmptyDirectory(_base);
            MakeDirectory(_base / "config");
            MakeDirectory(_base / "assets");
            _fileSystem.AddContentRoot(_base);
            _fileSystem.Initialize();
            _manager.Initialize();
            _root.name = "game";
            _root.mount = "assets";
            _root.folder = "content";
            _root.types.push_back(ContentRootFolderOf<RootEditorTestData::EdGemDoc>("gems"));
            _roots.Register(_root);
            _store.UseConfigManager(&_manager);
            _source = MakeUnique<ConfigDocumentSource>(_store, [] {});
            _handle = _documents.Add(*_source);
            RegisterDocumentControl(_service, _documents, _panels, [] { return true; });
        }

        void TearDown() override {
            _handle.Reset();
            _source.reset();
            RemoveDirectory(_base);
        }

        ControlReply Call(StringView method, StringView params) {
            return CallControlText(_service, 1, method, params);
        }

        ControlReply Create(StringView path) {
            return Call("doc_open", Format(R"({{"path":"{}","create":"config"}})", path));
        }

        [[nodiscard]] Path Gem(StringView name) const {
            return _base / "assets" / "content" / "gems" / name;
        }

        Path _base;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ContentRoot _root;
        ContentRootRegistry _roots;
        ConfigDocumentStore _store{ConfigTypeRegistries{.roots = _roots}};
        UniquePtr<ConfigDocumentSource> _source;
        ContentDocuments _documents;
        ContentDocumentsHandle _handle;
        EditorDocuments _panels;
        ControlService _service;
    };

    TEST_F(ContentDocumentCreateTest, ANewDocumentOfAContentRootIsEditedSavedAndReadByTheLoader) {
        constexpr StringView kPath = "assets/content/gems/red/ruby.asset.xml";

        const ControlReply made = Create(kPath);

        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(made.Result(), "id"), "config:game/gems/red/ruby");
        EXPECT_EQ(StringOf(made.Result(), "path"), kPath);
        ASSERT_TRUE(Call("doc_set", R"({"document":"config:game/gems/red/ruby","path":"id","value":7})").IsOk());
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:game/gems/red/ruby","path":"rules","value":{"label":"a","weight":2}})").IsOk());
        const ControlReply saved = Call("doc_save", R"({"document":"config:game/gems/red/ruby"})");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();

        const ContentRootListing listing = ListContentRootDocuments(_fileSystem, _root);
        ASSERT_EQ(listing.documents.size(), 1u);
        auto reader = OpenContentRootDocument(_root, listing.documents.front());
        ASSERT_TRUE(reader.has_value()) << reader.error().c_str();
        const ContentCooker& cooker = _root.types.front().cooker;
        const String read = cooker.describe(cooker, reader->Reader());
        Vector<String> findings;
        reader->Finish(findings);
        EXPECT_TRUE(findings.empty()) << findings.front().c_str();
        EXPECT_NE(read.find("id=\"7\""), String::npos) << read.c_str();
        EXPECT_NE(read.find("weight=\"2\""), String::npos) << read.c_str();
    }

    TEST_F(ContentDocumentCreateTest, ADocumentThatIsThereInEitherFormOrOutsideItsTypeFolderIsNotMade) {
        WriteFile(Gem("held.asset.xml"), "<asset><sim><EdGemDoc/></sim></asset>\n");
        WriteFile(Gem("cooked.asset.bin"), "x");

        for (const StringView path : {
                 StringView("assets/content/gems/held.asset.xml"),
                 StringView("assets/content/gems/cooked.asset.xml"),
                 StringView("assets/content/wheels/round.asset.xml"),
                 StringView("assets/content/round.asset.xml"),
                 StringView("assets/content/gems/round.xml"),
                 StringView("assets/content/gems/a b.asset.xml"),
                 StringView("assets/content/gems/../round.asset.xml"),
             }) {
            EXPECT_EQ(Create(path).ErrorCode(), ControlErrors::kInvalidParams) << String(path).c_str();
        }

        for (const StringView name : {"cooked.asset.xml", "round.xml", "a b.asset.xml"}) {
            EXPECT_FALSE(IsFile(Gem(name))) << String(name).c_str();
        }
        EXPECT_FALSE(IsFile(_base / "assets" / "content" / "wheels" / "round.asset.xml"));
        EXPECT_FALSE(IsFile(_base / "assets" / "content" / "round.asset.xml"));
    }

}  // namespace BECore::Tests
