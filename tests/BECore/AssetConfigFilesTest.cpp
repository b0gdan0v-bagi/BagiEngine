#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetBrowser/AssetBrowserPanelModel.h>
#include <Widgets/AssetBrowser/AssetCatalog.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetListing.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>
#include <Widgets/AssetInspector/ConfigAssetInspector.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// Any reflected type of the test binary: a cooked file needs a stamp this program accepts
        constexpr StringView kCookedType = "EdGemDoc";
        constexpr StringView kDocumentText = "<asset><sim><Gem id=\"1\"/></sim></asset>\n";
        const ConfigTextAddress kGemId{{0, 0}, "id", 0};

        constexpr StringView kAssetsDocument = "assets/content/gems/ruby.asset.xml";
        constexpr StringView kMountDocument = "game/content/gems/opal.asset.xml";
        constexpr StringView kCookedConfig = "config/Baked.bin";
        constexpr StringView kCookedDocument = "game/content/gems/baked.asset.bin";

        ContentRoot MakeRoot(StringView name, StringView mount) {
            ContentRoot root;
            root.name = name;
            root.mount = mount;
            root.folder = "content";
            root.types.push_back({"gems", {"gems", kCookedType}});
            return root;
        }

        Vector<uint8_t> CookedBytes() {
            BinarySerializer writer;
            EXPECT_TRUE(WriteContentStamp(writer, kCookedType));
            return writer.GetData();
        }

    }  // namespace

    /// A program with a content root on `assets`, one on a mount of its own, a config and a cooked one, beside the Config Editor's model
    class AssetConfigFilesTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("assetconfigfiles");
            MakeEmptyDirectory(_dir);
            Write("config/Plain.xml", "<Plain value=\"one\"/>\n");
            WriteContentBytes(_dir / kCookedConfig, CookedBytes());
            Write(kAssetsDocument, kDocumentText);
            Write(kMountDocument, kDocumentText);
            WriteContentBytes(_dir / kCookedDocument, CookedBytes());
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            ASSERT_TRUE(_fileSystem.Mount("game"_intern, _dir / "game"));
            _roots.Register(MakeRoot("docs", "assets"));
            _roots.Register(MakeRoot("game", "game"));
            _manager.Initialize();
            _manager.LoadContentRoots(_roots);

            _model = New<ConfigEditorPanelModel>();
            _model->Initialize();
            _model->UseConfigManager(&_manager);
            _host.SetFileSystem(_fileSystem);
            _host.SetRegistry(_registry);
        }

        void TearDown() override {
            _model.Reset();
            EditorUndoRegistry::GetInstance().FocusScene();
            RemoveDirectory(_dir);
        }

        void Write(StringView file, StringView text) {
            WriteFile(_dir / file, text);
        }

        [[nodiscard]] String VirtualPathOf(PoolString name) const {
            return MakeConfigDocument(_manager, EditorDocumentKind::Config, name.ToStringView(), false, name).path;
        }

        /// The inspector that `asset_open` gives the file, or null
        ConfigAssetInspector* OpenConfig(StringView path) {
            const AssetOpenResult result = _host.Open(path);
            EXPECT_NE(result.window, nullptr) << result.refusal.c_str();
            if (result.window == nullptr) {
                return nullptr;
            }
            EXPECT_EQ(result.window->inspectorId.ToStringView(), PoolString(ConfigAssetInspector::kId).ToStringView());
            return static_cast<ConfigAssetInspector*>(result.window->inspector.get());
        }

        Path _dir;
        FileSystem _fileSystem;
        ContentRootRegistry _roots;
        ConfigManager _manager{_fileSystem};
        IntrusivePtr<ConfigEditorPanelModel> _model;
        AssetInspectorRegistry _registry;
        AssetInspectorHost _host;
    };

    TEST_F(AssetConfigFilesTest, EveryLoadedConfigHasAConfigRowThatThePanelTheListingAndTheInspectorAgreeOn) {
        AssetCatalog catalog;
        catalog.Rebuild(_fileSystem);
        AssetListQuery query;
        query.kind = "Config";
        const auto listed = ListAssets(_fileSystem, nullptr, query);
        ASSERT_TRUE(listed.has_value());

        const Vector<PoolString> names = _manager.GetAllConfigNames();
        ASSERT_EQ(names.size(), 5U);
        for (const PoolString name : names) {
            const String path = VirtualPathOf(name);
            SCOPED_TRACE(String(name.ToStringView()).c_str());
            const AssetFile* const file = catalog.Find(path);
            ASSERT_NE(file, nullptr) << path.c_str();
            EXPECT_EQ(file->kind, AssetKind::Config);
            EXPECT_TRUE(eastl::any_of(listed->assets.begin(), listed->assets.end(), [&path](const AssetListItem& item) { return item.path.View() == path; }));
            ConfigAssetInspector* const inspector = OpenConfig(path);
            ASSERT_NE(inspector, nullptr);
            EXPECT_EQ(inspector->GetRefusal(), StringView());
        }
    }

    TEST_F(AssetConfigFilesTest, ADocumentOfAContentRootIsEditedAndSavedThroughItsInspectorWithItsPath) {
        const Array<Pair<PoolString, StringView>, 2> documents = {Pair<PoolString, StringView>{"docs/gems/ruby"_intern, kAssetsDocument}, {"game/gems/opal"_intern, kMountDocument}};
        for (const auto& [name, path] : documents) {
            SCOPED_TRACE(String(path).c_str());
            ConfigAssetInspector* const inspector = OpenConfig(path);
            ASSERT_NE(inspector, nullptr);
            inspector->OnFocusGained();
            ConfigDocumentSession* const session = _model->GetStore().Find(name);
            ASSERT_NE(session, nullptr);
            session->StageText(kGemId, "7");

            Vector<EditorDocumentState> states;
            _model->AppendDocuments(states);
            const String id = Format("config:{}", name.ToStringView());
            const auto* const state = eastl::find_if(states.begin(), states.end(), [&id](const EditorDocumentState& entry) { return entry.id == id; });
            ASSERT_NE(state, states.end());
            EXPECT_TRUE(state->dirty);
            EXPECT_EQ(StringView(state->path), path);

            EXPECT_TRUE(inspector->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView()));
            EXPECT_FALSE(inspector->HasUnsavedEdits());
            EXPECT_NE(ReadFile(_dir / path).find("id=\"7\""), String::npos);
        }
    }

    TEST_F(AssetConfigFilesTest, ACookedConfigAndACookedDocumentAreReadOnlyAndASaveWritesNothing) {
        const Array<Pair<PoolString, StringView>, 2> cooked = {Pair<PoolString, StringView>{"Baked"_intern, kCookedConfig}, {"game/gems/baked"_intern, kCookedDocument}};
        for (const auto& [name, path] : cooked) {
            SCOPED_TRACE(String(path).c_str());
            const String before = ReadFile(_dir / path);
            ConfigAssetInspector* const inspector = OpenConfig(path);
            ASSERT_NE(inspector, nullptr);
            inspector->OnFocusGained();
            ConfigDocumentSession* const session = _model->GetStore().Find(name);
            ASSERT_NE(session, nullptr);
            EXPECT_EQ(StringView(session->GetTextModeNote()), StringView("Edited as text: a cooked file is read-only"));
            session->StageText(kGemId, "7");

            EXPECT_TRUE(inspector->RunCommand(PoolString(EditorCommandIds::kConfigSave).ToStringView()));
            EXPECT_FALSE(inspector->HasUnsavedEdits());
            EXPECT_EQ(ReadFile(_dir / path), before);
        }
    }

    TEST_F(AssetConfigFilesTest, AContentDocumentIsAConfigByItsPathAndOnlyOneOnAssetsMayBeChanged) {
        EXPECT_EQ(AssetKindOfName(kMountDocument, _roots), AssetKind::Config);
        EXPECT_EQ(AssetKindOfName(kAssetsDocument, _roots), AssetKind::Config);
        EXPECT_EQ(AssetKindOfName("assets/content/other/ruby.asset.xml", _roots), AssetKind::Other);
        EXPECT_EQ(AssetChangeKind(kAssetsDocument, AssetKind::Config), AssetKind::Other);
        EXPECT_EQ(AssetChangeKind("config/Plain.xml", AssetKind::Config), AssetKind::Config);

        EXPECT_TRUE(CheckAssetChange(_fileSystem, kAssetsDocument).has_value());
        EXPECT_TRUE(CheckAssetRename(_fileSystem, kAssetsDocument, "emerald.asset").has_value());
        for (const StringView path : {StringView("config/Plain.xml"), kCookedConfig, kMountDocument, kCookedDocument}) {
            SCOPED_TRACE(String(path).c_str());
            EXPECT_FALSE(DeleteAsset(_fileSystem, path).has_value());
            EXPECT_FALSE(CheckAssetRename(_fileSystem, path, "renamed").has_value());
            EXPECT_TRUE(IsFile(_dir / path));
        }
    }

    TEST_F(AssetConfigFilesTest, AnotherMountIsAnOpenTopRowThatThePanelWatches) {
        FileWatcher watcher{_fileSystem};
        IntrusivePtr<FakeFileWatchBackend> backend = New<FakeFileWatchBackend>();
        watcher.Start(backend);
        AssetBrowserPanelModel model;
        model.SetFileSystem(_fileSystem);
        model.SetWatcher(watcher);
        model.SetEviction([](StringView) {});
        model.Initialize();
        model.Update();

        const Optional<PoolString> mountRow = PoolString::Find(StringView("game"));
        ASSERT_TRUE(mountRow.has_value());
        EXPECT_TRUE(model.GetTree().IsOpen(*mountRow));

        ASSERT_TRUE(RemoveFile(_dir / kMountDocument));
        backend->Emit(_dir / kMountDocument);
        double now = 1.0;
        watcher.Update(now);
        now += 2.0 * kFileWatchSettleSeconds;
        watcher.Update(now);
        model.Update();
        EXPECT_EQ(model.GetCatalog().Find(kMountDocument), nullptr);
    }

}  // namespace BECore::Tests
