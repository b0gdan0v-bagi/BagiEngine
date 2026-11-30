// A config document by property path (Widgets/ConfigEditor/ConfigDocumentAccess): what an address names, the refusals, the steps and the snapshot.

#include <BECore/Audio/AudioSettings.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/ReflectedConfigDocumentTypes.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/ShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/ConfigEditor/ConfigDocumentAccess.h>
#include <Widgets/ConfigEditor/ConfigDocumentSession.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        const PoolString kLoggerConfig = "LoggerConfig"_intern;
        const PoolString kAudioConfig = "AudioConfig"_intern;
        const PoolString kAssertConfig = "AssertHandlersConfig"_intern;
        const PoolString kProbeConfig = "AccessProbeConfig"_intern;
        const PoolString kTextConfig = "AccessTextConfig"_intern;
        constexpr StringView kProbeText =
            "<root limit=\"5\"><items><item type=\"ProbeDocumentBag\"><marks><item value=\"3\"/><item value=\"1\"/></marks><scores><entry key=\"a\" value=\"2\"/></scores></item></items></root>";

        PropertyValue Integer(int64_t value) {
            return PropertyValue(std::in_place_type<int64_t>, value);
        }

        PropertyValue Number(double value) {
            return PropertyValue(std::in_place_type<double>, value);
        }

        PropertyValue Flag(bool value) {
            return PropertyValue(std::in_place_type<bool>, value);
        }

        PropertyValue Text(StringView value) {
            return PropertyValue(std::in_place_type<String>, String(value));
        }

        Vector<StringView> Lines(const String& text) {
            Vector<StringView> lines;
            StringView rest(text);
            while (!rest.empty()) {
                const size_t end = rest.find('\n');
                lines.push_back(rest.substr(0, end));
                rest.remove_prefix(end == StringView::npos ? rest.size() : end + 1);
            }
            return lines;
        }

    }  // namespace

    /// Sessions over copies of shipped configs and a config of the test types, in a temporary folder
    class ConfigDocumentAccessTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("cfg_doc_access");
            MakeEmptyDirectory(_dir);
            for (const PoolString shipped : {kLoggerConfig, kAudioConfig, kAssertConfig}) {
                WriteFile(FileOf(shipped), ReadShippedConfig(Format("{}.xml", shipped.ToStringView())));
            }
            WriteFile(FileOf(kProbeConfig), kProbeText);
            WriteFile(FileOf(kTextConfig), "<AccessTextConfig value=\"one\"/>\n");
            ASSERT_TRUE(_fileSystem.Mount(MountPoints::config, _dir));
            _manager.Initialize();
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        Path FileOf(PoolString config) const {
            return _dir / Format("{}.xml", config.ToStringView());
        }

        /// The value at @p path as JSON, or the code of the refusal
        static String Read(ConfigDocumentSession& session, StringView path) {
            String text;
            JsonWriter writer(text);
            const std::expected<void, ControlError> written = WriteConfigSnapshot(session, path, writer);
            return written ? text : written.error().code;
        }

        /// The leaf at @p path as `get` answers it, written as JSON, or the code of the refusal
        static String Get(ConfigDocumentSession& session, StringView path) {
            const std::expected<PropertyValue, ControlError> value = ReadConfigValue(session, path);
            if (!value) {
                return value.error().code;
            }
            String text;
            JsonWriter writer(text);
            WritePropertyValue(writer, *value);
            return text;
        }

        /// "ok", or the code of the refusal
        static String Set(ConfigDocumentSession& session, StringView path, const PropertyValue& value) {
            const std::expected<void, ControlError> written = WriteConfigValue(session, path, value);
            return written ? String("ok") : written.error().code;
        }

        static void StepBack(ConfigDocumentSession& session) {
            EXPECT_EQ(session.Undo([](StringView) {}), EditResult::Applied);
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ContentCookRegistry _probes;
        const CookableConfig<ProbeDocumentRoot> _cookable{"AccessProbeConfig", false, _probes};
    };

    TEST_F(ConfigDocumentAccessTest, APathNamesALeafOfAnElementOrOfTheRoot) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);

        EXPECT_EQ(Get(logger, "sinks[0].type"), "\"OutputSink\"");
        EXPECT_EQ(Get(logger, "sinks[1].enabled"), "false");
        EXPECT_EQ(Get(logger, "sinks[2].priority"), "100");
        EXPECT_EQ(Get(logger, "sinks[2].filename"), "\"engine.log\"");
        EXPECT_EQ(Get(audio, "voices"), "16");
        EXPECT_EQ(Get(audio, "master.muted"), "false");
        EXPECT_EQ(Get(probe, "limit"), "5");
        EXPECT_EQ(Get(probe, "items[0].marks[1]"), "1");
        EXPECT_EQ(Get(probe, "items[0].scores[\"a\"]"), "2");

        EXPECT_EQ(Get(logger, "sinks"), "not_a_value");
        EXPECT_EQ(Get(logger, "sinks[0]"), "not_a_value");
        EXPECT_EQ(Get(audio, "master"), "not_a_value");
        EXPECT_EQ(Get(logger, "sinks[4].priority"), "not_found");
        EXPECT_EQ(Get(logger, "sinks.priority"), "not_found");
        EXPECT_EQ(Get(logger, "sinks[0].nothing"), "not_found");
        EXPECT_EQ(Get(logger, "priority"), "not_found") << "the config has no field of its own";
        EXPECT_EQ(Get(logger, "sinks["), "invalid_path");
        EXPECT_EQ(Get(logger, ""), "invalid_path");
    }

    TEST_F(ConfigDocumentAccessTest, EveryWriteIsAStepOfItsOwnThatUndoAndRedoWalk) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ConfigDocumentSession logger(_manager, kLoggerConfig);

        EXPECT_EQ(Set(audio, "master.volume", Number(0.5)), "ok");
        EXPECT_EQ(Set(audio, "master.volume", Number(0.25)), "ok");
        EXPECT_EQ(Set(audio, "master.volume", Number(0.25)), "ok");
        EXPECT_EQ(Set(logger, "sinks[1].enabled", Flag(true)), "ok");
        EXPECT_EQ(Set(logger, "sinks[1].enabled", Flag(true)), "ok");

        EXPECT_EQ(audio.GetHistory().GetStepCount(), 2u) << "the value held already is no step";
        EXPECT_EQ(logger.GetHistory().GetStepCount(), 1u);
        EXPECT_TRUE(audio.HasUnsavedEdits());
        EXPECT_TRUE(logger.HasUnsavedEdits());

        StepBack(audio);
        EXPECT_EQ(Get(audio, "master.volume"), "0.5");
        StepBack(audio);
        EXPECT_EQ(Get(audio, "master.volume"), "1.0");
        EXPECT_FALSE(audio.HasUnsavedEdits());
        EXPECT_EQ(audio.Redo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(Get(audio, "master.volume"), "0.5");
        StepBack(logger);
        EXPECT_EQ(Get(logger, "sinks[1].enabled"), "false");
        EXPECT_FALSE(logger.HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentAccessTest, AWriteJoinsNoGestureOfAnEditorAndNoneJoinsIt) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ReflectedConfigDocument* const document = audio.GetDocument();
        ASSERT_NE(document, nullptr);
        auto& settings = *static_cast<AudioSettings*>(document->GetRoot()->object.Get());
        // Two notes of one object make one step, as the frames of a drag do
        settings._voices = 2;
        document->NoteChange();

        EXPECT_EQ(Set(audio, "voices", Integer(3)), "ok");
        settings._voices = 4;
        document->NoteChange();

        EXPECT_EQ(audio.GetHistory().GetStepCount(), 3u);
    }

    TEST_F(ConfigDocumentAccessTest, ARefusedWriteSaysWhyAndChangesNothing) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        // A name no reader would take back
        const String tooLong = FreshText("owner") + String(ReaderLimits::kMaxPoolStringBytes, 'x');

        EXPECT_EQ(Set(audio, "master.volume", Number(2.0)), "out_of_range");
        EXPECT_EQ(Set(audio, "master.volume", Text("loud")), "type_mismatch");
        EXPECT_EQ(Set(audio, "master", Number(1.0)), "not_a_value");
        EXPECT_EQ(Set(logger, "sinks[0].enabled", Text("true")), "type_mismatch");
        EXPECT_EQ(Set(logger, "sinks[0].type", Text("ConsoleSink")), "read_only");
        EXPECT_EQ(Set(logger, "sinks[0]", Flag(true)), "not_a_value");
        EXPECT_EQ(Set(logger, "sinks[9].priority", Integer(1)), "not_found");
        EXPECT_EQ(Set(probe, "owner", Text(tooLong)), "interning");
        EXPECT_FALSE(PoolString::Find(StringView(tooLong)).has_value());

        for (ConfigDocumentSession* session : {&audio, &logger, &probe}) {
            EXPECT_FALSE(session->HasUnsavedEdits());
            EXPECT_EQ(session->GetHistory().GetStepCount(), 0u);
        }
    }

    TEST_F(ConfigDocumentAccessTest, ANameNoFileHadYetIsWritten) {
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        const String stranger = FreshText("owner");
        ASSERT_FALSE(PoolString::Find(StringView(stranger)).has_value());

        EXPECT_EQ(Set(probe, "owner", Text(stranger)), "ok");

        EXPECT_EQ(Get(probe, "owner"), Format("\"{}\"", stranger));
        EXPECT_TRUE(probe.HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentAccessTest, TheEnabledFieldOfATypeThatReflectsOneIsWrittenAsAField) {
        ConfigDocumentSession handlers(_manager, kAssertConfig);
        ASSERT_EQ(Get(handlers, "handlers[1].type"), "\"DebugBreakHandler\"");

        EXPECT_EQ(Set(handlers, "handlers[1].enabled", Flag(false)), "ok");

        EXPECT_EQ(Get(handlers, "handlers[1].enabled"), "false");
        ASSERT_TRUE(handlers.Save());
        EXPECT_NE(ReadFile(FileOf(kAssertConfig)).find("enabled=\"false\""), String::npos);
    }

    TEST_F(ConfigDocumentAccessTest, ASaveAfterOneWriteChangesOneLine) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        const String before = ReadFile(FileOf(kLoggerConfig));

        EXPECT_EQ(Set(logger, "sinks[2].priority", Integer(7)), "ok");
        ASSERT_TRUE(logger.Save());

        const String after = ReadFile(FileOf(kLoggerConfig));
        const Vector<StringView> was = Lines(before);
        const Vector<StringView> is = Lines(after);
        ASSERT_EQ(was.size(), is.size());
        size_t changed = 0;
        for (size_t i = 0; i < was.size(); ++i) {
            if (was[i] != is[i]) {
                ++changed;
                EXPECT_NE(is[i].find("priority=\"7\""), StringView::npos);
            }
        }
        EXPECT_EQ(changed, 1u);
    }

    TEST_F(ConfigDocumentAccessTest, ASnapshotOfTheWholeDocumentReadsBack) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        EXPECT_EQ(Set(audio, "voices", Integer(8)), "ok");
        EXPECT_EQ(Set(audio, "music.volume", Number(0.5)), "ok");

        const String snapshot = Read(audio, "");
        AudioSettings settings;
        JsonDeserializer reader;
        reader.SetDiagnostics(DiagnosticsMode::Error);
        ASSERT_TRUE(reader.Load(snapshot));
        settings.Deserialize(reader);
        reader.FinishLoad();

        EXPECT_FALSE(reader.HasErrors()) << snapshot.c_str();
        EXPECT_EQ(settings._voices, 8u);
        EXPECT_EQ(settings._music._volume, 0.5f);

        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        EXPECT_EQ(Read(probe, ""), R"({"items":[{"type":"ProbeDocumentBag","enabled":true,"marks":[3,1],"scores":[{"key":"a","value":2}]}],"limit":5,"owner":""})");
    }

    TEST_F(ConfigDocumentAccessTest, ASnapshotOfAPathIsTheValueItNames) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        const String console = R"({"type":"ConsoleSink","enabled":false,"minLevel":"Debug","priority":0,"colorEnabled":true})";

        EXPECT_EQ(Read(logger, "sinks[1]"), console);
        const String sinks = Read(logger, "sinks");
        EXPECT_EQ(sinks.find(R"([{"type":"OutputSink","enabled":true,)"), 0u) << sinks.c_str();
        EXPECT_NE(sinks.find(console), String::npos) << "a disabled element is listed too";
        EXPECT_EQ(Read(logger, "sinks[1].colorEnabled"), "true");
        EXPECT_EQ(Read(logger, "sinks[1].type"), "\"ConsoleSink\"");
        EXPECT_EQ(Read(audio, "master"), R"({"volume":1.0,"muted":false})");
        EXPECT_EQ(Read(probe, "items[0].marks"), "[3,1]");
        EXPECT_EQ(Read(probe, "items[0].scores"), R"([{"key":"a","value":2}])");

        EXPECT_EQ(Read(logger, "sinks[7]"), "not_found");
        EXPECT_EQ(Read(audio, "master.nothing"), "not_found");
    }

    TEST_F(ConfigDocumentAccessTest, AConfigEditedAsTextTakesNoAccessAndSaysWhy) {
        ConfigDocumentSession text(_manager, kTextConfig);
        String out;
        JsonWriter writer(out);

        const std::expected<PropertyValue, ControlError> value = ReadConfigValue(text, "value");

        ASSERT_FALSE(value.has_value());
        EXPECT_EQ(value.error().code, "not_editable");
        EXPECT_EQ(value.error().message, text.GetTextModeNote());
        EXPECT_EQ(Set(text, "value", Text("two")), "not_editable");
        EXPECT_EQ(Read(text, ""), "not_editable");
    }

}  // namespace BECore::Tests
