// A bindings document opened by the editor's `doc_*` methods (BECore/Bindings, "The format"): found by its root element, saved only when it links.

#include <BECore/Bindings/BindingData.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/ConfigDocumentClient.h>
#include <BECore/Cook/ContentCooker.h>
#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/Printers.h>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>

namespace BECore::Tests {

    namespace {

        // Neither file's name is the document's: a bindings document has any stem, and the root element is what finds it
        constexpr StringView kDemoStem = "DemoRules";
        constexpr StringView kSampleStem = "SampleRules";
        constexpr StringView kDemoFile = "DemoRules.xml";
        constexpr StringView kSampleFile = "SampleRules.xml";
        constexpr StringView kDemo = "config:DemoRules";
        constexpr StringView kSample = "config:SampleRules";

        String ReadShippedFile(StringView relative) {
            const Path file = Path(__FILE__).Parent().Parent().Parent() / relative;
            auto text = ReadTextFile(file);
            return text ? std::move(*text) : String();
        }

        /// What the runtime does with the text: the read and the link of `ReadBindings`
        std::expected<IntrusivePtr<const LinkedBindings>, Vector<String>> Link(StringView xml) {
            XmlDeserializer reader;
            EXPECT_TRUE(reader.LoadFromString(xml));
            return ReadBindings(reader, "saved.xml");
        }

        constexpr StringView kNewRule =
            R"({"document":"config:DemoRules","path":"bindings","value":{"id":"flip","on":"ActionEvent","when":"event.action == 'Flip'","call":"ui.SetVar","args":"'demoFlip', 'true'"}})";

    }  // namespace

    /// The demo's and the sample's bindings documents, copied from the source tree under other names into the temporary content root
    class BindingsDocumentEditTest : public ConfigDocumentClientTest {
    protected:
        void SetUp() override {
            ConfigDocumentClientTest::SetUp();
            _demo = ReadShippedFile("tools/demo/config/DemoBindings.xml");
            // `ProjectGame`, the type of its context, is the player's and no reflected type of this program: the copy names `BindingUi`, the one thing that differs
            _sample = ReadShippedFile("tools/player/projects/sample/config/SampleBindings.xml");
            constexpr StringView kPlayerType = "ProjectGame";
            const size_t at = _sample.find(kPlayerType.data(), 0, kPlayerType.size());
            ASSERT_NE(at, String::npos);
            _sample.replace(at, kPlayerType.size(), "BindingUi");
            ASSERT_FALSE(_demo.empty());
            ASSERT_FALSE(_sample.empty());
            WriteConfig(kDemoFile, _demo);
            WriteConfig(kSampleFile, _sample);
            Start();
            ASSERT_NO_FATAL_FAILURE(Open(kDemoFile));
        }

        ControlReply Put(StringView document, StringView path, StringView value) {
            return Call("doc_put", Format(R"({{"document":"{}","path":"{}","value":{}}})", document, path, value));
        }

        String _demo;
        String _sample;
    };

    TEST_F(BindingsDocumentEditTest, TheDemoDocumentOpensByItsRootElementWhateverItsStemAndSavesUnchanged) {
        ASSERT_TRUE(Link(_demo).has_value()) << "the copy is a document that links in this program";

        const ControlReply snapshot = Call("doc_snapshot", Format(R"({{"document":"{}"}})", kDemo));
        ASSERT_TRUE(snapshot.IsOk()) << snapshot.ErrorMessage().c_str();
        const String value = RawOf(snapshot.Result(), "value");
        EXPECT_NE(value.find("\"machines\""), String::npos) << value.c_str();
        EXPECT_NE(value.find("\"tweens\""), String::npos) << value.c_str();
        EXPECT_NE(value.find("\"bindings\""), String::npos) << value.c_str();
        EXPECT_EQ(Get(kDemo, "machines[0].states[0].transitions[0].to"), "\"stopped\"");

        ASSERT_TRUE(Save(kDemo).IsOk());
        EXPECT_EQ(ReadFile(File(kDemoFile)), _demo);
    }

    TEST_F(BindingsDocumentEditTest, TheSampleDocumentOpensToo) {
        ASSERT_NO_FATAL_FAILURE(Open(kSampleFile));
        EXPECT_EQ(Get(kSample, "bindings[0].id"), "\"play\"");
        EXPECT_EQ(Get(kSample, "bindings[1].call"), "\"app.ShowScene\"");
        ASSERT_TRUE(Save(kSample).IsOk());
        EXPECT_EQ(ReadFile(File(kSampleFile)), _sample);
    }

