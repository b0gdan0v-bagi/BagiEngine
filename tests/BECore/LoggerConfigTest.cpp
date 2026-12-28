#include <BECore/Config/ConfigFactory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/Logger/FileSink.h>
#include <BECore/Logger/LoggerManager.h>
#include <BECore/Logger/OutputSink.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <gtest/gtest-spi.h>

namespace BECore::Tests {

    namespace {

        // minLevel="Fatal" keeps the sinks quiet while they are subscribed to LogEvent
        constexpr StringView kUnknownTypeXml = "<root><sinks>"
                                               "<sink type=\"Console\" enabled=\"true\" minLevel=\"Fatal\"/>"
                                               "<sink type=\"ConsoleSink\" enabled=\"true\" minLevel=\"Fatal\" colorEnabled=\"false\"/>"
                                               "</sinks></root>";

        constexpr StringView kValidTypesXml = "<root><sinks>"
                                              "<sink type=\"OutputSink\" enabled=\"true\" minLevel=\"Fatal\"/>"
                                              "<sink type=\"ConsoleSink\" enabled=\"true\" minLevel=\"Fatal\" colorEnabled=\"false\"/>"
                                              "</sinks></root>";

        constexpr StringView kKept = "keep me";

        /// A folder of the test's own as the working one, and a file system whose open project the sinks ask
        class LoggerProjectTest : public ::testing::Test {
        protected:
            void SetUp() override {
                MakeDirectory(_folder.Root() / "project");
                MakeDirectory(_work);
                ASSERT_TRUE(_files.SetProjectFolder(_folder.Root() / "project").has_value());
                _cwd.emplace(_work);
                FileSink::SetFileSystem(&_files);
            }

            void TearDown() override {
                FileSink::SetFileSystem(nullptr);
                _cwd.reset();
            }

            /// Loads a logger of one FileSink the way the program and the cook do; whether the sink opened a file
            static bool SinkOpens(StringView filename, bool append = false) {
                XmlDeserializer deserializer;
                const String xml = Format(R"(<root><sinks><sink type="FileSink" minLevel="Fatal" filename="{}" append="{}"/></sinks></root>)", filename, append);
                EXPECT_TRUE(deserializer.LoadFromString(xml)) << xml.c_str();
                const auto manager = New<LoggerManager>();
                manager->Deserialize(deserializer);
                const FileSink* sink = manager->GetSink<FileSink>();
                EXPECT_NE(sink, nullptr);
                return sink != nullptr && sink->IsOpen();
            }

            TestTempFolder _folder{"logger_project"};
            Path _work = _folder.Root() / "work";
            FileSystem _files;
            Optional<ScopedCurrentDirectory> _cwd;
        };

    }  // namespace

