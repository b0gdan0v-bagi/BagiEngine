#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Export/Device/ExportAdb.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// No case of this program may see the computer's own `adb`: what it installs would be installed
        class NoAdbEnvironment : public ::testing::Environment {
        public:
            void SetUp() override {
                SetExportAdb(String());
            }
        };

        [[maybe_unused]] const ::testing::Environment* const kNoAdb = ::testing::AddGlobalTestEnvironment(new NoAdbEnvironment());

#if defined(SDL_PLATFORM_WINDOWS)
        constexpr StringView kSuffix = ".exe";
#else
        constexpr StringView kSuffix = "";
#endif

        /// A file that may be run, @p name below @p folder
        String Program(const TestTempFolder& folder, StringView name) {
            const String path = folder.Write(Format("{}{}", name, kSuffix).c_str(), "");
            MakeExecutable(Path(StringView(path)));
            return path;
        }

        /// What a stand-in `adb` answers, and what it was asked
        struct FakeAdb {
            ExportStoredRunner Runner() {
                return [this](Span<const StringView> argv, const ToolRunLimits&) -> std::expected<ToolResult, String> {
                    asked.clear();
                    for (const StringView argument : argv) {
                        asked.emplace_back(argument.data(), argument.size());
                    }
                    if (!error.empty()) {
                        return std::unexpected(error);
                    }
                    return result;
                };
            }

            ToolResult result;
            String error;
            Vector<String> asked;
        };

    }  // namespace

    TEST(ExportAdbTest, TheSdkFoldersComeBeforeThePathAndAChosenFileStandsAlone) {
        const TestTempFolder folder("export_adb_lookup");
        const String second = Program(folder, "second/platform-tools/adb");
        const String chosen = Program(folder, "chosen/my-adb");

        ExportAdbSources sources;
        sources.sdkFolders = {String(), folder.PathOf("empty"), folder.PathOf("second")};
        sources.onPath = String("/on/path/adb");
        EXPECT_EQ(FindExportAdb(sources), Optional<String>(second));

        const String first = Program(folder, "empty/platform-tools/adb");
        EXPECT_EQ(FindExportAdb(sources), Optional<String>(first));

        sources.sdkFolders = {folder.PathOf("nothing")};
        EXPECT_EQ(FindExportAdb(sources), Optional<String>(String("/on/path/adb")));

        sources.chosen = chosen;
        EXPECT_EQ(FindExportAdb(sources), Optional<String>(chosen));

        // A chosen file that is not there is no `adb`, whatever else the computer has
        sources.sdkFolders = {folder.PathOf("second")};
        sources.chosen = folder.PathOf("gone/adb");
        EXPECT_FALSE(FindExportAdb(sources).has_value());
        sources.chosen = "adb";
        EXPECT_FALSE(FindExportAdb(sources).has_value());
    }

    TEST(ExportAdbTest, TheListIsReadPastTheServersStartAndKeysItDoesNotKnow) {
        const Vector<ExportAdbDevice> devices = ParseExportAdbDevices("* daemon not running; starting now at tcp:5037\r\n"
                                                                      "* daemon started successfully\r\n"
                                                                      "List of devices attached\r\n"
                                                                      "emulator-5554          device product:sdk_gphone64_arm64 model:sdk_gphone64_arm64 device:emu64a transport_id:1\r\n"
                                                                      "R5CX1234               unauthorized usb:1-1 transport_id:2\r\n"
                                                                      "192.168.1.5:5555\toffline\r\n"
                                                                      "0123456789ABCDEF       no permissions (udev); see [http://developer.android.com] usb:1-2\r\n"
                                                                      "\r\n");
        ASSERT_EQ(devices.size(), 4u);
        EXPECT_EQ(devices[0].serial, "emulator-5554");
        EXPECT_EQ(devices[0].model, "sdk_gphone64_arm64");
        EXPECT_EQ(devices[0].state, ExportAdbState::Device);
        EXPECT_TRUE(devices[0].emulator);
        EXPECT_EQ(devices[1].state, ExportAdbState::Unauthorized);
        EXPECT_TRUE(devices[1].model.empty());
        EXPECT_FALSE(devices[1].emulator);
        EXPECT_EQ(devices[2].serial, "192.168.1.5:5555");
        EXPECT_EQ(devices[2].state, ExportAdbState::Offline);
        EXPECT_EQ(devices[3].state, ExportAdbState::Offline);

        EXPECT_TRUE(ParseExportAdbDevices("adb: error: no server\n").empty());
    }

    TEST(ExportAdbTest, AListingSaysWhyThereIsNoDevice) {
        FakeAdb adb;
        const ExportStoredRunner runner = adb.Runner();

        adb.result.standardOutput = "List of devices attached\nR5CX1234 device model:SM_A5560\n";
        const auto listed = ListExportAdbDevices(runner, "/sdk/adb");
        ASSERT_TRUE(listed.has_value()) << listed.error().c_str();
        EXPECT_EQ(adb.asked, (Vector<String>{"/sdk/adb", "devices", "-l"}));
        EXPECT_EQ(At(*listed, 0).serial, "R5CX1234");

        adb.result.standardOutput = "List of devices attached\n\n";
        const auto empty = ListExportAdbDevices(runner, "/sdk/adb");
        ASSERT_FALSE(empty.has_value());
        EXPECT_NE(empty.error().find("no device"), String::npos) << empty.error().c_str();

        adb.result = {1, "", "adb: cannot connect to daemon\n"};
        const auto failed = ListExportAdbDevices(runner, "/sdk/adb");
        ASSERT_FALSE(failed.has_value());
        EXPECT_NE(failed.error().find("cannot connect to daemon"), String::npos) << failed.error().c_str();

        adb.error = "could not start /sdk/adb";
        const auto unstarted = ListExportAdbDevices(runner, "/sdk/adb");
        ASSERT_FALSE(unstarted.has_value());
        EXPECT_EQ(unstarted.error(), "could not start /sdk/adb");
    }

}  // namespace BECore::Tests
