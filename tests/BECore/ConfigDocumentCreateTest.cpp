// `doc_open {create}` for the files of the Config Editor's source: a bindings document and a config of a type this program knows.

#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/ConfigDocumentClient.h>
#include <BECore/Reflection/XmlDeserializer.h>

namespace BECore::Tests {

    class ConfigDocumentCreateTest : public ConfigDocumentClientTest {
    protected:
        void SetUp() override {
            ConfigDocumentClientTest::SetUp();
            // A content root without the folder mounts no `config`
            MakeDirectory(_base / "config");
        }

        ControlReply Create(StringView path, StringView kind) {
            return Call("doc_open", Format(R"({{"path":"{}","create":"{}"}})", path, kind));
        }
    };

    TEST_F(ConfigDocumentCreateTest, ANewBindingsDocumentTakesARuleSavesLinksAndChecksClean) {
        Start();
        const ControlReply made = Create("config/NewRules.xml", "bindings");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();

        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:NewRules","path":"bindings","value":{"on":"ActionEvent","call":"ui.Act","args":"'Ping', ''"}})").IsOk());
        const ControlReply saved = Save("config:NewRules");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();

        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(ReadFile(File("NewRules.xml"))));
        const auto linked = ReadBindings(reader, "NewRules");
        ASSERT_TRUE(linked.has_value()) << linked.error().front().c_str();
        EXPECT_EQ((*linked)->bindings.size(), 1u);

        const ControlReply checked = Call("content_validate", R"({"document":"config:NewRules"})");
        ASSERT_TRUE(checked.IsOk()) << checked.ErrorMessage().c_str();
        // Warnings say what this content root lacks to check against
        EXPECT_EQ(RawOf(checked.Result(), "findings").find(R"("severity":"Error")"), String::npos) << RawOf(checked.Result(), "findings").c_str();
    }

    TEST_F(ConfigDocumentCreateTest, AConfigOfAKnownTypeIsMadeAtItsDefaultsAndKeepsWhatIsWritten) {
        Start();
        const ControlReply made = Create("config/AppParticlePresets.xml", "config");
        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_EQ(Get("config:AppParticlePresets", "presets[0].name"), "not_found");

        ASSERT_TRUE(Call("doc_list_insert", R"({"document":"config:AppParticlePresets","path":"presets","value":{"name":"Smoke"}})").IsOk());
        ASSERT_TRUE(Save("config:AppParticlePresets").IsOk());
        // The element of the list is spelled as the file's own reader takes it
        EXPECT_NE(ReadFile(File("AppParticlePresets.xml")).find("<preset name=\"Smoke\""), String::npos) << ReadFile(File("AppParticlePresets.xml")).c_str();
    }

    TEST_F(ConfigDocumentCreateTest, ARefusedCreateWritesNothing) {
        WriteConfig("Held.xml", "<Bindings/>\n");
        // A node file holds its name too: every config is found by file name
        WriteConfig("nodes/Hud.xml", "<node name=\"Hud\"/>\n");
        Start();

        EXPECT_EQ(Create("config/Held.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("config/Hud.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("config/Unknown.xml", "config").ErrorCode(), ControlErrors::kInvalidParams) << "no type claims the name";
        EXPECT_EQ(Create("config/AppParticlePresets.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams) << "the name is another type's";
        EXPECT_EQ(Create("config/sub/Rules.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("assets/Rules.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);
        EXPECT_EQ(Create("config/../Rules.xml", "bindings").ErrorCode(), ControlErrors::kInvalidParams);

        EXPECT_EQ(ReadFile(File("Held.xml")), "<Bindings/>\n");
        for (const StringView name : {"Hud.xml", "Unknown.xml", "AppParticlePresets.xml", "sub/Rules.xml", "Rules.xml"}) {
            EXPECT_FALSE(IsFile(File(name))) << String(name).c_str();
        }
    }

}  // namespace BECore::Tests