    TEST(LoggerConfigTest, AnUnknownSinkTypeIsReportedAndDropped) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kUnknownTypeXml));

        const auto manager = New<LoggerManager>();
        manager->Deserialize(deserializer);

        ASSERT_TRUE(deserializer.HasErrors());
        ASSERT_EQ(deserializer.GetErrors().size(), 1u);
        const StringView message = deserializer.GetErrors()[0].errorMessage;
        EXPECT_TRUE(Contains(message, "Unknown factory type")) << message.data();
        EXPECT_TRUE(Contains(message, "'Console'")) << message.data();

        ASSERT_EQ(manager->GetSinks().size(), 1u);
        EXPECT_NE(manager->GetSink<ConsoleSink>(), nullptr);
    }

    TEST(LoggerConfigTest, KnownSinkTypesLoadWithoutErrors) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kValidTypesXml));

        const auto manager = New<LoggerManager>();
        manager->Deserialize(deserializer);

        EXPECT_FALSE(deserializer.HasErrors());
        EXPECT_EQ(manager->GetSinks().size(), 2u);
        EXPECT_NE(manager->GetSink<OutputSink>(), nullptr);
        EXPECT_NE(manager->GetSink<ConsoleSink>(), nullptr);
    }

    TEST(LoggerConfigTest, LogDeserializeErrorsWritesAnErrorWithTheConfigThePathAndTheType) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kUnknownTypeXml));
        {
            const auto manager = New<LoggerManager>();
            manager->Deserialize(deserializer);
        }
        ASSERT_TRUE(deserializer.HasErrors());

        LogRecorder recorder;
        LogDeserializeErrors("LoggerConfig", deserializer);
        LogEvent::Flush();

        const LogRecorder::Entry* entry = recorder.Find(LogLevel::Error, {"Config 'LoggerConfig'"});
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->message, "Config 'LoggerConfig': sinks[0].type: Unknown factory type: 'Console'");
    }

    TEST(LoggerConfigTest, AnErrorWithoutAPathOmitsIt) {
        XmlDeserializer deserializer;
        ASSERT_FALSE(deserializer.LoadFromString("<root><sinks>"));
        ASSERT_TRUE(deserializer.HasErrors());

        LogRecorder recorder;
        LogDeserializeErrors("LoggerConfigBroken", deserializer);
        LogEvent::Flush();

        const LogRecorder::Entry* entry = recorder.Find(LogLevel::Error, {"Config 'LoggerConfigBroken'"});
        ASSERT_NE(entry, nullptr);
        EXPECT_EQ(entry->message, "Config 'LoggerConfigBroken': Failed to parse XML string");
    }

    TEST(LoggerConfigTest, ACleanDeserializerLogsNothing) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(kValidTypesXml));
        {
            const auto manager = New<LoggerManager>();
            manager->Deserialize(deserializer);
        }
        ASSERT_FALSE(deserializer.HasErrors());

        LogRecorder recorder;
        LogDeserializeErrors("LoggerConfigClean", deserializer);
        LogEvent::Flush();

        EXPECT_EQ(recorder.Find(LogLevel::Error, {"LoggerConfigClean"}), nullptr);
    }

    TEST(LoggerConfigTest, NoSinksFallBackToAConsoleSinkAndWarn) {
        LogRecorder recorder;
        {
            const auto manager = New<LoggerManager>();
            manager->Initialize();

            ASSERT_EQ(manager->GetSinks().size(), 1u);
            ConsoleSink* console = manager->GetSink<ConsoleSink>();
            ASSERT_NE(console, nullptr);
            console->SetMinLevel(LogLevel::Fatal);  // the warning below is not printed to the test output

            LogEvent::Flush();
        }

        EXPECT_NE(recorder.Find(LogLevel::Warning, {"falling back"}), nullptr);
    }

    // The LoggerConfig of a project replaces the program's, so a name in it must not reach a file of the person's
    TEST_F(LoggerProjectTest, ANameThatIsNotAPlainFileNameOpensNothing) {
        const Path target = _folder.Root() / "victim.log";
        WriteFile(target, kKept);
        LogRecorder recorder;
        for (const bool append : {false, true}) {
            EXPECT_FALSE(SinkOpens(target.View(), append)) << append;
            EXPECT_FALSE(SinkOpens("../victim.log", append)) << append;
        }
        for (const StringView name : {"C:drive.log", "sub\\name.log", "nul.log", "CON", "", ".", ".."}) {
            EXPECT_FALSE(SinkOpens(name)) << name.data();
        }
        LogEvent::Flush();

        EXPECT_EQ(ReadFile(target), kKept);
        EXPECT_FALSE(PathExists(_work / "sub"));
        EXPECT_NE(recorder.Find(LogLevel::Warning, {"../victim.log", "not a plain file name"}), nullptr);
    }

    TEST_F(LoggerProjectTest, APlainNameThatIsNoLogGetsTheExtensionAppended) {
        WriteFile(_work / "notes.txt", kKept);
        WriteFile(_work / ".profile", kKept);

        EXPECT_TRUE(SinkOpens("notes.txt"));
        EXPECT_TRUE(SinkOpens(".profile", true));

        EXPECT_EQ(ReadFile(_work / "notes.txt"), kKept);
        EXPECT_EQ(ReadFile(_work / ".profile"), kKept);
        EXPECT_TRUE(PathExists(_work / "notes.txt.log"));
        EXPECT_TRUE(PathExists(_work / ".profile.log"));
    }

    TEST_F(LoggerProjectTest, APlainLogNameOpensAsItIs) {
        EXPECT_TRUE(SinkOpens("engine.log"));
        EXPECT_TRUE(SinkOpens("Other.LOG"));

        EXPECT_TRUE(PathExists(_work / "engine.log"));
        EXPECT_FALSE(PathExists(_work / "Other.LOG.log"));
    }

    TEST_F(LoggerProjectTest, ALinkIsNotOpened) {
        const Path target = _folder.Root() / "victim.txt";
        WriteFile(target, kKept);
        testing::TestPartResultArray failures;
        {
            const testing::ScopedFakeTestPartResultReporter capture(testing::ScopedFakeTestPartResultReporter::INTERCEPT_ONLY_CURRENT_THREAD, &failures);
            CreateSymlink(_work / "link.log", target);
        }
        if (failures.size() > 0) {
            GTEST_SKIP() << "this machine makes no symbolic link: " << failures.GetTestPartResult(0).message();
        }

        EXPECT_FALSE(SinkOpens("link.log"));
        EXPECT_FALSE(SinkOpens("link")) << "the name it is written as is the link";

        EXPECT_EQ(ReadFile(target), kKept);
    }

    TEST_F(LoggerProjectTest, WithoutAProjectAPathOpensAsItIsWritten) {
        FileSystem noProject;
        FileSink::SetFileSystem(&noProject);
        const Path file = _folder.Root() / "own.txt";

        EXPECT_TRUE(SinkOpens(file.View()));

        EXPECT_TRUE(PathExists(file));
    }

}  // namespace BECore::Tests
