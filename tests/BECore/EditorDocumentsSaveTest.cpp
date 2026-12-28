#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/XmlShapeDocumentSource.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The rows one source reports and what its saver was asked to write
        struct FakeSource {
            Vector<EditorDocumentState> rows;
            Vector<String> saved;

            void AddRow(EditorDocumentKind kind, StringView name, bool dirty, StringView path = {}) {
                EditorDocumentState state = MakeDocumentRow(kind, name, dirty);
                state.path = String{path};
                rows.push_back(std::move(state));
            }

            /// A save cleans the row, as a document that was written does
            [[nodiscard]] EditorDocumentsHandle RegisterIn(EditorDocuments& documents) {
                return documents.Add([this](Vector<EditorDocumentState>& out) { out.insert(out.end(), rows.begin(), rows.end()); },
                                     [this](StringView id) {
                                         saved.emplace_back(id);
                                         for (EditorDocumentState& row : rows) {
                                             if (StringView{row.id} == id) {
                                                 row.dirty = false;
                                             }
                                         }
                                     });
            }
        };

        Vector<String> IdsOf(const Vector<EditorDocumentState>& rows) {
            Vector<String> ids;
            for (const EditorDocumentState& row : rows) {
                ids.push_back(row.id);
            }
            return ids;
        }

        Vector<String> DirtyIds(const EditorDocuments& documents) {
            Vector<String> ids;
            for (EditorDocumentState& state : documents.Collect()) {
                if (state.dirty) {
                    ids.push_back(std::move(state.id));
                }
            }
            return ids;
        }

    }  // namespace

    TEST(EditorDocumentsSave, SavesTheDirtyRowsAlone) {
        EditorDocuments documents;
        FakeSource source;
        source.AddRow(EditorDocumentKind::Config, "Clean", false);
        source.AddRow(EditorDocumentKind::Config, "Dirty", true);
        const EditorDocumentsHandle handle = source.RegisterIn(documents);

        documents.SaveAll();

        EXPECT_EQ(source.saved, (Vector<String>{"config:Dirty"}));
    }

    TEST(EditorDocumentsSave, ADocumentOfASourceWithNoSaverStaysDirty) {
        EditorDocuments documents;
        const EditorDocumentsHandle reporting = documents.Add([](Vector<EditorDocumentState>& out) { out.push_back(MakeDocumentRow(EditorDocumentKind::Library, "Lib", true)); });
        FakeSource source;
        source.AddRow(EditorDocumentKind::Config, "Dirty", true);
        const EditorDocumentsHandle handle = source.RegisterIn(documents);

        documents.SaveAll();

        EXPECT_EQ(DirtyIds(documents), (Vector<String>{"library:Lib"}));
    }

    TEST(EditorDocumentsSave, AnUnsavedFileIsFoundInASourceThatCollectHides) {
        EditorDocuments documents;
        FakeSource first;
        first.AddRow(EditorDocumentKind::Config, "Shared", false, "config/Shared.xml");
        FakeSource second;
        second.AddRow(EditorDocumentKind::Config, "Shared", true, "config/Shared.xml");
        const EditorDocumentsHandle firstHandle = first.RegisterIn(documents);
        const EditorDocumentsHandle secondHandle = second.RegisterIn(documents);

        EXPECT_TRUE(documents.HasUnsavedEditsOf("config/Shared.xml"));
        EXPECT_FALSE(documents.HasUnsavedEditsOf("config/Other.xml"));
    }

    TEST(EditorDocumentsSave, AConfigDirtyInTwoSourcesIsSavedByNeither) {
        EditorDocuments documents;
        FakeSource first;
        first.AddRow(EditorDocumentKind::Config, "Shared", true);
        first.AddRow(EditorDocumentKind::Config, "Own", true);
        FakeSource second;
        second.AddRow(EditorDocumentKind::Config, "Shared", true);
        const EditorDocumentsHandle firstHandle = first.RegisterIn(documents);
        const EditorDocumentsHandle secondHandle = second.RegisterIn(documents);

        documents.SaveAll();

        EXPECT_EQ(first.saved, (Vector<String>{"config:Own"}));
        EXPECT_TRUE(second.saved.empty());
    }

    TEST(EditorDocumentsSave, ACleanRowOfAnotherSourceHoldsNothingBack) {
        EditorDocuments documents;
        FakeSource first;
        first.AddRow(EditorDocumentKind::Config, "Shared", true);
        FakeSource second;
        second.AddRow(EditorDocumentKind::Config, "Shared", false);
        const EditorDocumentsHandle firstHandle = first.RegisterIn(documents);
        const EditorDocumentsHandle secondHandle = second.RegisterIn(documents);

        documents.SaveAll();

        EXPECT_EQ(first.saved, (Vector<String>{"config:Shared"}));
    }

    TEST(EditorDocumentsSave, TwoDocumentsThatWriteOneFileAreSavedByNeither) {
        EditorDocuments documents;
        FakeSource scene;
        scene.AddRow(EditorDocumentKind::Scene, "Main", true, "config/SceneConfig.xml");
        FakeSource configs;
        configs.AddRow(EditorDocumentKind::Config, "SceneConfig", true, "config/SceneConfig.xml");
        const EditorDocumentsHandle sceneHandle = scene.RegisterIn(documents);
        const EditorDocumentsHandle configsHandle = configs.RegisterIn(documents);

        documents.SaveAll();

        EXPECT_TRUE(scene.saved.empty());
        EXPECT_TRUE(configs.saved.empty());
    }

    TEST(EditorDocumentsSave, ANodeFileHeldTwiceIsSavedByBoth) {
        EditorDocuments documents;
        FakeSource sceneEditor;
        sceneEditor.AddRow(EditorDocumentKind::NodeFile, "Gem", true, "config/Gem.xml");
        FakeSource client;
        client.AddRow(EditorDocumentKind::NodeFile, "Gem", true, "config/Gem.xml");
        const EditorDocumentsHandle sceneHandle = sceneEditor.RegisterIn(documents);
        const EditorDocumentsHandle clientHandle = client.RegisterIn(documents);

        documents.SaveAll();

        EXPECT_EQ(sceneEditor.saved, (Vector<String>{"nodeFile:Gem"}));
        EXPECT_EQ(client.saved, (Vector<String>{"nodeFile:Gem"}));
    }

    TEST(EditorDocumentsSave, ADirtyConfigSessionOfTheConfigEditorIsWritten) {
        EngineEnvironment::EnsureCoreServices();
        const Path folder = TestTempDirectory("editor_documents_save");
        MakeEmptyDirectory(folder);
        WriteFile(folder / "PanelConfig.xml", "<PanelConfig value=\"one\"/>\n");
        WriteFile(folder / "OtherPanelConfig.xml", "<OtherPanelConfig value=\"other\"/>\n");
        FileSystem fileSystem;
        ASSERT_TRUE(fileSystem.Mount(MountPoints::config, folder));
        ConfigManager manager{fileSystem};
        manager.Initialize();
        const IntrusivePtr<ConfigEditorPanelModel> model = New<ConfigEditorPanelModel>();
        model->Initialize();
        model->UseConfigManager(&manager);
        const auto select = [&model](StringView name) { return model->RunCommand(PoolString(EditorCommandIds::kConfigEditorSelect).ToStringView(), name); };
        ASSERT_TRUE(select("PanelConfig"));
        const XmlNode root = manager.GetConfig("PanelConfig"_intern);
        model->GetStagedChanges().Set(String{"root@value"}, root.GetPugiNode().attribute("value"), "two");
        // The session left unsaved is one the panel no longer shows
        model->SelectConfig("OtherPanelConfig"_intern);
        // SaveAll writes whatever is dirty, so nothing of another test may be among it
        ASSERT_EQ(DirtyIds(CoreManager::GetEditorDocuments()), (Vector<String>{"config:PanelConfig"}));

        CoreManager::GetEditorDocuments().SaveAll();

        EXPECT_TRUE(DirtyIds(CoreManager::GetEditorDocuments()).empty());
        EXPECT_NE(ReadFile(folder / "PanelConfig.xml").find("value=\"two\""), String::npos);
        RemoveDirectory(folder);
    }

    TEST(EditorDocumentsSave, ADocumentWhoseEditsTheSaveDroppedForAChangedFileIsReportedLost) {
        EngineEnvironment::EnsureCoreServices();
        const Path folder = TestTempDirectory("editor_documents_lost");
        MakeEmptyDirectory(folder);
        const Path file = folder / "config" / "Cfg.xml";
        WriteFile(file, "<Cfg name=\"x\"/>\n");
        const XmlShape shape{.attributes = {{.name = "name"}}};
        XmlShapeRegistry registry;
        registry.Register({.stem = "Cfg", .rootElement = "Cfg", .shape = &shape});
        FileSystem fileSystem;
        fileSystem.AddContentRoot(folder);
        fileSystem.Initialize();
        XmlShapeDocumentSource source(fileSystem, registry);
        const auto opened = source.Open("config/Cfg.xml");
        ASSERT_TRUE(opened.has_value() && *opened != nullptr);
        ContentAddress name;
        name.path = "name";
        const auto set = [&](StringView value) { return (*opened)->Set(name, PropertyValue(std::in_place_type<String>, value)).has_value(); };
        EditorDocuments documents;
        const EditorDocumentsHandle handle = documents.Add([&source](Vector<EditorDocumentState>& out) { source.AppendUnsaved(out); }, SaverOf(source, documents));

        ASSERT_TRUE(set("saved"));
        documents.SaveAll();
        EXPECT_TRUE(documents.GetLost().empty());

        // Another writer that wrote what the edit would have: nothing is lost
        ASSERT_TRUE(set("same"));
        WriteFile(file, "<Cfg name=\"same\"/>\n");
        documents.SaveAll();
        EXPECT_TRUE(documents.GetLost().empty());

        ASSERT_TRUE(set("mine"));
        WriteFile(file, "<Cfg name=\"theirs\"/>\n");
        documents.SaveAll();
        EXPECT_EQ(documents.GetLost(), (Vector<String>{"config:Cfg"}));
        EXPECT_EQ(ReadFile(file), "<Cfg name=\"theirs\"/>\n");
        RemoveDirectory(folder);
    }

    TEST(EditorDocumentsSave, TheListingSaysWhatSaveAllWouldWriteWhatIsBlockedAndWhatIsHeld) {
        EditorDocuments documents;
        const EditorDocumentsHandle reporting = documents.Add([](Vector<EditorDocumentState>& out) { out.push_back(MakeDocumentRow(EditorDocumentKind::Library, "NoSaver", true)); });
        FakeSource first;
        first.AddRow(EditorDocumentKind::Config, "Own", true, "config/Own.xml");
        first.AddRow(EditorDocumentKind::Config, "Clean", false, "config/Clean.xml");
        first.AddRow(EditorDocumentKind::Config, "Twice", true, "config/Twice.xml");
        first.AddRow(EditorDocumentKind::NodeFile, "nodes/Hud", true, "config/nodes/Hud.xml");
        first.AddRow(EditorDocumentKind::Material, "Stopped", true, "assets/Stopped.material.xml");
        first.rows.back().blocked = true;
        FakeSource second;
        second.AddRow(EditorDocumentKind::UIDocument, "other", true, "config/Twice.xml");
        second.AddRow(EditorDocumentKind::NodeFile, "nodes/Hud", true, "config/nodes/Hud.xml");
        const EditorDocumentsHandle firstHandle = first.RegisterIn(documents);
        const EditorDocumentsHandle secondHandle = second.RegisterIn(documents);

        const EditorUnsavedDocuments unsaved = documents.CollectUnsaved();

        EXPECT_EQ(IdsOf(unsaved.saveable), (Vector<String>{"config:Own", "nodeFile:nodes/Hud"})) << "a node file held twice is one file";
        EXPECT_EQ(IdsOf(unsaved.blocked), (Vector<String>{"material:Stopped"}));
        EXPECT_EQ(IdsOf(unsaved.held), (Vector<String>{"config:Twice", "library:NoSaver"}));

        documents.SaveAll();

        EXPECT_EQ(first.saved, (Vector<String>{"config:Own", "nodeFile:nodes/Hud"})) << "a blocked row is not asked for";
        EXPECT_EQ(second.saved, (Vector<String>{"nodeFile:nodes/Hud"}));
    }

    TEST(EditorDocumentsSave, ScenesLeftUnsavedAreListedBesideTheOpenOneThoughTheyShareItsFile) {
        EditorDocuments documents;
        FakeSource sceneEditor;
        sceneEditor.AddRow(EditorDocumentKind::Scene, "Main", true, "config/SceneConfig.xml");
        for (const StringView left : {"Level", "Menu"}) {
            sceneEditor.AddRow(EditorDocumentKind::Scene, left, true, "config/SceneConfig.xml");
            sceneEditor.rows.back().blocked = true;
        }
        const EditorDocumentsHandle sceneHandle = sceneEditor.RegisterIn(documents);

        const EditorUnsavedDocuments unsaved = documents.CollectUnsaved();

        EXPECT_EQ(IdsOf(unsaved.saveable), (Vector<String>{"scene:Main"}));
        EXPECT_EQ(IdsOf(unsaved.blocked), (Vector<String>{"scene:Level", "scene:Menu"}));
    }

    TEST(EditorDocumentsSave, TheNodeFilesOfASceneThatIsHeldAreHeldWithIt) {
        EditorDocuments documents;
        FakeSource sceneEditor;
        sceneEditor.AddRow(EditorDocumentKind::Scene, "Main", true, "config/SceneConfig.xml");
        sceneEditor.AddRow(EditorDocumentKind::NodeFile, "nodes/Hud", true, "config/nodes/Hud.xml");
        FakeSource configEditor;
        configEditor.AddRow(EditorDocumentKind::Config, "SceneConfig", true, "config/SceneConfig.xml");
        const EditorDocumentsHandle sceneHandle = sceneEditor.RegisterIn(documents);
        const EditorDocumentsHandle configHandle = configEditor.RegisterIn(documents);

        const EditorUnsavedDocuments unsaved = documents.CollectUnsaved();
        documents.SaveAll();

        EXPECT_TRUE(unsaved.saveable.empty());
        EXPECT_TRUE(sceneEditor.saved.empty());
    }

}  // namespace BECore::Tests