    TEST_F(BindingsDocumentEditTest, ARuleInsertedIntoAListTheFileLacksIsABindingElementThatLinks) {
        const ControlReply added = Call("doc_list_insert", kNewRule);
        ASSERT_TRUE(added.IsOk()) << added.ErrorCode().c_str() << ": " << added.ErrorMessage().c_str();
        ASSERT_TRUE(Save(kDemo).IsOk());

        const String saved = ReadFile(File(kDemoFile));
        EXPECT_NE(saved.find("<binding "), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("<item"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- The game side"), String::npos) << "the comments stay";
        const auto linked = Link(saved);
        ASSERT_TRUE(linked.has_value()) << (linked.has_value() ? "" : linked.error().front().c_str());
        // The demo's file may hold rules of its own: the insert adds one to them
        size_t shipped = 0;
        for (size_t at = _demo.find("<binding "); at != String::npos; at = _demo.find("<binding ", at + 1)) {
            ++shipped;
        }
        EXPECT_EQ((*linked)->bindings.size(), shipped + 1);
    }

    TEST_F(BindingsDocumentEditTest, ATransitionToAStateThatDoesNotExistIsRefusedAtTheSaveAndInContentValidate) {
        ASSERT_TRUE(Set(kDemo, "machines[0].states[0].transitions[0].to", R"("nowhere")").IsOk());

        const ControlReply refused = Save(kDemo);

        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("nowhere"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(File(kDemoFile)), _demo);

        const ControlReply checked = Call("content_validate", Format(R"({{"document":"{}"}})", kDemo));
        ASSERT_TRUE(checked.IsOk()) << checked.ErrorMessage().c_str();
        EXPECT_NE(RawOf(checked.Result(), "findings").find("nowhere"), String::npos) << RawOf(checked.Result(), "findings").c_str();

        ASSERT_TRUE(Call("undo", Format(R"({{"document":"{}"}})", kDemo)).IsOk());
        EXPECT_TRUE(Save(kDemo).IsOk()) << "back at the file as it was";
    }

    TEST_F(BindingsDocumentEditTest, ARuleThatCallsAMethodNobodyHasIsRefusedAtTheSave) {
        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:DemoRules","path":"bindings","value":{"on":"ActionEvent","call":"ui.NoSuchMethod"}})").IsOk());
        const ControlReply refused = Save(kDemo);
        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("NoSuchMethod"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(File(kDemoFile)), _demo);
    }

