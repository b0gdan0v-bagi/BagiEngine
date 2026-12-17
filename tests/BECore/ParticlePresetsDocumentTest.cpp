// The particle preset files as config documents (ParticleEditor/ParticlePresetsFile): the mirror, the element name the library reads, the check and the library following a save.

#include <BECore/ConfigDocumentClient.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ShippedConfig.h>
#include <Widgets/ParticleEditor/ParticleEditorModel.h>
#include <Widgets/ParticleEditor/ParticlePresets.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kFile = "ParticlePresets.xml";
        constexpr StringView kDocument = "config:ParticlePresets";

        String Written(const ParticleEffect& effect) {
            XmlSerializer serializer;
            if (serializer.BeginObject("effect")) {
                effect.Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

    }  // namespace

    /// The shipped engine preset file copied into the temporary content root, and a Particle Editor model over the same file system
    class ParticlePresetsDocumentTest : public ConfigDocumentClientTest {
    protected:
        void SetUp() override {
            ConfigDocumentClientTest::SetUp();
            _shipped = ReadShippedConfig(kFile);
            WriteConfig(kFile, _shipped);
            Start();
            _particles = New<ParticleEditorModel>();
            _particles->SetFileSystem(_fileSystem);
            _particles->Initialize();
            ASSERT_NO_FATAL_FAILURE(Open(kFile));
        }

        void TearDown() override {
            _particles.Reset();
            ConfigDocumentClientTest::TearDown();
        }

        String _shipped;
        IntrusivePtr<ParticleEditorModel> _particles;
    };

    TEST_F(ParticlePresetsDocumentTest, TheShippedFileOpensAsTheMirrorAndHoldsThePresetsTheLibraryReads) {
        ParticlePresets library(_fileSystem);
        library.Reload();
        ASSERT_EQ(library.List().size(), 4u);

        EXPECT_EQ(Get(kDocument, "presets[0].name"), "\"Confetti\"");
        EXPECT_EQ(Get(kDocument, "presets[1].effect.speedMin"), "20.0") << "a number";
        const ControlReply snapshot = Call("doc_snapshot", R"({"document":"config:ParticlePresets","path":"presets"})");
        ASSERT_TRUE(snapshot.IsOk()) << snapshot.ErrorMessage().c_str();
        for (const ParticlePresetListing& listing : library.List()) {
            EXPECT_NE(RawOf(snapshot.Result(), "value").find(Format("\"name\":\"{}\"", listing.name)), String::npos) << listing.name.data();
        }
        ASSERT_TRUE(Save(kDocument).IsOk());
        EXPECT_EQ(ReadFile(File(kFile)), _shipped);
    }

    TEST_F(ParticlePresetsDocumentTest, ALeafSetChangesThatEffectAndTheLibraryReadsTheOthersAsTheyWere) {
        ParticlePresets before(_fileSystem);
        before.Reload();

        ASSERT_TRUE(Set(kDocument, "presets[1].effect.speedMax", "90").IsOk());
        ASSERT_TRUE(Save(kDocument).IsOk());

        ParticlePresets after(_fileSystem);
        after.Reload();
        ASSERT_EQ(after.List().size(), before.List().size());
        EXPECT_FLOAT_EQ(Require(after.Find("Fire")).speedMax, 90.0f);
        ParticleEffect expected = Require(before.Find("Fire"));
        expected.speedMax = 90.0f;
        EXPECT_EQ(Written(Require(after.Find("Fire"))), Written(expected));
        for (const StringView name : {"Confetti", "Smoke", "Sparks"}) {
            EXPECT_EQ(Written(Require(after.Find(name))), Written(Require(before.Find(name)))) << name.data();
        }
    }

    TEST_F(ParticlePresetsDocumentTest, AnInsertedPresetIsAPresetElementAndTheLibraryFindsItAfterTheSave) {
        EXPECT_EQ(_particles->GetPresets().Find("Spark Burst"), nullptr);

        const ControlReply added = Call("doc_list_insert", R"({"document":"config:ParticlePresets","path":"presets","value":{"name":"Spark Burst","effect":{"seed":77}}})");
        ASSERT_TRUE(added.IsOk()) << added.ErrorMessage().c_str();
        EXPECT_EQ(_particles->GetPresets().Find("Spark Burst"), nullptr) << "an edit in memory is no change of the file";
        ASSERT_TRUE(Save(kDocument).IsOk());

        const String saved = ReadFile(File(kFile));
        EXPECT_NE(saved.find("<preset name=\"Spark Burst\""), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("<item"), String::npos) << saved.c_str();
        const ParticleEffect& found = Require(_particles->GetPresets().Find("Spark Burst"));
        EXPECT_EQ(found.seed, 77u);

        ParticlePresets library(_fileSystem);
        library.Reload();
        EXPECT_EQ(Written(Require(library.Find("Spark Burst"))), Written(found));
    }

    TEST_F(ParticlePresetsDocumentTest, APutOfTheListAndASetOfALeafAreOneUndoStepEach) {
        ASSERT_TRUE(Set(kDocument, "presets[1].effect.speedMax", "90").IsOk());
        const ControlReply put = Call("doc_put", R"({"document":"config:ParticlePresets","path":"presets","value":[{"name":"One","effect":{"seed":5}},{"name":"Two"}]})");
        ASSERT_TRUE(put.IsOk()) << put.ErrorCode().c_str() << ": " << put.ErrorMessage().c_str();
        EXPECT_EQ(Get(kDocument, "presets[0].name"), "\"One\"");
        EXPECT_EQ(Get(kDocument, "presets[0].effect.seed"), "5");
        EXPECT_EQ(Get(kDocument, "presets[1].name"), "\"Two\"");

        ASSERT_TRUE(Call("undo", R"({"document":"config:ParticlePresets"})").IsOk());
        EXPECT_EQ(Get(kDocument, "presets[0].name"), "\"Confetti\"") << "the whole list is back";
        EXPECT_EQ(Get(kDocument, "presets[1].effect.speedMax"), "90.0") << "the leaf before it stays";
        ASSERT_TRUE(Call("undo", R"({"document":"config:ParticlePresets"})").IsOk());
        EXPECT_EQ(Get(kDocument, "presets[1].effect.speedMax"), "60.0");
    }

    TEST_F(ParticlePresetsDocumentTest, ANameTheLibraryCannotSaveIsRefusedAtTheSaveAndTheFileIsUntouched) {
        ASSERT_TRUE(Set(kDocument, "presets[0].name", R"("a/b")").IsOk());

        const ControlReply refused = Save(kDocument);

        EXPECT_EQ(refused.ErrorCode(), "save_failed");
        EXPECT_NE(refused.ErrorMessage().find("presets[0].name"), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(File(kFile)), _shipped);

        ASSERT_TRUE(Set(kDocument, "presets[0].name", R"("Fire")").IsOk());
        const ControlReply repeated = Save(kDocument);
        EXPECT_EQ(repeated.ErrorCode(), "save_failed");
        EXPECT_NE(repeated.ErrorMessage().find("repeats"), String::npos) << repeated.ErrorMessage().c_str();
    }

}  // namespace BECore::Tests
