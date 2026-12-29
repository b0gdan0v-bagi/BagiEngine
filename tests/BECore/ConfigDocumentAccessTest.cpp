// A config document by property path (Widgets/ConfigEditor/ConfigDocumentAccess): what an address names, the refusals, the steps and the snapshot.

#include <BECore/Audio/AudioSettings.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/ReflectedConfigDocumentTypes.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Tutorial/TutorialData.h>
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
        const PoolString kProbeConfig = "AccessProbeConfig"_intern;
        const PoolString kTextConfig = "AccessTextConfig"_intern;
        const PoolString kGuardedConfig = "AccessGuardedConfig"_intern;
        const PoolString kTutorialConfig = "AccessTutorialConfig"_intern;
        const PoolString kContextConfig = "AccessContextConfig"_intern;
        constexpr StringView kProbeText =
            "<root limit=\"5\"><items><item type=\"ProbeDocumentBag\"><marks><item value=\"3\"/><item value=\"1\"/></marks><scores><entry key=\"a\" value=\"2\"/></scores></item></items></root>";

        constexpr StringView kGuardedText =
            "<root locked=\"1\"><part shown=\"1\" fixed=\"2\" secret=\"3\"/><parts><item shown=\"9\" fixed=\"8\" secret=\"7\"/></parts><marks><item value=\"3\"/></marks></root>";

        /// Values that read the context and the named formulas of their own document; `three` folds into a constant, which the file alone still spells by name.
        /// No formula reads the context, so a change of its levels is for the values alone to refuse
        constexpr StringView kTutorialText = R"(<Tutorials>
  <context view="TutorialTestView"/>
  <formulas><formula name="three" expr="3"/></formulas>
  <tutorials>
    <tutorial id="first">
      <steps>
        <step id="one" confirm="true" text="t.one"><when from="view.canPung"/><done expr="view.melds > 0"/></step>
        <step id="two" confirm="true" text="t.two"><done expr="view.discards > 0"/><args><arg name="n"><integer expr="three"/></arg></args></step>
      </steps>
    </tutorial>
  </tutorials>
