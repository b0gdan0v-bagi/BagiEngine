#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/ContentCook.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/PanelAssets/AssetPanelWidget.h>
#include <Widgets/SceneEditor/SceneEditorWidget.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class IdlePanel : public IEditorPanel {
        public:
            [[nodiscard]] bool IsOpen() const override {
                return false;
            }

            void SetOpen(bool /*open*/) override {}
        };

        /// Lists what the editor's panels would of the shipped assets and the Scene Editor on the current host, for as long as it lives
        class ShippedCatalog {
        public:
            ShippedCatalog() {
                const Path folder = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
                String error;
                const Vector<Path> files = ListContentFiles(folder, error);
                EXPECT_FALSE(files.empty()) << error.c_str();
                for (const Path& file : files) {
                    const PanelLoadResult loaded = LoadPanelAsset(ReadFile(folder / file.View()));
                    if (!loaded.asset) {
                        ADD_FAILURE() << String(file.View()).c_str();
                        continue;
                    }
                    if (Optional<PanelCatalogEntry> entry = MakePanelCatalogEntry(*loaded.asset, _panel, false)) {
                        _handles.push_back(PanelCatalog::GetInstance().Register(std::move(*entry)));
                    }
                }
                _handles.push_back(PanelCatalog::GetInstance().Register(MakeSceneEditorCatalogEntry(_panel)));
            }

            // A handle removes from the singleton, so the test cannot fill a catalogue of its own
            [[nodiscard]] static const PanelCatalog& Get() {
                return PanelCatalog::GetInstance();
            }

        private:
            IdlePanel _panel;
            Vector<PanelCatalogHandle> _handles;
        };

        constexpr const char* kAsset = R"(<PanelAsset id="{}" title="Long title" {}><elements/></PanelAsset>)";

        Optional<PanelCatalogEntry> EntryOf(StringView attributes, bool hosted = false) {
            static IdlePanel panel;
            const PanelLoadResult loaded = LoadPanelAsset(StringView(Format(kAsset, "CatalogProbe", attributes)));
            EXPECT_TRUE(loaded.issues.empty());
            return loaded.asset ? MakePanelCatalogEntry(*loaded.asset, panel, hosted) : std::nullopt;
        }

    }  // namespace

    TEST(PanelCatalogTest, TheShippedPanelsPinSceneFilesAppGenerateConsoleProfilerAndTodoInThisOrder) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        const ShippedCatalog catalog;

        Vector<PanelCatalogEntry> pinned;
        for (const PanelCatalogEntry& entry : catalog.Get().GetEntries()) {
            if (entry.pin != 0) {
                pinned.push_back(entry);
            }
        }
        std::ranges::sort(pinned, {}, &PanelCatalogEntry::pin);

        Vector<String> labels;
        for (const PanelCatalogEntry& entry : pinned) {
            labels.push_back(entry.label);
        }
        const Vector<String> expected = {"Scene", "Files", "App", "Generate", "Console", "Profiler", "Todo"};
        EXPECT_EQ(labels, expected);
    }

    TEST(PanelCatalogTest, EveryShippedPanelThatACommandOpensHasAnIconTheTableDraws) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        const ShippedCatalog catalog;

        ASSERT_FALSE(catalog.Get().GetEntries().empty());
        for (const PanelCatalogEntry& entry : catalog.Get().GetEntries()) {
            EXPECT_NE(FindIcon(entry.icon), nullptr) << entry.id.CStr() << ": '" << entry.icon.c_str() << "'";
        }
    }

    TEST(PanelCatalogTest, EveryShippedPanelThatACommandOpensSaysWhatItDoes) {
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const ScopedEngineTools tools(true);
        const ShippedCatalog catalog;

        ASSERT_FALSE(catalog.Get().GetEntries().empty());
        for (const PanelCatalogEntry& entry : catalog.Get().GetEntries()) {
            EXPECT_FALSE(entry.description.empty()) << entry.id.CStr();
        }
    }

    TEST(PanelCatalogTest, APanelTheBrowserHostDoesNotOfferIsAbsent) {
        const ScopedEditorHost host(EditorHostKind::Browser);
        const ShippedCatalog catalog;

        EXPECT_EQ(catalog.Get().Find("Todo"_intern), nullptr);
        EXPECT_EQ(catalog.Get().Find("Generate"_intern), nullptr);
        EXPECT_NE(catalog.Get().Find("Console"_intern), nullptr);
    }

    TEST(PanelCatalogTest, APanelWithNoPlaceStandsByItsWindowKindAndOneWithNoTabIsLabelledByItsTitle) {
        const Optional<PanelCatalogEntry> floating = EntryOf(R"(command="view.history" window="Floating")");
        const Optional<PanelCatalogEntry> docked = EntryOf(R"(command="view.history" tab="Short")");

        ASSERT_TRUE(floating);
        EXPECT_EQ(floating->place, PanelPlace::Window);
        EXPECT_EQ(floating->label, "Long title");
        ASSERT_TRUE(docked);
        EXPECT_EQ(docked->place, PanelPlace::Bottom);
        EXPECT_EQ(docked->label, "Short");
        EXPECT_EQ(docked->window, "Long title###CatalogProbe");
    }

    TEST(PanelCatalogTest, ADialogHostABarAndAPanelNoCommandOpensAreNoEntriesButADocumentsPanelIs) {
        EXPECT_FALSE(EntryOf(R"(command="view.history" window="Dialogs" open="true")"));
        EXPECT_FALSE(EntryOf(R"(window="Bar" open="true")"));
        EXPECT_FALSE(EntryOf(""));
        EXPECT_TRUE(EntryOf("", true));
    }

    /// A real widget lists itself, so a new panel file needs no second table
    TEST(PanelCatalogTest, APanelWidgetListsItselfForAsLongAsItLives) {
        EngineEnvironment::EnsureCoreServices();
        const ScopedEditorHost host(EditorHostKind::Desktop);
        const Path folder = TestTempDirectory("panel_catalog");
        MakeEmptyDirectory(folder);
        WriteFile(folder / "CatalogPanel.xml", Format(kAsset, "CatalogWidget", R"(command="view.history" icon="history" place="Left" pin="3")"));
        FileSystem fileSystem;
        ConfigManager configs{fileSystem};
        ASSERT_TRUE(fileSystem.Mount(MountPoints::config, folder));
        configs.Initialize();
        const uint64_t before = PanelCatalog::GetInstance().GetVersion();

        IntrusivePtr<AssetPanelWidget> widget = New<AssetPanelWidget>();
        widget->SetConfigManager(configs);
        widget->SetAsset("CatalogPanel");
        widget->Connect();

        const PanelCatalogEntry* const entry = PanelCatalog::GetInstance().Find("CatalogWidget"_intern);
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->panel, static_cast<IEditorPanel*>(widget.Get()));
        EXPECT_EQ(entry->command, "view.history");
        EXPECT_EQ(entry->place, PanelPlace::Left);
        EXPECT_EQ(entry->pin, 3u);
        EXPECT_NE(PanelCatalog::GetInstance().GetVersion(), before);

        widget.Reset();
        EXPECT_EQ(PanelCatalog::GetInstance().Find("CatalogWidget"_intern), nullptr);
        RemoveDirectory(folder);
    }

}  // namespace BECore::Tests