    TEST_F(BindingsDocumentEditTest, TheContextIsAnObjectOfLevelToTypeThatAPutReplacesInItsOrderAndAnUndoTakesBack) {
        EXPECT_EQ(Get(kDemo, "context"), R"({"ui":"BindingUi","flash":"AnimationPlayerComponent"})");
        EXPECT_NE(RawOf(Call("doc_snapshot", Format(R"({{"document":"{}"}})", kDemo)).Result(), "value").find(R"("context":{"ui":"BindingUi","flash":"AnimationPlayerComponent"})"), String::npos);
        EXPECT_EQ(Get(kDemo, "context.ui"), "not_found") << "a level is no leaf of its own";

        constexpr StringView kWider = R"({"ui":"BindingUi","flash":"AnimationPlayerComponent","again":"AnimationPlayerComponent"})";
        const ControlReply put = Put(kDemo, "context", kWider);
        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        EXPECT_EQ(Get(kDemo, "context"), String(kWider));
        EXPECT_EQ(RawOf(Put(kDemo, "context", kWider).Result(), "changed"), "false");
        ASSERT_TRUE(Save(kDemo).IsOk());

        const String saved = ReadFile(File(kDemoFile));
        EXPECT_NE(saved.find(R"(<level name="again" type="AnimationPlayerComponent")"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("<!-- The game side"), String::npos) << "the comments stay";
        const auto linked = Link(saved);
        ASSERT_TRUE(linked.has_value()) << (linked.has_value() ? "" : linked.error().front().c_str());
        EXPECT_EQ((*linked)->levels.Size(), 3u);

        ASSERT_TRUE(Call("undo", Format(R"({{"document":"{}"}})", kDemo)).IsOk());
        EXPECT_EQ(Get(kDemo, "context"), R"({"ui":"BindingUi","flash":"AnimationPlayerComponent"})");
    }

    TEST_F(BindingsDocumentEditTest, TheFormulasAreCheckedAgainstTheContextTheDocumentHoldsThroughAPutAnUndoAndARedo) {
        EXPECT_EQ(Get(kDemo, "formulas"), "{}");
        ASSERT_TRUE(Put(kDemo, "context", R"({"ui":"BindingUi","flash":"AnimationPlayerComponent","again":"AnimationPlayerComponent"})").IsOk());
        // Neither is saved: the level the formulas read is in the document alone
        constexpr StringView kFormulas = R"({"doubled":"again.speed * 2","fast":"doubled > 2"})";
        const ControlReply put = Put(kDemo, "formulas", kFormulas);
        ASSERT_TRUE(put.IsOk()) << put.ErrorMessage().c_str();
        ASSERT_TRUE(Call("undo", Format(R"({{"document":"{}"}})", kDemo)).IsOk());
        EXPECT_EQ(Get(kDemo, "formulas"), "{}");
        ASSERT_TRUE(Call("redo", Format(R"({{"document":"{}"}})", kDemo)).IsOk());
        EXPECT_EQ(Get(kDemo, "formulas"), String(kFormulas));

        const ControlReply refused = Put(kDemo, "context", R"({"ui":"BindingUi","flash":"AnimationPlayerComponent"})");
        EXPECT_EQ(refused.ErrorCode(), "invalid_params");
        EXPECT_NE(refused.ErrorMessage().find("doubled"), String::npos) << "the formulas read the level: " << refused.ErrorMessage().c_str();

        ASSERT_TRUE(Save(kDemo).IsOk());
        const String saved = ReadFile(File(kDemoFile));
        EXPECT_NE(saved.find(R"(<formula name="doubled" expr="again.speed * 2")"), String::npos) << saved.c_str();
        const auto linked = Link(saved);
        EXPECT_TRUE(linked.has_value()) << (linked.has_value() ? "" : linked.error().front().c_str());

        const ControlReply cleared = Put(kDemo, "formulas", "{}");
        ASSERT_TRUE(cleared.IsOk()) << cleared.ErrorMessage().c_str();
        ASSERT_TRUE(Save(kDemo).IsOk());
        EXPECT_EQ(ReadFile(File(kDemoFile)).find("<formula"), String::npos) << ReadFile(File(kDemoFile)).c_str();
    }

    TEST_F(BindingsDocumentEditTest, AContextOrAFormulaThatBreaksTheRulesIsRefusedAndTheFileIsUntouched) {
        const auto refusal = [this](StringView path, StringView value) {
            const ControlReply reply = Put(kDemo, path, value);
            EXPECT_EQ(reply.ErrorCode(), "invalid_params") << String(value).c_str();
            return reply.ErrorMessage();
        };
        EXPECT_NE(refusal("context", R"({"ui":"NoSuchType"})").find("NoSuchType"), String::npos);
        refusal("context", R"(["BindingUi"])");
        refusal("context", R"({"ui":1})");
        refusal("formulas", R"({"two words":"1 + 1"})");
        EXPECT_NE(refusal("formulas", R"({"f":"nobody.speed"})").find("nobody"), String::npos);
        ASSERT_TRUE(Put(kDemo, "formulas", R"({"two":"1 + 1"})").IsOk());
        EXPECT_NE(refusal("context", "{}").find("context"), String::npos) << "formulas are not read without a context";
        ASSERT_TRUE(Call("undo", Format(R"({{"document":"{}"}})", kDemo)).IsOk());

        // What only the link knows is the save's to refuse: a rule calls a level that went
        ASSERT_TRUE(Put(kDemo, "context", R"({"ui":"BindingUi"})").IsOk());
        const ControlReply refused = Save(kDemo);
        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("flash"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(File(kDemoFile)), _demo);
    }

    TEST_F(BindingsDocumentEditTest, ASaveOfAnEditedRuleKeepsTheContextAsWritten) {
        ASSERT_TRUE(Set(kDemo, "machines[0].states[0].transitions[0].when", R"("true")").IsOk());
        ASSERT_TRUE(Save(kDemo).IsOk());
        const String saved = ReadFile(File(kDemoFile));
        EXPECT_NE(saved.find("<context ui=\"BindingUi\""), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("when=\"true\""), String::npos) << "a field is written whole, so `machines` takes the layout of the writer";
    }

    TEST(BindingsDocumentRegistryTest, ACookedBindingsDocumentOfAGameOpensAndIsCheckedByItsType) {
        ContentCookRegistry cookers;
        const CookableConfig<BindingsDocument> gamesOwn{"GameRules", false, cookers};
        XmlDocument document;
        ASSERT_TRUE(document.LoadFromString("<Bindings><context ui=\"BindingUi\"/></Bindings>"));

        auto opened = ReflectedConfigDocument::Open("GameRules", document.GetRoot().GetPugiNode(), cookers);
        EXPECT_TRUE(opened.has_value()) << (opened.has_value() ? "" : opened.error().c_str());
        EXPECT_NE(EditableConfigRegistry::GetInstance().FindCheck(BindingsDocument::GetStaticTypeName()), nullptr) << "the check is of the type, so the registration of the game finds it too";
    }

}  // namespace BECore::Tests
