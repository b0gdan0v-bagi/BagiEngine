#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/Assert/AssertHandlers.h>
#include <BECore/Config/ConfigFactory.h>
#include <BECore/Config/ConfigNames.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDocument.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/SceneLoader.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kHandlersConfig = ConfigNames::assertHandlers.View();
        constexpr StringView kApplicationConfig = "ApplicationConfig";

        // One letter off `handlers`, the child element of the root of AssertHandlersConfig
        constexpr const char* kTypoElement = "handlerz";
        // One letter off `renderer`, an attribute of ApplicationConfig
        constexpr const char* kTypoAttribute = "rendrer";

        constexpr StringView kSceneWithTypo = "<SceneManager><scenes><scene type=\"Scene\" name=\"Main\" nmae=\"x\"><nodes/></scene></scenes></SceneManager>";

        // One layout fault each: a repeated attribute, a repeated element, a second root. All of them load without strict layout
        constexpr StringView kRepeatedAttribute = "<root>\n  <handlers>\n    <handler type=\"LogHandler\" type=\"LogHandler\"/>\n  </handlers>\n</root>\n";
        constexpr StringView kRepeatedElement = "<root>\n  <handlers/>\n  <handlers/>\n</root>\n";
        constexpr StringView kSecondRoot = "<root>\n  <handlers/>\n</root>\n<extra/>\n";

        constexpr StringView kSceneWithLayoutFaults = "<SceneManager><scenes><scene type=\"Scene\" name=\"Main\" name=\"Main\"><nodes/></scene></scenes></SceneManager><extra/>tail";

        /// The errors of an AssertHandlerManager read through CreateDeserializer of @p configs
        Vector<DeserializeError> ErrorsOfHandlers(const ConfigManager& configs, const char* stem) {
            const auto deserializer = configs.CreateDeserializer(StringView(stem));
            if (!deserializer) {
                ADD_FAILURE() << "no config " << stem;
                return {};
            }
            const auto manager = New<AssertHandlerManager>();
            manager->Deserialize(*deserializer);
            deserializer->FinishLoad();
            const auto& errors = deserializer->GetErrors();
            return Vector<DeserializeError>(errors.begin(), errors.end());
        }

        /// The `handler` elements of the cached AssertHandlersConfig
        size_t ConfiguredHandlerCount() {
            const auto handlers = CoreManager::GetConfigManager().GetConfig(kHandlersConfig).GetPugiNode().child("handlers").children("handler");
            const auto count = static_cast<size_t>(std::distance(handlers.begin(), handlers.end()));
            EXPECT_GT(count, 0u);
            return count;
        }

        Vector<String> CopyOf(Span<const String> arguments) {
            return Vector<String>(arguments.begin(), arguments.end());
        }

    }  // namespace

    /**
     * The config path of the engine reads with diagnostics on: the cached documents of the ConfigManager get a stray key
     * for a test and lose it in TearDown. The command line is restored too.
     */
    class ConfigDiagnosticsTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _arguments = CopyOf(CoreManager::GetCommandLine().GetArguments());
        }

        void TearDown() override {
            CoreManager::GetCommandLine().Set(_arguments);
            for (auto& [node, name] : _strayKeys) {
                node.remove_child(name);
                node.remove_attribute(name);
            }
        }

        static void SetStrictConfig() {
            const Vector<String> arguments{String(kStrictConfigFlag)};
            CoreManager::GetCommandLine().Set(arguments);
        }

        /// Adds an element and an attribute that no reflected struct knows to the cached document of @p config
        void AddStrayKey(StringView config, const char* name) {
            pugi::xml_node root = CoreManager::GetConfigManager().GetConfig(config).GetPugiNode();
            ASSERT_TRUE(root);
            if (StringView(name) == kTypoAttribute) {
                root.append_attribute(name) = "x";
            } else {
                root.append_child(name);
            }
            _strayKeys.push_back({root, name});
        }

        Vector<String> _arguments;
        Vector<Pair<pugi::xml_node, const char*>> _strayKeys;
    };

    TEST_F(ConfigDiagnosticsTest, TheModeOfTheConfigPathIsWarnAndErrorWithTheStrictFlag) {
        EXPECT_EQ(ConfigManager::GetDiagnostics(), DiagnosticsMode::Warn);
        SetStrictConfig();
        EXPECT_EQ(ConfigManager::GetDiagnostics(), DiagnosticsMode::Error);
    }

    TEST_F(ConfigDiagnosticsTest, CreateDeserializerHasTheMode) {
        const auto warning = CoreManager::GetConfigManager().CreateDeserializer(kHandlersConfig);
        ASSERT_NE(warning, nullptr);
        EXPECT_EQ(warning->GetDiagnostics(), DiagnosticsMode::Warn);
        SetStrictConfig();
        const auto strict = CoreManager::GetConfigManager().CreateDeserializer(kHandlersConfig);
        ASSERT_NE(strict, nullptr);
        EXPECT_EQ(strict->GetDiagnostics(), DiagnosticsMode::Error);
    }

    TEST_F(ConfigDiagnosticsTest, ABareDeserializerStaysOff) {
        XmlDeserializer deserializer;
        EXPECT_EQ(deserializer.GetDiagnostics(), DiagnosticsMode::Off);
    }

    TEST_F(ConfigDiagnosticsTest, AnUnknownKeyIsOneWarningWithTheConfigThePathAndTheSuggestion) {
        AddStrayKey(kHandlersConfig, kTypoElement);

        LogRecorder recorder;
        const auto manager = MakeFromConfig<AssertHandlerManager>(kHandlersConfig);
        LogEvent::Flush();

        EXPECT_EQ(recorder.Count(LogLevel::Warning, {"Config 'AssertHandlersConfig'"}), 1u);
        EXPECT_NE(recorder.Find(LogLevel::Warning, {"Config 'AssertHandlersConfig'", "handlerz: Unknown element 'handlerz'", "did you mean 'handlers'?"}), nullptr);
        EXPECT_EQ(recorder.Count(LogLevel::Error, {"Config 'AssertHandlersConfig'"}), 0u);
        EXPECT_EQ(manager->GetHandlers().size(), ConfiguredHandlerCount());  // what could be read is kept
    }

    TEST_F(ConfigDiagnosticsTest, TheStrictFlagMakesTheFindingAnError) {
        AddStrayKey(kHandlersConfig, kTypoElement);
        SetStrictConfig();

        LogRecorder recorder;
        MakeFromConfig<AssertHandlerManager>(kHandlersConfig);
        LogEvent::Flush();

        EXPECT_EQ(recorder.Count(LogLevel::Error, {"Config 'AssertHandlersConfig'", "handlerz: Unknown element 'handlerz'"}), 1u);
        EXPECT_EQ(recorder.Count(LogLevel::Warning, {"Config 'AssertHandlersConfig'"}), 0u);

        auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(kHandlersConfig);
        ASSERT_NE(deserializer, nullptr);
        const auto manager = New<AssertHandlerManager>();
        manager->Deserialize(*deserializer);
        deserializer->FinishLoad();
        EXPECT_TRUE(deserializer->HasErrors());
    }

    TEST_F(ConfigDiagnosticsTest, AWarningLeavesHasErrorsFalse) {
        AddStrayKey(kHandlersConfig, kTypoElement);

        auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(kHandlersConfig);
        ASSERT_NE(deserializer, nullptr);
        const auto manager = New<AssertHandlerManager>();
        manager->Deserialize(*deserializer);
        deserializer->FinishLoad();

        EXPECT_FALSE(deserializer->HasErrors());
        EXPECT_EQ(deserializer->GetWarnings().size(), 1u);
    }

    TEST_F(ConfigDiagnosticsTest, ACleanConfigLogsNothing) {
        LogRecorder recorder;
        const auto manager = MakeFromConfig<AssertHandlerManager>(kHandlersConfig);
        LogEvent::Flush();

        EXPECT_EQ(recorder.Count(LogLevel::Warning, {"Config 'AssertHandlersConfig'"}), 0u);
        EXPECT_EQ(recorder.Count(LogLevel::Error, {"Config 'AssertHandlersConfig'"}), 0u);
        EXPECT_EQ(manager->GetHandlers().size(), ConfiguredHandlerCount());
    }

    TEST_F(ConfigDiagnosticsTest, ApplicationConfigWithATypoCarriesAWarning) {
        AddStrayKey(kApplicationConfig, kTypoAttribute);

        const auto load = LoadApplicationConfig();
        EXPECT_TRUE(load.errors.empty());
        ASSERT_EQ(load.warnings.size(), 1u);
        EXPECT_EQ(load.warnings[0].path, kTypoAttribute);
        EXPECT_NE(load.warnings[0].errorMessage.find("did you mean 'renderer'?"), StringView::npos);
    }

    TEST_F(ConfigDiagnosticsTest, ApplicationConfigWithATypoUnderTheStrictFlagIsAnError) {
        AddStrayKey(kApplicationConfig, kTypoAttribute);
        SetStrictConfig();

        const auto load = LoadApplicationConfig();
        EXPECT_TRUE(load.warnings.empty());
        ASSERT_EQ(load.errors.size(), 1u);
        EXPECT_EQ(load.errors[0].path, kTypoAttribute);
    }

    TEST_F(ConfigDiagnosticsTest, TheShippedApplicationConfigHasNoWarnings) {
        const auto load = LoadApplicationConfig();
        EXPECT_TRUE(load.errors.empty());
        EXPECT_TRUE(load.warnings.empty());
    }

    TEST_F(ConfigDiagnosticsTest, LogDeserializeErrorsLogsWarningsAsWarnings) {
        DeserializeError error{"a.b", "bad value", 0};
        DeserializeError warning{"c", "odd key", 3};

        LogRecorder recorder;
        LogDeserializeErrors("Probe", Span<const DeserializeError>(&error, 1), Span<const DeserializeError>(&warning, 1));
        LogDeserializeErrors("ProbeErrorsOnly", Span<const DeserializeError>(&error, 1));
        LogEvent::Flush();

        const auto* loggedError = recorder.Find(LogLevel::Error, {"Config 'Probe'"});
        ASSERT_NE(loggedError, nullptr);
        EXPECT_EQ(loggedError->message, "Config 'Probe': a.b: bad value");
        const auto* loggedWarning = recorder.Find(LogLevel::Warning, {"Config 'Probe'"});
        ASSERT_NE(loggedWarning, nullptr);
        EXPECT_EQ(loggedWarning->message, "Config 'Probe': c: odd key (line 3)");
        EXPECT_EQ(recorder.Count(LogLevel::Warning, {"ProbeErrorsOnly"}), 0u);
    }

    TEST_F(ConfigDiagnosticsTest, TheSceneLoaderReportsAnUnknownKeyAndKnowsTheContentVersion) {
        pugi::xml_document doc;
        ASSERT_TRUE(doc.load_buffer(kSceneWithTypo.data(), kSceneWithTypo.size()));
        const NodeFileLoader noNodeFiles = [](StringView, pugi::xml_document&, String& error) {
            error = "no node files in this test";
            return false;
        };

        SceneLoadFindings findings;
        LogRecorder recorder;
        LoadSceneManager(XmlNode{doc.document_element()}, noNodeFiles, "ProbeScene", &findings);
        LogEvent::Flush();

        EXPECT_TRUE(findings.errors.empty());
        ASSERT_EQ(findings.warnings.size(), 1u);
        EXPECT_EQ(findings.warnings[0].path, "scenes[0].nmae");
        EXPECT_EQ(recorder.Count(LogLevel::Warning, {"Config 'ProbeScene'", "scenes[0].nmae: Unknown attribute 'nmae'"}), 1u);

        doc.document_element().append_attribute("contentVersion") = ToString(kContentVersion).c_str();
        SceneLoadFindings stamped;
        LoadSceneManager(XmlNode{doc.document_element()}, noNodeFiles, "ProbeScene", &stamped);
        EXPECT_EQ(stamped.warnings.size(), 1u);  // the stamp adds none
    }

    TEST_F(ConfigDiagnosticsTest, AFileOpenedByOpenDeserializerStaysOff) {
        const Path dir = TestTempDirectory("BagiConfigDiagnostics");
        MakeEmptyDirectory(dir);
        WriteFile(dir / "probe.xml", "<root/>");
        const PoolString mount = "BagiConfigDiagnosticsTest"_intern;
        ASSERT_TRUE(CoreManager::GetFileSystem().Mount(mount, dir));

        const auto opened = OpenDeserializer("BagiConfigDiagnosticsTest/probe.xml");
        ASSERT_TRUE(opened.has_value());
        EXPECT_EQ((*opened)->GetDiagnostics(), DiagnosticsMode::Off);

        CoreManager::GetFileSystem().Unmount(mount);
        RemoveDirectory(dir);
    }

    TEST_F(ConfigDiagnosticsTest, TheStrictFlagMakesTheLayoutOfAConfigStrict) {
        const TestTempFolder folder{"ConfigDiagnosticsLayout"};
        const Path dir(folder.PathOf("config"));
        WriteFile(dir / "Attribute.xml", kRepeatedAttribute);
        WriteFile(dir / "Element.xml", kRepeatedElement);
        WriteFile(dir / "Root.xml", kSecondRoot);
        FileSystem files;
        ASSERT_TRUE(files.Mount(MountPoints::config, dir));
        ConfigManager configs{files};
        configs.Initialize();

        for (const char* stem : {"Attribute", "Element", "Root"}) {
            EXPECT_TRUE(ErrorsOfHandlers(configs, stem).empty()) << stem;
        }

        SetStrictConfig();
        const auto expectOne = [&](const char* stem, StringView message, int32_t line) {
            const Vector<DeserializeError> errors = ErrorsOfHandlers(configs, stem);
            ASSERT_EQ(errors.size(), 1u) << stem;
            EXPECT_EQ(errors[0].errorMessage, message) << stem;
            EXPECT_EQ(errors[0].line, line) << stem;
        };
        expectOne("Attribute", "Repeated attribute 'type'", 3);
        expectOne("Element", "Repeated element 'handlers'", 3);
        expectOne("Root", "More than one root element: 'extra'", 4);
    }

    TEST_F(ConfigDiagnosticsTest, TheSceneLoaderReadsOfStrictLayoutUnderTheStrictFlag) {
        XmlDocument document;
        ASSERT_TRUE(document.LoadFromString(kSceneWithLayoutFaults));
        const NodeFileLoader noNodeFiles = [](StringView, pugi::xml_document&, String& error) {
            error = "no node files in this test";
            return false;
        };

        SceneLoadFindings lenient;
        LoadSceneManager(document.GetRoot(), noNodeFiles, "ProbeScene", &lenient);
        EXPECT_TRUE(lenient.errors.empty());

        SetStrictConfig();
        SceneLoadFindings strict;
        LogRecorder recorder;
        LoadSceneManager(document.GetRoot(), noNodeFiles, "ProbeScene", &strict);
        LogEvent::Flush();

        EXPECT_EQ(strict.errors.size(), 3u);
        EXPECT_EQ(recorder.Count(LogLevel::Error, {"Config 'ProbeScene'", "Repeated attribute 'name'"}), 1u);
        EXPECT_EQ(recorder.Count(LogLevel::Error, {"Config 'ProbeScene'", "More than one root element: 'extra'"}), 1u);
        EXPECT_EQ(recorder.Count(LogLevel::Error, {"Config 'ProbeScene'", "Text outside the root element"}), 1u);
    }

}  // namespace BECore::Tests
