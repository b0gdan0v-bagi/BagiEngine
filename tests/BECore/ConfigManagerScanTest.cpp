#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>

namespace BECore::Tests {

    namespace {

        /// A file whose root element says which file a name was read from
        constexpr StringView kConfigText = "<Settings/>";
        constexpr StringView kNodeText = "<node/>";

        /// A file system over the folders `lower` and `upper` of a temporary directory, as two layers of configs
        class TwoConfigLayers {
        public:
            TwoConfigLayers() {
                Write("lower/.keep", "");
                Write("upper/.keep", "");
                EXPECT_TRUE(_fileSystem.Mount(MountPoints::config, Path(_folder.PathOf("lower"))));
                EXPECT_TRUE(_fileSystem.Mount(MountPoints::config, Path(_folder.PathOf("upper"))));
            }

            void Write(const char* file, StringView text) const {
                _folder.Write(file, String(text));
            }

            const FileSystem& Get() const {
                return _fileSystem;
            }

        private:
            TestTempFolder _folder{"cfg_scan"};
            FileSystem _fileSystem;
        };

        StringView RootOf(const ConfigManager& configs, StringView name) {
            return configs.GetConfig(name).Name();
        }

    }  // namespace

    class ConfigManagerScanTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(ConfigManagerScanTest, AConfigKeepsItsStemFromANodeFileWhicheverIsListedFirst) {
        const TwoConfigLayers layers;
        // One stem sorts before the folder `nodes` and one after it, so a file system that lists by name meets both orders
        for (const char* file : {"lower/Blink.xml", "lower/Wave.xml"}) {
            layers.Write(file, kConfigText);
        }
        for (const char* file : {"lower/nodes/Blink.xml", "lower/nodes/Wave.xml"}) {
            layers.Write(file, kNodeText);
        }

        ConfigManager configs{layers.Get()};
        configs.Initialize();

        EXPECT_EQ(RootOf(configs, "Blink"), "Settings");
        EXPECT_EQ(RootOf(configs, "Wave"), "Settings");
        EXPECT_EQ(configs.GetConfigCount(), 2U);
    }

    TEST_F(ConfigManagerScanTest, ANodeFileOfAnUpperLayerDoesNotTakeTheStemOfAConfig) {
        const TwoConfigLayers layers;
        layers.Write("lower/Blink.xml", kConfigText);
        layers.Write("upper/nodes/Blink.xml", kNodeText);

        ConfigManager configs{layers.Get()};
        configs.Initialize();

        EXPECT_EQ(RootOf(configs, "Blink"), "Settings");
    }

    TEST_F(ConfigManagerScanTest, ANodeFileWithNoConfigOfItsStemIsAConfig) {
        const TwoConfigLayers layers;
        layers.Write("lower/nodes/Lone.xml", kNodeText);

        ConfigManager configs{layers.Get()};
        configs.Initialize();

        EXPECT_EQ(RootOf(configs, "Lone"), "node");
    }

    TEST_F(ConfigManagerScanTest, ACookedNodeFileAndAnXmlConfigOfOneStemAreNoConflict) {
        const TwoConfigLayers layers;
        layers.Write("lower/Blink.xml", kConfigText);
        layers.Write("lower/nodes/Blink.bin", "not a binary document");

        ConfigManager configs{layers.Get()};
        configs.Initialize();

        EXPECT_EQ(RootOf(configs, "Blink"), "Settings");
    }

    TEST_F(ConfigManagerScanTest, EveryLayerNamesItsFilesWithOneBatch) {
        // A second manager over the same layers as the engine's own: the file stems it finds are the ones already loaded
        const size_t layers = CoreManager::GetFileSystem().GetMountLayers("config"_intern).size();
        ASSERT_GT(layers, 0u);

        ConfigManager scanned;
        const PoolStringStats before = PoolString::GetStats();
        scanned.Initialize();
        const PoolStringStats after = PoolString::GetStats();

        EXPECT_EQ(after.batchCalls - before.batchCalls, layers);
        for (const char* name : {"LoggerConfig", "TextConfig", "SceneConfig"}) {
            const PoolString key = PoolString::Intern(StringView(name));
            EXPECT_FALSE(scanned.GetConfig(key).IsEmpty()) << name;
        }
    }

}  // namespace BECore::Tests
