#include "ContentRootConfigTest.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/Cook/ContentRootRead.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/ContentBinaryFiles.h>
#include <Common/CookTestSupport.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ConfigEvents.h>
#include <Events/SubscriptionHolder.h>
#include <Generated/ContentRootConfigTest.gen.hpp>

namespace BECore::Tests {

    using namespace RootConfigTestData;

    namespace {

        constexpr StringView kMount = "assets";

        ContentRoot MakeRoot() {
            ContentRoot root;
            root.name = "game";
            root.mount = kMount;
            root.folder = "content";
            root.types.push_back(ContentRootFolderOf<CfgRootGem>("gems"));
            root.types.push_back(ContentRootFolderOf<CfgRootLevel>("levels"));
            return root;
        }

        String GemXml(int32_t id) {
            return Format(R"(<asset><sim><CfgRootGem id="{}" label="ruby"/></sim><visual><Look tint="red"/></visual></asset>)", id);
        }

        class ChangeRecorder : public SubscriptionHolder {
        public:
            ChangeRecorder() {
                Subscribe<ConfigEvents::ConfigChangedEvent, &ChangeRecorder::OnChanged>(this);
            }

            Vector<String> names;

        private:
            void OnChanged(const ConfigEvents::ConfigChangedEvent& event) {
                names.push_back(String(event.name.ToStringView()));
            }
        };

    }  // namespace

    /// Source layers `source0` and `source1` of the mount `assets`; the root is registered in a registry of the test's own
    class ContentRootConfig : public ::testing::Test {
    protected:
        void SetUp() override {
            _tree.MountSources(kMount);
            _roots.Register(MakeRoot());
        }

        void Source(size_t layer, StringView path, StringView text) const {
            _tree.WriteIn(layer, kMount, Format("content/{}", path), text);
        }

        CookTestTree _tree;
        ContentRootRegistry _roots;
    };

    TEST_F(ContentRootConfig, DocumentsAreConfigsNamedByRootFolderAndIdAndTheUpperLayerWins) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        Source(0, "gems/sub/opal.asset.xml", GemXml(2));
        Source(1, "gems/ruby.asset.xml", GemXml(3));
        Source(0, "levels/first.asset.xml", R"(<asset><sim><CfgRootLevel limit="30"/></sim></asset>)");
        ConfigManager manager(_tree.Sources());
        manager.Initialize();
        ASSERT_EQ(manager.GetConfigCount(), 0U) << "Initialize reads the config mount only";

        manager.LoadContentRoots(_roots);

