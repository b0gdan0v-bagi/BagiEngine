// The XML file of the config layers that FieldHelp and the particle presets read and save (BECore/Config/LayeredConfigFile.h).

#include <BECore/Config/FieldHelpConfig.h>
#include <BECore/Config/LayeredConfigFile.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFile = "ProbeConfig.xml";
        constexpr StringView kEmptyRoot = "<root/>";

        class LayeredConfigFileTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                MakeDirectory(_bottom / "config");
                MakeDirectory(_top / "config");
                _files.AddContentRoot(_bottom);
                _files.AddContentRoot(_top);
                _files.Initialize();
            }

            [[nodiscard]] Path BottomFile() const {
                return _bottom / "config" / kFile;
            }

            [[nodiscard]] Path TopFile() const {
                return _top / "config" / kFile;
            }

            TestTempFolder _bottomFolder{"LayeredConfigBottom"};
            TestTempFolder _topFolder{"LayeredConfigTop"};
            Path _bottom = _bottomFolder.Root();
            Path _top = _topFolder.Root();
            FileSystem _files;
        };

    }  // namespace

    TEST_F(LayeredConfigFileTest, TheTopmostFileWinsAndAMissingOneIsPlacedInTheLayerAskedFor) {
        EXPECT_EQ(LayeredConfigPath(_files, kFile, NewConfigLayer::Bottom).View(), BottomFile().View());
        EXPECT_EQ(LayeredConfigPath(_files, kFile, NewConfigLayer::Top).View(), TopFile().View());

        WriteFile(BottomFile(), kEmptyRoot);
        EXPECT_EQ(LayeredConfigPath(_files, kFile, NewConfigLayer::Top).View(), BottomFile().View());

        WriteFile(TopFile(), kEmptyRoot);
        EXPECT_EQ(LayeredConfigPath(_files, kFile, NewConfigLayer::Bottom).View(), TopFile().View());
    }

    TEST_F(LayeredConfigFileTest, ASaveIsRefusedOverAnUnreadFileAndWithoutAConfigFolder) {
        const std::expected<Path, String> unread = LayeredConfigPathToSave(_files, kFile, NewConfigLayer::Top, true);
        ASSERT_FALSE(unread.has_value());
        EXPECT_EQ(unread.error(), "'ProbeConfig.xml' was not read and is not saved over");

        const FileSystem unmounted;
        EXPECT_TRUE(LayeredConfigPath(unmounted, kFile, NewConfigLayer::Top).Empty());
        const std::expected<Path, String> nowhere = LayeredConfigPathToSave(unmounted, kFile, NewConfigLayer::Top, false);
        ASSERT_FALSE(nowhere.has_value());
        EXPECT_EQ(nowhere.error(), "no 'config' folder to make 'ProbeConfig.xml' in");
    }

    TEST_F(LayeredConfigFileTest, NoFileIsNoErrorAndABadOneNamesItsPath) {
        int32_t calls = 0;
        const auto read = [&calls](XmlDeserializer&) { ++calls; };
        EXPECT_TRUE(ReadConfigFile(Path(), read).has_value());

        WriteFile(TopFile(), "<root><");
        const std::expected<void, String> bad = ReadConfigFile(TopFile(), read);
        ASSERT_FALSE(bad.has_value());
        EXPECT_EQ(bad.error().find(Format("'{}': ", TopFile().View())), 0u) << bad.error().c_str();
        EXPECT_EQ(calls, 0);
    }

    TEST_F(LayeredConfigFileTest, AFileWhoseValueTheReaderRefusesIsAnErrorThatNamesTheField) {
        WriteFile(TopFile(), R"(<root count="many"/>)");
        int32_t count = 0;
        const std::expected<void, String> bad = ReadConfigFile(TopFile(), [&count](XmlDeserializer& reader) { (void)reader.ReadAttribute("count", count); });
        ASSERT_FALSE(bad.has_value());
        EXPECT_EQ(bad.error().find(Format("'{}': ", TopFile().View())), 0u) << bad.error().c_str();
        EXPECT_NE(bad.error().find("count"), String::npos) << bad.error().c_str();
    }

    TEST_F(LayeredConfigFileTest, AWrittenFileIsReadBackAndAFailedWriteNamesItsTarget) {
        FieldHelpConfig written;
        written.entries.resize(1);
        written.entries.front().text = "what it does";
        const auto write = [&written](XmlSerializer& writer) { written.Serialize(writer); };
        ASSERT_TRUE(WriteConfigFile(_files, TopFile(), write).has_value());

        FieldHelpConfig taken;
        ASSERT_TRUE(ReadConfigFile(TopFile(), [&taken](XmlDeserializer& reader) { taken.Deserialize(reader); }).has_value());
        ASSERT_EQ(taken.entries.size(), 1u);
        EXPECT_EQ(taken.entries.front().text, written.entries.front().text);

        // A folder stands where the file would be written
        MakeDirectory(BottomFile());
        const std::expected<void, String> refused = WriteConfigFile(_files, BottomFile(), write);
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error(), Format("cannot write '{}'", BottomFile().View()));
    }

}  // namespace BECore::Tests