</Tutorials>)";

        constexpr StringView kContextText = R"(<root><context hero="ProbeDocumentStats"/><items><item type="ProbeDocumentReader"><amount from="hero.power"/></item></items></root>)";

        /// @p text with its first @p from written as @p to; the case fails when there is none
        String Replaced(const String& text, StringView from, StringView to) {
            const size_t at = text.find(from.data(), 0, from.size());
            if (at == String::npos) {
                ADD_FAILURE() << "no " << String(from).c_str() << " in " << text.c_str();
                return text;
            }
            String result(text);
            result.replace(at, from.size(), to.data(), to.size());
            return result;
        }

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
            for (const PoolString shipped : {kLoggerConfig, kAudioConfig}) {
                WriteFile(FileOf(shipped), ReadShippedConfig(Format("{}.xml", shipped.ToStringView())));
            }
            WriteFile(FileOf(kProbeConfig), kProbeText);
            WriteFile(FileOf(kTextConfig), "<AccessTextConfig value=\"one\"/>\n");
            WriteFile(FileOf(kGuardedConfig), kGuardedText);
            WriteFile(FileOf(kTutorialConfig), kTutorialText);
            WriteFile(FileOf(kContextConfig), kContextText);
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

        /// "changed" or "same" for a put that was accepted, else the code of the refusal
        static String Put(ConfigDocumentSession& session, StringView path, StringView json) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(json).has_value()) << String(json).c_str();
            const std::expected<bool, ControlError> changed = PutConfigValue(session, path, JsonView(tape, 0));
            if (!changed) {
                return changed.error().code;
            }
            return *changed ? "changed" : "same";
        }

        /// "<at>/<size>" of an accepted list edit, else the code of the refusal
        static String Insert(ConfigDocumentSession& session, StringView path, Optional<size_t> at = {}, StringView type = {}, StringView element = {}) {
            JsonTape tape;
            Optional<JsonView> given;
            if (!element.empty()) {
                EXPECT_TRUE(tape.Parse(element).has_value()) << String(element).c_str();
                given = JsonView(tape, 0);
            }
            const std::expected<ListEditResult, ControlError> inserted = InsertConfigListElement(session, path, at, type, given);
            return inserted ? Format("{}/{}", inserted->at, inserted->size) : inserted.error().code;
        }

        static String Remove(ConfigDocumentSession& session, StringView path, size_t at) {
            const std::expected<ListEditResult, ControlError> removed = RemoveConfigListElement(session, path, at);
            return removed ? Format("{}/{}", removed->at, removed->size) : removed.error().code;
        }

        static void StepBack(ConfigDocumentSession& session) {
            EXPECT_EQ(session.Undo([](StringView) {}), EditResult::Applied);
        }

        Path _dir;
        FileSystem _fileSystem;
        ConfigManager _manager{_fileSystem};
        ContentCookRegistry _probes;
        const CookableConfig<ProbeDocumentRoot> _cookable{"AccessProbeConfig", false, _probes};
        const CookableConfig<ProbeDocumentGuarded> _guarded{"AccessGuardedConfig", false, _probes};
        const CookableConfig<TutorialLibrary> _tutorial{"AccessTutorialConfig", false, _probes};
        const CookableConfig<ProbeDocumentContextRoot> _linked{"AccessContextConfig", false, _probes};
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
        WriteFile(FileOf(kProbeConfig), "<root><items><item type=\"ProbeDocumentSwitch\"/></items></root>");
        ASSERT_TRUE(_manager.ReloadConfig(kProbeConfig));
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);

        EXPECT_EQ(Set(probe, "items[0].enabled", Flag(false)), "ok");

        EXPECT_EQ(Get(probe, "items[0].enabled"), "false");
        ASSERT_TRUE(probe.Save());
        EXPECT_NE(ReadFile(FileOf(kProbeConfig)).find("enabled=\"false\""), String::npos);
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

    TEST_F(ConfigDocumentAccessTest, APutOfAStructOrAListIsOneStepThatUndoAndRedoWalk) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);

        EXPECT_EQ(Put(audio, "music", R"({"volume":0.5,"muted":true})"), "changed");
        EXPECT_EQ(Put(audio, "music", R"({"volume":0.5,"muted":true})"), "same");
        EXPECT_EQ(Put(audio, "voices", "4"), "changed") << "a leaf is a write of it";
        EXPECT_EQ(Put(audio, "voices", "4"), "same");
        EXPECT_EQ(Put(probe, "items[0].marks", "[7,8,9]"), "changed");
        EXPECT_EQ(Put(probe, "items[0].scores", R"([{"key":"b","value":4}])"), "changed");

        EXPECT_EQ(Read(audio, "music"), R"({"volume":0.5,"muted":true})");
        EXPECT_EQ(Read(probe, "items[0].marks"), "[7,8,9]");
        EXPECT_EQ(Read(probe, "items[0].scores"), R"([{"key":"b","value":4}])");
        EXPECT_EQ(audio.GetHistory().GetStepCount(), 2u) << "a value held already is no step";
        EXPECT_EQ(probe.GetHistory().GetStepCount(), 2u);

        StepBack(probe);
        EXPECT_EQ(Read(probe, "items[0].scores"), R"([{"key":"a","value":2}])");
        EXPECT_EQ(Read(probe, "items[0].marks"), "[7,8,9]");
        StepBack(probe);
        EXPECT_EQ(Read(probe, "items[0].marks"), "[3,1]");
        EXPECT_FALSE(probe.HasUnsavedEdits());
        EXPECT_EQ(probe.Redo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(Read(probe, "items[0].marks"), "[7,8,9]");
        StepBack(audio);
        StepBack(audio);
        EXPECT_EQ(Read(audio, "music"), R"({"volume":1.0,"muted":false})");
        EXPECT_FALSE(audio.HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentAccessTest, APutOfAKeyLeftOutIsTheDefaultNotWhatTheFieldHeld) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ASSERT_EQ(Put(audio, "music", R"({"volume":0.5,"muted":true})"), "changed");

        EXPECT_EQ(Put(audio, "music", R"({"muted":true})"), "changed");

        EXPECT_EQ(Read(audio, "music"), R"({"volume":1.0,"muted":true})");
    }

    TEST_F(ConfigDocumentAccessTest, ARefusedPutChangesNothingAndLeavesNoStep) {
        ConfigDocumentSession audio(_manager, kAudioConfig);
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        const String before = Read(audio, "");

        EXPECT_EQ(Put(audio, "music", R"({"volume":0.5,"loud":true})"), "invalid_params") << "an unknown key";
        EXPECT_EQ(Put(audio, "music", R"({"volume":"loud"})"), "invalid_params");
        EXPECT_EQ(Put(audio, "music", R"({"volume":2.0})"), "invalid_params") << "out of the range of the field";
        EXPECT_EQ(Put(audio, "music", "[1]"), "invalid_params");
        EXPECT_EQ(Put(audio, "master.volume", "[1]"), "type_mismatch") << "an object or a list goes at a field, whole";
        EXPECT_EQ(Put(audio, "nothing", R"({"a":1})"), "not_found");
        EXPECT_EQ(Put(audio, "master.volume", "2.0"), "out_of_range");
        EXPECT_EQ(Put(logger, "sinks", "[]"), "not_editable");
        EXPECT_EQ(Put(logger, "sinks[0]", R"({"priority":1})"), "not_editable");
        EXPECT_EQ(Put(logger, "sinks[0].type", R"({"a":1})"), "type_mismatch");
        EXPECT_EQ(Put(logger, "sinks[0].type", "\"ConsoleSink\""), "read_only");
        EXPECT_EQ(Put(logger, "sinks[9].priority", "1"), "not_found");
        EXPECT_EQ(Put(probe, "items[0].marks", R"([1,"x"])"), "invalid_params");

        EXPECT_EQ(Read(audio, ""), before);
        for (ConfigDocumentSession* session : {&audio, &logger, &probe}) {
            EXPECT_FALSE(session->HasUnsavedEdits());
            EXPECT_EQ(session->GetHistory().GetStepCount(), 0u);
        }
    }

    TEST_F(ConfigDocumentAccessTest, APutRefusesWhatIsReadOnlyOrHiddenAtAnyDepth) {
        ConfigDocumentSession guarded(_manager, kGuardedConfig, _probes);
        ASSERT_NE(guarded.GetDocument(), nullptr) << guarded.GetTextModeNote().c_str();

        EXPECT_EQ(Put(guarded, "locked", "5"), "read_only");
        EXPECT_EQ(Put(guarded, "part", R"({"shown":4,"fixed":2,"secret":3})"), "changed") << "protected values left as they are";
        EXPECT_EQ(Put(guarded, "part", R"({"shown":4,"fixed":9,"secret":3})"), "read_only");
        EXPECT_EQ(Put(guarded, "part", R"({"shown":4,"fixed":2,"secret":9})"), "hidden");
        EXPECT_EQ(Put(guarded, "parts", R"([{"shown":9}])"), "hidden") << "a key left out is the default, which differs";
        EXPECT_EQ(Put(guarded, "parts", R"([{"shown":9,"fixed":1,"secret":7}])"), "read_only");
        EXPECT_EQ(Put(guarded, "parts", R"([{"shown":9,"fixed":8,"secret":7},{"shown":1}])"), "hidden") << "a new element holds protected values";
        EXPECT_EQ(Put(guarded, "parts", R"([{"shown":1,"fixed":8,"secret":7}])"), "changed");

        EXPECT_EQ(Read(guarded, "part"), R"({"shown":4,"fixed":2,"secret":3})");
        EXPECT_EQ(guarded.GetHistory().GetStepCount(), 2u);
    }

    TEST_F(ConfigDocumentAccessTest, ASaveWritesAPutFieldIntoTheFileAndKeepsTheRest) {
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        ASSERT_EQ(Put(probe, "items[0].marks", "[7,8,9]"), "changed");

        ASSERT_TRUE(probe.Save());

        const String file = ReadFile(FileOf(kProbeConfig));
        EXPECT_NE(file.find("<item value=\"9\" />"), String::npos) << file.c_str();
        EXPECT_NE(file.find("<entry key=\"a\" value=\"2\" />"), String::npos) << file.c_str();
        EXPECT_NE(file.find("limit=\"5\""), String::npos);
        ConfigDocumentSession again(_manager, kProbeConfig, _probes);
        EXPECT_EQ(Read(again, "items[0].marks"), "[7,8,9]");
    }

    TEST_F(ConfigDocumentAccessTest, AnElementIsInsertedIntoAListInsideAnObjectAndTakenOut) {
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        ConfigDocumentSession guarded(_manager, kGuardedConfig, _probes);

        EXPECT_EQ(Insert(probe, "items[0].marks"), "2/3") << "the end, a default element";
        EXPECT_EQ(Insert(probe, "items[0].marks", 0), "0/4");
        EXPECT_EQ(Read(probe, "items[0].marks"), "[0,3,1,0]");
        EXPECT_EQ(Remove(probe, "items[0].marks", 1), "1/3");
        EXPECT_EQ(Read(probe, "items[0].marks"), "[0,1,0]");
        EXPECT_EQ(Insert(probe, "items[0].marks", 1, {}, R"({"value":9})"), "1/4") << "a value of a list is an element of data as a file holds it";
        EXPECT_EQ(Read(probe, "items[0].marks"), "[0,9,1,0]");
        EXPECT_EQ(probe.GetHistory().GetStepCount(), 4u);

        EXPECT_EQ(Insert(guarded, "sizes", {}, {}, R"({"width":5})"), "0/1") << "an element as a file holds it: a key left out is the default";
        EXPECT_EQ(Insert(guarded, "sizes", 0, {}, R"({"width":7,"height":8})"), "0/2");
        EXPECT_EQ(Read(guarded, "sizes"), R"([{"width":7,"height":8},{"width":5,"height":2}])");
        EXPECT_EQ(Insert(guarded, "parts", 0), "0/2") << "a default element, though it holds protected values";
        EXPECT_EQ(Read(guarded, "parts[0]"), R"({"shown":1,"fixed":2,"secret":3})");

        StepBack(guarded);
        StepBack(guarded);
        EXPECT_EQ(Read(guarded, "sizes"), R"([{"width":5,"height":2}])");
        StepBack(guarded);
        EXPECT_EQ(Read(guarded, "sizes"), "[]");
        EXPECT_FALSE(guarded.HasUnsavedEdits());
        EXPECT_EQ(guarded.Redo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(Read(guarded, "sizes"), R"([{"width":5,"height":2}])");
        StepBack(probe);
        StepBack(probe);
        EXPECT_EQ(Read(probe, "items[0].marks"), "[0,3,1,0]");
    }

    TEST_F(ConfigDocumentAccessTest, AListEditThatIsRefusedChangesNothingAndLeavesNoStep) {
        ConfigDocumentSession probe(_manager, kProbeConfig, _probes);
        ConfigDocumentSession guarded(_manager, kGuardedConfig, _probes);
        ConfigDocumentSession logger(_manager, kLoggerConfig);

        EXPECT_EQ(Insert(probe, "items[0].marks", 3), "out_of_range");
        EXPECT_EQ(Insert(probe, "items[0].marks", {}, "Thing"), "type_mismatch") << "a list of values has no classes";
        EXPECT_EQ(Insert(probe, "items[0].marks", {}, {}, R"({"stray":1})"), "invalid_params") << "an element that does not read";
        EXPECT_EQ(Insert(probe, "items[0].marks", {}, "Thing", R"({"value":1})"), "invalid_params") << "no class beside an element of data";
        EXPECT_EQ(Insert(probe, "limit"), "not_a_list");
        EXPECT_EQ(Insert(probe, "items[0]"), "not_a_list");
        EXPECT_EQ(Insert(probe, "items[0].nothing"), "not_found");
        EXPECT_EQ(Insert(probe, "items[5].marks"), "not_found");
        EXPECT_EQ(Remove(probe, "items[0].marks", 2), "out_of_range");
        EXPECT_EQ(Remove(probe, "items[0].scores", 0), "not_a_list");
        EXPECT_EQ(Insert(guarded, "sizes", {}, {}, R"({"width":5,"loud":1})"), "invalid_params") << "an unknown key";
        EXPECT_EQ(Insert(guarded, "sizes", {}, {}, R"({"width":"five"})"), "invalid_params");
        EXPECT_EQ(Insert(guarded, "sizes", 1, {}, R"({"width":5})"), "out_of_range");
        EXPECT_EQ(Insert(guarded, "sizes", {}, "Thing", R"({"width":5})"), "invalid_params");
        EXPECT_EQ(Insert(guarded, "parts", {}, {}, R"({"shown":5})"), "hidden") << "protected values are not written by a client";
        EXPECT_EQ(Insert(logger, "sinks"), "type_mismatch") << "a list of classes needs one";
        EXPECT_EQ(Insert(logger, "sinks", 5, "ConsoleSink"), "out_of_range");
        EXPECT_EQ(Insert(logger, "sinks", {}, "Nothing"), "unknown_type");
        EXPECT_EQ(Insert(logger, "sinks", {}, "ViewportWidget"), "unknown_type") << "a class of no sink";
        EXPECT_EQ(Insert(logger, "sinks", {}, {}, R"({"enabled":false})"), "type_mismatch") << "the element names its class";
        EXPECT_EQ(Insert(logger, "sinks", {}, {}, R"({"type":3})"), "invalid_params");
        EXPECT_EQ(Insert(logger, "sinks", {}, {}, R"({"type":"FileSink","loud":true})"), "invalid_params") << "an unknown key";
        EXPECT_EQ(Insert(logger, "sinks", {}, {}, R"({"type":"FileSink","priority":"first"})"), "invalid_params");
        EXPECT_EQ(Insert(logger, "sinks", {}, "ConsoleSink", R"({"type":"FileSink"})"), "invalid_params") << "two classes are no choice";
        EXPECT_EQ(Remove(logger, "sinks", 4), "out_of_range");
        EXPECT_EQ(Remove(logger, "sinks[0]", 0), "not_a_list");

        EXPECT_EQ(Read(probe, "items[0].marks"), "[3,1]");
        EXPECT_EQ(Read(guarded, "parts"), R"([{"shown":9,"fixed":8,"secret":7}])");
        EXPECT_EQ(Read(guarded, "sizes"), "[]");
        for (ConfigDocumentSession* session : {&probe, &guarded, &logger}) {
            EXPECT_FALSE(session->HasUnsavedEdits());
            EXPECT_EQ(session->GetHistory().GetStepCount(), 0u);
        }
    }

    TEST_F(ConfigDocumentAccessTest, ASaveWritesTheListAfterAnInsertAndARemove) {
        ConfigDocumentSession guarded(_manager, kGuardedConfig, _probes);
        ASSERT_EQ(Insert(guarded, "sizes", {}, {}, R"({"width":5})"), "0/1");
        ASSERT_EQ(Insert(guarded, "parts"), "1/2");
        ASSERT_EQ(Remove(guarded, "parts", 0), "0/1");

        ASSERT_TRUE(guarded.Save());

        ConfigDocumentSession again(_manager, kGuardedConfig, _probes);
        EXPECT_EQ(Read(again, "sizes"), R"([{"width":5,"height":2}])");
        EXPECT_EQ(Read(again, "parts"), R"([{"shown":1,"fixed":2,"secret":3}])");
    }

    TEST_F(ConfigDocumentAccessTest, AnElementOfAFactoryListIsInsertedAndTakenOutAsStepsThatUndoAndRedoWalk) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        const String before = Read(logger, "");

        EXPECT_EQ(Insert(logger, "sinks", 1, "ConsoleSink"), "1/5");
        EXPECT_EQ(Read(logger, "sinks[1]"), R"({"type":"ConsoleSink","enabled":true,"minLevel":"Debug","priority":0,"colorEnabled":true})") << "a default element, enabled";
        EXPECT_EQ(Insert(logger, "sinks", {}, {}, R"({"type":"FileSink","enabled":false,"priority":3,"filename":"a.log"})"), "5/6") << "an element as a file holds it";
        EXPECT_EQ(Read(logger, "sinks[5]"), R"({"type":"FileSink","enabled":false,"minLevel":"Debug","priority":3,"filename":"a.log","append":false})");
        EXPECT_EQ(Remove(logger, "sinks", 0), "0/5");
        EXPECT_EQ(Get(logger, "sinks[0].type"), "\"ConsoleSink\"");
        EXPECT_EQ(logger.GetHistory().GetStepCount(), 3u);

        StepBack(logger);
        EXPECT_EQ(Get(logger, "sinks[0].type"), "\"OutputSink\"");
        StepBack(logger);
        StepBack(logger);
        EXPECT_EQ(Read(logger, ""), before);
        EXPECT_FALSE(logger.HasUnsavedEdits());
        EXPECT_EQ(logger.Redo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(Get(logger, "sinks[1].type"), "\"ConsoleSink\"");
        EXPECT_TRUE(logger.HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentAccessTest, AnElementRemovedComesBackWithItsFieldsTypeAndEnabled) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        ASSERT_EQ(Set(logger, "sinks[1].priority", Integer(9)), "ok");
        const String console = Read(logger, "sinks[1]");

        EXPECT_EQ(Remove(logger, "sinks", 1), "1/3");
        EXPECT_EQ(Get(logger, "sinks[1].type"), "\"FileSink\"");
        StepBack(logger);

        EXPECT_EQ(Read(logger, "sinks[1]"), console) << "the disabled box and the edit of it";
        EXPECT_EQ(Get(logger, "sinks[1].enabled"), "false");
    }

    TEST_F(ConfigDocumentAccessTest, ASaveWritesTheInsertedElementAndDropsTheRemovedOneKeepingTheRestAsWritten) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);
        ASSERT_EQ(Insert(logger, "sinks", 3, {}, R"({"type":"FileSink","filename":"a.log","priority":3})"), "3/5");
        ASSERT_EQ(Remove(logger, "sinks", 1), "1/4");

        ASSERT_TRUE(logger.Save());

        const String after = ReadFile(FileOf(kLoggerConfig));
        EXPECT_NE(after.find("filename=\"a.log\""), String::npos) << after.c_str();
        EXPECT_EQ(after.find("ConsoleSink\" enabled"), String::npos) << "the removed element is gone";
        EXPECT_NE(after.find("<!-- File sink runs after Output -->"), String::npos) << "the comments stay";
        EXPECT_NE(after.find("filename=\"engine.log\" append=\"false\""), String::npos) << "the other elements stay as written";
        EXPECT_FALSE(logger.HasUnsavedEdits());
        ConfigDocumentSession again(_manager, kLoggerConfig);
        EXPECT_EQ(Read(again, ""), Read(logger, ""));
        EXPECT_EQ(Get(again, "sinks[2].filename"), "\"a.log\"");
        EXPECT_EQ(Get(again, "sinks[2].priority"), "3");
    }

    TEST_F(ConfigDocumentAccessTest, AnInsertAndTheRemovalOfTheSameElementLeaveNothingUnsaved) {
        ConfigDocumentSession logger(_manager, kLoggerConfig);

        ASSERT_EQ(Insert(logger, "sinks", 0, "ConsoleSink"), "0/5");
        EXPECT_TRUE(logger.HasUnsavedEdits());
        ASSERT_EQ(Remove(logger, "sinks", 0), "0/4");

        EXPECT_FALSE(logger.HasUnsavedEdits()) << "the document holds what it loaded";
    }

    TEST_F(ConfigDocumentAccessTest, AValueThatReadsTheDocumentsContextIsPutBackAndPutAnew) {
        ConfigDocumentSession tutorial(_manager, kTutorialConfig, _probes);
        ConfigDocumentSession linked(_manager, kContextConfig, _probes);
        ASSERT_NE(tutorial.GetDocument(), nullptr) << tutorial.GetTextModeNote().c_str();
        ASSERT_NE(linked.GetDocument(), nullptr) << linked.GetTextModeNote().c_str();
        const String tutorials = Read(tutorial, "tutorials");
        const String amount = Read(linked, "items[0].amount");

        EXPECT_EQ(Put(tutorial, "tutorials", tutorials), "same");
        EXPECT_EQ(Put(linked, "items[0].amount", amount), "same");
        EXPECT_EQ(tutorial.GetHistory().GetStepCount(), 0u);
        EXPECT_EQ(linked.GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(tutorial.HasUnsavedEdits());
        EXPECT_FALSE(linked.HasUnsavedEdits());

        const String changedTutorials = Replaced(tutorials, R"("from":"view.canPung")", R"("expr":"view.turn > 2")");
        const String changedAmount = Replaced(amount, "hero.power", "hero.speed");
        EXPECT_EQ(Put(tutorial, "tutorials", changedTutorials), "changed");
        EXPECT_EQ(Put(linked, "items[0].amount", changedAmount), "changed");
        StepBack(tutorial);
        StepBack(linked);
        EXPECT_EQ(Read(tutorial, "tutorials"), tutorials);
        EXPECT_EQ(Read(linked, "items[0].amount"), amount);
        EXPECT_EQ(tutorial.Redo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(linked.Redo([](StringView) {}), EditResult::Applied);

        ASSERT_TRUE(tutorial.Save());
        ASSERT_TRUE(linked.Save());
        ASSERT_TRUE(_manager.ReloadConfig(kTutorialConfig));
        ASSERT_TRUE(_manager.ReloadConfig(kContextConfig));
        ConfigDocumentSession tutorialAgain(_manager, kTutorialConfig, _probes);
        ConfigDocumentSession linkedAgain(_manager, kContextConfig, _probes);
        EXPECT_EQ(Read(tutorialAgain, "tutorials"), changedTutorials);
        EXPECT_EQ(Read(linkedAgain, "items[0].amount"), changedAmount);
    }

    TEST_F(ConfigDocumentAccessTest, AnElementWithALinkedValueIsInsertedAndOneThatNamesNoLevelIsRefused) {
        ConfigDocumentSession tutorial(_manager, kTutorialConfig, _probes);

        EXPECT_EQ(Insert(tutorial, "tutorials", {}, {}, R"({"id":"second","steps":[{"id":"a","when":{"from":"view.canPung"}}]})"), "1/2");
        EXPECT_EQ(Insert(tutorial, "tutorials", {}, {}, R"({"id":"third"})"), "2/3");
        EXPECT_EQ(Get(tutorial, "tutorials[2].id"), "\"third\"");
        const String held = Read(tutorial, "tutorials");

        EXPECT_EQ(Insert(tutorial, "tutorials", {}, {}, R"({"id":"fourth","steps":[{"id":"a","when":{"from":"nobody.canPung"}}]})"), "invalid_params");

        EXPECT_EQ(Read(tutorial, "tutorials"), held);
        EXPECT_EQ(tutorial.GetHistory().GetStepCount(), 2u);
    }

    TEST_F(ConfigDocumentAccessTest, ADeclarationThatAValueNoLongerFitsIsRefusedAndTheStepsStayUsable) {
        ConfigDocumentSession tutorial(_manager, kTutorialConfig, _probes);
        ASSERT_EQ(Set(tutorial, "tutorials[0].steps[0].text", Text("t.new")), "ok");
        const String held = Read(tutorial, "");
        const String context = Read(tutorial, "context");

        EXPECT_EQ(Put(tutorial, "context", R"({"v":"TutorialTestView"})"), "invalid_params");
        EXPECT_EQ(Put(tutorial, "context", "{}"), "invalid_params");
        // The file spells `three` by name, though the object holds the constant it folded into
        EXPECT_EQ(Put(tutorial, "formulas", "{}"), "invalid_params");

        EXPECT_EQ(tutorial.GetHistory().GetStepCount(), 1u);
        EXPECT_TRUE(tutorial.HasUnsavedEdits());
        EXPECT_EQ(Read(tutorial, ""), held);
        StepBack(tutorial);
        EXPECT_EQ(Get(tutorial, "tutorials[0].steps[0].text"), "\"t.one\"");
        EXPECT_EQ(tutorial.Redo([](StringView) {}), EditResult::Applied);
        EXPECT_EQ(Put(tutorial, "context", context), "same");
        ASSERT_TRUE(tutorial.Save());
        ASSERT_TRUE(_manager.ReloadConfig(kTutorialConfig));
        ConfigDocumentSession again(_manager, kTutorialConfig, _probes);
        ASSERT_NE(again.GetDocument(), nullptr) << again.GetTextModeNote().c_str();
    }

    TEST_F(ConfigDocumentAccessTest, AFormulaThatAValueNamesIsNotDropped) {
        String text = Replaced(String(kTutorialText), "<formulas>", R"(<formulas><formula name="Claimed" expr="view.melds > 0"/>)");
        text = Replaced(text, R"(<done expr="view.discards > 0"/>)", R"(<done expr="Claimed"/>)");
        WriteFile(FileOf(kTutorialConfig), text);
        ASSERT_TRUE(_manager.ReloadConfig(kTutorialConfig));
        ConfigDocumentSession tutorial(_manager, kTutorialConfig, _probes);
        ASSERT_NE(tutorial.GetDocument(), nullptr) << tutorial.GetTextModeNote().c_str();

        EXPECT_EQ(Put(tutorial, "formulas", R"({"three":"3"})"), "invalid_params");
        EXPECT_EQ(tutorial.GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(tutorial.HasUnsavedEdits());
    }

    TEST_F(ConfigDocumentAccessTest, AValueOfAListElementRefusesADeclarationWhetherTheFileHasItYetOrNot) {
        ConfigDocumentSession linked(_manager, kContextConfig, _probes);
        ASSERT_NE(linked.GetDocument(), nullptr) << linked.GetTextModeNote().c_str();

        EXPECT_EQ(Put(linked, "context", R"({"v":"ProbeDocumentStats"})"), "invalid_params");
        EXPECT_EQ(Put(linked, "context", "{}"), "invalid_params");
        EXPECT_EQ(linked.GetHistory().GetStepCount(), 0u);
        EXPECT_FALSE(linked.HasUnsavedEdits());

        // An element that is not saved yet has no node of its own
        ASSERT_EQ(Remove(linked, "items", 0), "0/0");
        ASSERT_EQ(Insert(linked, "items", {}, {}, R"({"type":"ProbeDocumentReader","amount":{"from":"hero.speed"}})"), "0/1");

        EXPECT_EQ(Put(linked, "context", R"({"v":"ProbeDocumentStats"})"), "invalid_params");
        EXPECT_EQ(linked.GetHistory().GetStepCount(), 2u);
    }

    TEST_F(ConfigDocumentAccessTest, ALevelIsRenamedByAddingMovingAndRemoving) {
        ConfigDocumentSession tutorial(_manager, kTutorialConfig, _probes);
        const String first = Read(tutorial, "");
        String renamed = Read(tutorial, "tutorials");
        renamed = Replaced(renamed, "view.canPung", "v.canPung");
        renamed = Replaced(renamed, "view.melds", "v.melds");
        renamed = Replaced(renamed, "view.discards", "v.discards");

        EXPECT_EQ(Put(tutorial, "context", R"({"view":"TutorialTestView","v":"TutorialTestView"})"), "changed");
        EXPECT_EQ(Put(tutorial, "tutorials", renamed), "changed");
        EXPECT_EQ(Put(tutorial, "context", R"({"v":"TutorialTestView"})"), "changed") << "the file spells the old level until the save, which patches it";

        ASSERT_TRUE(tutorial.Save());
        StepBack(tutorial);
        StepBack(tutorial);
        StepBack(tutorial);
        EXPECT_EQ(Read(tutorial, ""), first);
        ASSERT_TRUE(_manager.ReloadConfig(kTutorialConfig));
        ConfigDocumentSession again(_manager, kTutorialConfig, _probes);
        EXPECT_EQ(Read(again, "context"), R"({"v":"TutorialTestView"})") << again.GetTextModeNote().c_str();
        EXPECT_EQ(Read(again, "tutorials"), renamed);
    }

    TEST_F(ConfigDocumentAccessTest, ATextConfigTakesNoPutAndNoListEdit) {
        ConfigDocumentSession text(_manager, kTextConfig);

        EXPECT_EQ(Put(text, "value", "\"two\""), "not_editable");
        EXPECT_EQ(Insert(text, "value"), "not_editable");
        EXPECT_EQ(Remove(text, "value", 0), "not_editable");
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