        const Vector<PoolString> names = manager.GetAllConfigNames();
        ASSERT_EQ(names.size(), 3U);
        EXPECT_EQ(names[0].ToStringView(), "game/gems/ruby");
        EXPECT_EQ(names[1].ToStringView(), "game/gems/sub/opal");
        EXPECT_EQ(names[2].ToStringView(), "game/levels/first");
        EXPECT_EQ(manager.GetConfigFilePath("game/gems/ruby"_intern), _tree.SourceRoot(1, kMount) / "content" / "gems" / "ruby.asset.xml");
        const XmlNode root = manager.GetConfig("game/gems/ruby");
        EXPECT_EQ(root.Name(), "asset");
        EXPECT_EQ(root.GetChild("sim").GetChild("CfgRootGem").GetAttribute("id").value_or(""), "3");
        EXPECT_FALSE(manager.IsBinaryConfig("game/gems/ruby"));
    }

    TEST_F(ContentRootConfig, ASecondCallAddsNothingAndLogsNothing) {
        Source(0, "gems/ruby.asset.xml", GemXml(1));
        ConfigManager manager(_tree.Sources());
        manager.Initialize();
        manager.LoadContentRoots(_roots);

        LogRecorder log;
        manager.LoadContentRoots(_roots);
        LogEvent::Flush();

        EXPECT_EQ(manager.GetConfigCount(), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {}), 0U);
    }

    TEST_F(ContentRootConfig, AFileTheListingRefusesAndASourceThatDoesNotParseAreOneErrorEachAndAbsent) {
        Source(0, "gems/good.asset.xml", GemXml(1));
        Source(0, "gems/broken.asset.xml", "<asset><sim>");
        Source(0, "gems/both.asset.xml", GemXml(1));
        WriteContentBin(_tree.SourceRoot(0, kMount) / "content" / "gems" / "both.asset.bin", "CfgRootGem", CfgRootGem{});
        Source(0, "typo/gem.asset.xml", GemXml(1));
        ConfigManager manager(_tree.Sources());
        manager.Initialize();

        LogRecorder log;
        manager.LoadContentRoots(_roots);
        LogEvent::Flush();

        EXPECT_EQ(manager.GetConfigCount(), 1U);
        EXPECT_TRUE(manager.HasConfig("game/gems/good"));
        EXPECT_EQ(log.Count(LogLevel::Error, {"game/gems/broken"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"both.asset.xml", "one layer"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"typo"}), 1U);
    }

    TEST_F(ContentRootConfig, ACookedDocumentIsAReadOnlyBinaryConfigOfItsFoldersType) {
        const Path content = _tree.SourceRoot(0, kMount) / "content";
        CfgRootGem gem;
        gem.id = 5;
        gem.label = "cooked";
        WriteContentBin(content / "gems" / "cooked.asset.bin", "CfgRootGem", gem);
        WriteContentBin(content / "gems" / "wrong.asset.bin", "CfgRootLevel", CfgRootLevel{});
        ConfigManager manager(_tree.Sources());
        manager.Initialize();

        LogRecorder log;
        ChangeRecorder changes;
        manager.LoadContentRoots(_roots);
        const bool saved = manager.SaveConfig("game/gems/cooked"_intern);
        LogEvent::Flush();

        EXPECT_TRUE(manager.IsBinaryConfig("game/gems/cooked"));
        EXPECT_FALSE(saved);
        EXPECT_TRUE(changes.names.empty());
        EXPECT_FALSE(manager.HasConfig("game/gems/wrong"));
        EXPECT_EQ(log.Count(LogLevel::Error, {"wrong.asset.bin", "CfgRootLevel"}), 1U);
        CfgRootGem read;
        const UniquePtr<IDeserializer> reader = manager.CreateDeserializer("game/gems/cooked");
        ASSERT_NE(reader, nullptr);
        read.Deserialize(*reader);
        EXPECT_EQ(read.id, 5);
        EXPECT_EQ(read.label, "cooked");
    }

    /// The content overlay: a Save writes the copy there and leaves the source alone
    class ContentRootConfigSave : public ::testing::Test {
    protected:
        void SetUp() override {
            _base = TestTempDirectory("rootcfg_save");
            MakeEmptyDirectory(_base);
            _roots.Register(MakeRoot());
        }

        void TearDown() override {
            RemoveDirectory(_base);
        }

        Path _base;
        ContentRootRegistry _roots;
    };

    TEST_F(ContentRootConfigSave, ASaveWritesTheOverlayLeavesTheSourceAndEmitsTheChange) {
        const Path source = _base / "root" / "assets" / "content" / "gems" / "ruby.asset.xml";
        const String text = GemXml(1);
        WriteFile(source, text);
        FileSystem fileSystem;
        fileSystem.AddContentRoot(_base / "root");
        ASSERT_TRUE(fileSystem.SetContentOverlay(_base / "overlay"));
        fileSystem.Initialize();
        ConfigManager manager(fileSystem);
        manager.Initialize();
        manager.LoadContentRoots(_roots);
        manager.GetConfig("game/gems/ruby").GetChild("sim").GetChild("CfgRootGem").GetPugiNode().attribute("id") = "9";
        ChangeRecorder changes;

        ASSERT_TRUE(manager.SaveConfig("game/gems/ruby"_intern));

        EXPECT_EQ(ReadFile(source), text);
        const Path overlay = _base / "overlay" / "assets" / "content" / "gems" / "ruby.asset.xml";
        const String saved = ReadFile(overlay);
        EXPECT_NE(saved.find("id=\"9\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<visual>"), String::npos) << "the other part is kept";
        ASSERT_EQ(changes.names.size(), 1U);
        EXPECT_EQ(changes.names[0], "game/gems/ruby");
        EXPECT_EQ(manager.GetConfigFilePath("game/gems/ruby"_intern), overlay.LexicallyNormal());
    }

}  // namespace BECore::Tests
