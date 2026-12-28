#include <BECore/Application/ApplicationConfig.h>
#include <BECore/Application/CommandLineDeserializer.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        ApplicationConfigLoad Load(StringView xml) {
            XmlDeserializer deserializer;
            EXPECT_TRUE(deserializer.LoadFromString(xml)) << xml.data();
            return LoadApplicationConfig(deserializer);
        }

        /// True when exactly one error was reported and it is under @p path
        bool HasOnlyErrorAt(const ApplicationConfigLoad& load, StringView path) {
            return load.errors.size() == 1 && load.errors[0].path == path;
        }

    }  // namespace

    TEST(ApplicationConfigTest, ReadsEveryField) {
        const auto load = Load(R"(<root type="SDL3ApplicationFabric" renderer="SDLRendererBackend" path="config/Window.xml" mode="Play"
                                         control="true" controlPort="9100" manualClock="1" headless="true" taskFrameBudgetMs="2.5" fileWatch="Off"/>)");
        EXPECT_TRUE(load.found);
        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._type, "SDL3ApplicationFabric");
        EXPECT_EQ(load.config._renderer, "SDLRendererBackend");
        EXPECT_EQ(load.config._path, "config/Window.xml");
        EXPECT_EQ(load.config._mode, RunMode::Play);
        EXPECT_TRUE(load.config._control);
        EXPECT_EQ(load.config._controlPort, 9100);
        EXPECT_TRUE(load.config._manualClock);
        EXPECT_TRUE(load.config._headless);
        EXPECT_DOUBLE_EQ(load.config._taskFrameBudgetMs, 2.5);
        EXPECT_EQ(load.config._fileWatch, FileWatchSetting::Off);
    }

    TEST(ApplicationConfigTest, MissingAttributesGiveTheDefaults) {
        const auto load = Load(R"(<root/>)");
        EXPECT_TRUE(load.errors.empty());
        EXPECT_TRUE(load.config._type.empty());
        EXPECT_TRUE(load.config._renderer.empty());
        EXPECT_TRUE(load.config._path.empty());
        EXPECT_EQ(load.config._mode, RunMode::Editor);
        EXPECT_FALSE(load.config._control);
        EXPECT_EQ(load.config._controlPort, kDefaultControlPort);
        EXPECT_FALSE(load.config._manualClock);
        EXPECT_FALSE(load.config._headless);
        EXPECT_DOUBLE_EQ(load.config._taskFrameBudgetMs, kNoTaskFrameBudget);
        EXPECT_EQ(load.config._fileWatch, FileWatchSetting::Auto);
        EXPECT_EQ(load.config._clearColor.r, 20);
        EXPECT_EQ(load.config._clearColor.g, 20);
        EXPECT_EQ(load.config._clearColor.b, 100);
        EXPECT_EQ(load.config._clearColor.a, 255);
    }

    TEST(ApplicationConfigTest, ReadsTheClearColorFromAChildElement) {
        const auto load = Load(R"(<root><clearColor r="1" g="2" b="3" a="4"/></root>)");
        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._clearColor.r, 1);
        EXPECT_EQ(load.config._clearColor.g, 2);
        EXPECT_EQ(load.config._clearColor.b, 3);
        EXPECT_EQ(load.config._clearColor.a, 4);
    }

    TEST(ApplicationConfigTest, ABadClearColorChannelKeepsItsDefaultAndIsReported) {
        const auto load = Load(R"(<root><clearColor r="red" g="2" b="3" a="4"/></root>)");
        ASSERT_EQ(load.errors.size(), 1u);
        EXPECT_NE(load.errors[0].path.find("clearColor"), StringView::npos) << load.errors[0].path.c_str();
        EXPECT_EQ(load.config._clearColor.r, 20);
        EXPECT_EQ(load.config._clearColor.g, 2) << "the channels that are fine are read";
    }

    TEST(ApplicationConfigTest, ReadsFramePacingFromAChildElement) {
        const auto load = Load(R"(<root><framePacing mode="OnDemand" decorativeFps="15"/></root>)");
        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._framePacing._mode, FramePacingMode::OnDemand);
        EXPECT_DOUBLE_EQ(load.config._framePacing._decorativeFps, 15.0);
        EXPECT_DOUBLE_EQ(load.config._framePacing._decorativeIdleSeconds, FramePacingParams::kDefaultIdleSeconds) << "an attribute that is missing";
    }

    TEST(ApplicationConfigTest, BadFileWatchKeepsAutoAndIsReported) {
        const auto load = Load(R"(<root fileWatch="sometimes"/>)");
        EXPECT_TRUE(HasOnlyErrorAt(load, "fileWatch"));
        EXPECT_EQ(load.config._fileWatch, FileWatchSetting::Auto);
    }

    TEST(ApplicationConfigTest, BadTaskFrameBudgetKeepsTheDefaultAndIsReported) {
        const auto load = Load(R"(<root taskFrameBudgetMs="fast"/>)");
        EXPECT_TRUE(HasOnlyErrorAt(load, "taskFrameBudgetMs"));
        EXPECT_DOUBLE_EQ(load.config._taskFrameBudgetMs, kNoTaskFrameBudget);
    }

    TEST(ApplicationConfigTest, ReadsEveryMode) {
        EXPECT_EQ(Load(R"(<root mode="Editor"/>)").config._mode, RunMode::Editor);
        EXPECT_EQ(Load(R"(<root mode="Play"/>)").config._mode, RunMode::Play);
    }

    TEST(ApplicationConfigTest, UnknownModeKeepsEditorAndIsReported) {
        for (const char* xml : {R"(<root mode="game"/>)", R"(<root mode="Window"/>)", R"(<root mode=""/>)"}) {
            SCOPED_TRACE(xml);
            const auto load = Load(xml);
            EXPECT_EQ(load.config._mode, RunMode::Editor);
            ASSERT_TRUE(HasOnlyErrorAt(load, "mode"));
            EXPECT_NE(load.errors[0].errorMessage.find("Invalid enum value"), StringView::npos);
        }
    }

    TEST(ApplicationConfigTest, BadControlPortIsReportedUnderItsNameAndKeepsTheDefault) {
        for (const char* value : {"abc", "70000", "65536", "-1", ""}) {
            const String xml = Format("<root controlPort=\"{}\"/>", value);
            SCOPED_TRACE(xml.c_str());
            const auto load = Load(StringView(xml));
            EXPECT_EQ(load.config._controlPort, kDefaultControlPort);
            EXPECT_TRUE(HasOnlyErrorAt(load, ApplicationConfigFields::kControlPort));
        }
    }

    TEST(ApplicationConfigTest, BadBooleanIsReportedUnderItsNameAndKeepsTheDefault) {
        for (const StringView name : {ApplicationConfigFields::kControl, ApplicationConfigFields::kManualClock, ApplicationConfigFields::kHeadless}) {
            for (const char* value : {"yes", "True", "2", ""}) {
                const String xml = Format("<root {}=\"{}\"/>", name, value);
                SCOPED_TRACE(xml.c_str());
                const auto load = Load(StringView(xml));
                EXPECT_FALSE(load.config._control || load.config._manualClock || load.config._headless);
                EXPECT_TRUE(HasOnlyErrorAt(load, name));
            }
        }
    }

    TEST(ApplicationConfigTest, BooleanAndPortSpellingsAreAccepted) {
        EXPECT_TRUE(Load(R"(<root control="1"/>)").config._control);
        EXPECT_FALSE(Load(R"(<root control="0"/>)").config._control);
        EXPECT_TRUE(Load(R"(<root headless="true"/>)").config._headless);
        EXPECT_EQ(Load(R"(<root controlPort="0"/>)").config._controlPort, 0);
        EXPECT_EQ(Load(R"(<root controlPort="65535"/>)").config._controlPort, 65535);
    }

    TEST(ApplicationConfigTest, AnUnknownAttributeIsIgnored) {
        const auto load = Load(R"(<root type="A" fullscreen="yes" level="3"/>)");
        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._type, "A");
    }

    TEST(ApplicationConfigTest, LoadingSwitchesTheDeserializerToStrictValues) {
        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromString(R"(<root control="true"/>)"));
        LoadApplicationConfig(deserializer);
        EXPECT_TRUE(deserializer.IsStrictValues());
    }

    class ApplicationConfigRealFileTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(ApplicationConfigRealFileTest, TheShippedConfigLoadsWithoutErrors) {
        const auto load = LoadApplicationConfig();
        EXPECT_TRUE(load.found);
        EXPECT_TRUE(load.errors.empty());
        EXPECT_EQ(load.config._type, "SDL3ApplicationFabric");
        EXPECT_FALSE(load.config._path.empty());
    }

    TEST_F(ApplicationConfigRealFileTest, NoConfigGivesTheDefaultsAndIsNotFound) {
        const auto load = LoadApplicationConfig("NoSuchConfig"_intern);
        EXPECT_FALSE(load.found);
        EXPECT_TRUE(load.errors.empty());
        EXPECT_TRUE(load.config._type.empty());
        EXPECT_EQ(load.config._mode, RunMode::Editor);
        EXPECT_FALSE(load.config._control);
        EXPECT_EQ(load.config._controlPort, kDefaultControlPort);
    }

    // The engine starts in Editor mode; the mode of the config names a widgets config that exists
    TEST_F(ApplicationConfigRealFileTest, TheModeOfTheShippedConfigNamesAnExistingWidgetsConfig) {
        const auto load = LoadApplicationConfig();
        ASSERT_TRUE(load.found);
        EXPECT_EQ(load.config._mode, RunMode::Editor);
        EXPECT_TRUE(CoreManager::GetConfigManager().HasConfig(GetWidgetsConfigName(load.config._mode)));
    }

    namespace {

        /// A program's content root with @p shipped as its ApplicationConfig and, when @p projects is given or @p openProject is set, a
        /// project over it
        ApplicationConfigLoad LoadOverProgram(StringView shipped, StringView projects, bool openProject = false) {
            const TestTempFolder folder("application_config_project");
            const Path program = folder.Root() / "engine";
            const Path project = folder.Root() / "project";
            WriteFile(program / "config" / "ApplicationConfig.xml", shipped);
            FileSystem files;
            files.AddContentRoot(program);
            if (!projects.empty()) {
                WriteFile(project / "config" / "ApplicationConfig.xml", projects);
            }
            if (!projects.empty() || openProject) {
                MakeDirectory(project);
                EXPECT_TRUE(files.SetProjectFolder(project).has_value());
            }
            files.Initialize();
            ConfigManager configs{files};
            configs.Initialize();
            return LoadApplicationConfig(configs, "ApplicationConfig"_intern);
        }

        bool HasWarningAt(const ApplicationConfigLoad& load, StringView path) {
            return eastl::any_of(load.warnings.begin(), load.warnings.end(), [path](const DeserializeError& warning) { return warning.path == path; });
        }

        constexpr StringView kShippedConfig = R"(<root type="Program" renderer="ProgramRenderer" controlPort="9200"/>)";

    }  // namespace

    // A project may come from somebody else and must not open the control API
    TEST_F(ApplicationConfigRealFileTest, AProjectDoesNotSetTheControlSettings) {
        const auto load = LoadOverProgram(kShippedConfig, R"(<root type="Project" renderer="ProjectRenderer" control="true" controlPort="9100" manualClock="true" headless="true"/>)");

        EXPECT_TRUE(load.found);
        EXPECT_EQ(load.config._type, "Project");
        EXPECT_EQ(load.config._renderer, "ProjectRenderer");
        EXPECT_FALSE(load.config._control);
        EXPECT_EQ(load.config._controlPort, 9200);
        EXPECT_FALSE(load.config._manualClock);
        EXPECT_FALSE(load.config._headless);
        EXPECT_TRUE(load.errors.empty());
        for (const StringView name : {ApplicationConfigFields::kControl, ApplicationConfigFields::kControlPort, ApplicationConfigFields::kManualClock, ApplicationConfigFields::kHeadless}) {
            EXPECT_TRUE(HasWarningAt(load, name)) << name.data();
        }
    }

    TEST_F(ApplicationConfigRealFileTest, ABadControlValueOfAProjectStopsNothing) {
        const auto load = LoadOverProgram(kShippedConfig, R"(<root type="Project" control="yes" controlPort="abc"/>)");

        EXPECT_TRUE(load.errors.empty());
        EXPECT_FALSE(load.config._control);
        EXPECT_EQ(load.config._controlPort, 9200);
        EXPECT_TRUE(HasWarningAt(load, ApplicationConfigFields::kControl));
        EXPECT_FALSE(HasWarningAt(load, ApplicationConfigFields::kHeadless)) << "the project says nothing of it";
    }

    TEST_F(ApplicationConfigRealFileTest, AFileOfAProjectThatDoesNotLoadKeepsTheProgramsControlSettings) {
        const auto load = LoadOverProgram(kShippedConfig, "<root");

        EXPECT_EQ(load.config._controlPort, 9200);
    }

    TEST_F(ApplicationConfigRealFileTest, AProjectWithoutItsOwnFileIsToldOfNothingDropped) {
        const auto load = LoadOverProgram(R"(<root controlPort="abc"/>)", {}, true);

        EXPECT_FALSE(load.errors.empty()) << "the program's own bad value";
        EXPECT_FALSE(HasWarningAt(load, ApplicationConfigFields::kControlPort));
    }

    TEST_F(ApplicationConfigRealFileTest, WithoutAProjectTheControlSettingsAreTheFiles) {
        const auto load = LoadOverProgram(R"(<root control="true" controlPort="9100" manualClock="true" headless="true"/>)", {});

        EXPECT_TRUE(load.config._control);
        EXPECT_EQ(load.config._controlPort, 9100);
        EXPECT_TRUE(load.config._manualClock);
        EXPECT_TRUE(load.config._headless);
        EXPECT_TRUE(load.warnings.empty());
    }

    TEST(ApplicationConfigTest, ACommandLineReaderOverTheLoadedConfigOverridesFieldByField) {
        ApplicationConfig config = Load(R"(<root type="SDL3ApplicationFabric" control="true" controlPort="9000" headless="true"/>)").config;
        CommandLine line;
        line.Set(Vector<String>{"--control-port=9100", "--headless=false"});
        const StringView keys[] = {"controlPort", "headless", "control"};
        CommandLineDeserializer reader(line, keys);
        config.Deserialize(reader);
        reader.FinishLoad();

        EXPECT_FALSE(reader.HasErrors());
        EXPECT_EQ(config._controlPort, 9100);
        EXPECT_FALSE(config._headless);
        EXPECT_TRUE(config._control);
        EXPECT_EQ(config._type, "SDL3ApplicationFabric");
    }

}  // namespace BECore::Tests
