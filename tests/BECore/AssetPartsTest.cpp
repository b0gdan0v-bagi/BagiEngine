#include <BECore/AssetPartsTest.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Resource/AssetParts.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/LogRecorder.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestFiles.h>
#include <Generated/AssetPartsTest.gen.hpp>
#include <TaskSystem/Task.h>
#include <TaskSystem/TaskManager.h>
#include <chrono>

namespace BECore::Tests {

    using namespace AssetPartsTestTypes;

    namespace {

        constexpr const char* kMountPoint = "BagiAssetPartsTest";
        /// The folder of the layer a case mounts above the fixture's one
        constexpr const char* kUpperLayer = "upper";
        constexpr int32_t kSimValue = 1;
        constexpr int32_t kVisualValue = 2;
        constexpr int32_t kEditorValue = 3;
        constexpr int32_t kSplitValue = 9;
        constexpr int32_t kUpperValue = 7;
        constexpr int32_t kUpperSplitValue = 8;
        constexpr auto kOlder = std::chrono::hours(1);

        constexpr const char* kWholeXml = R"(<asset>
            <sim><PartSimProbe value="1"/></sim>
            <visual><PartVisualDerived value="2"/><PartVisualProbe value="2"/></visual>
            <editor><PartEditorProbe value="3"/></editor>
        </asset>)";

        constexpr const char* kSplitSimXml = R"(<sim><PartSimProbe value="9"/></sim>)";

        String WholeSimXml(int32_t value) {
            return Format(R"(<asset><sim><PartSimProbe value="{}"/></sim></asset>)", value);
        }

        String SplitSimXml(int32_t value) {
            return Format(R"(<sim><PartSimProbe value="{}"/></sim>)", value);
        }

        Task<Optional<PartSimProbe>> LoadSimAsync(String path) {
            auto loaded = co_await CoreManager::GetResourceManager().LoadSerializedPartAsync<PartSimProbe>(path, AssetPurpose::Sim);
            co_return loaded ? *loaded : Optional<PartSimProbe>{};
        }

    }  // namespace

    /// Needs FileSystem, ResourceManager and TaskManager. A temp directory is mounted as a virtual path for the files.
    class AssetPartsTest : public MountedFolderTest {
    protected:
        AssetPartsTest() : MountedFolderTest(kMountPoint) {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            PartVisualDerived::constructed = 0;
        }

        void WriteFile(const char* fileName, StringView text) const {
            Tests::WriteFile(_dir / fileName, text);
        }

        void Age(const char* fileName, std::chrono::hours age) const {
            SetWriteTime(_dir / fileName, -age);
        }

        bool FileExists(const char* fileName) const {
            return PathExists(_dir / fileName);
        }

        /// The fixture's folder stays the lower layer; its TearDown unmounts both
        void MountUpperLayer() const {
            MakeDirectory(_dir / kUpperLayer);
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMountPoint), _dir / kUpperLayer));
        }

        int32_t SimValue() const {
            return Require(Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim)).value;
        }

        /// The serialized form of an object, to compare what two loads produced
        template <typename T>
        static String Serialized(const Optional<T>& object) {
            XmlSerializer serializer;
            if (object) {
                serializer.BeginObject(ReflectionTraits<T>::name);
                object->Serialize(serializer);
                serializer.EndObject();
            }
            return serializer.SaveToString();
        }

        template <typename T>
        Optional<T> Load(const char* fileName, AssetPurpose part) const {
            return CoreManager::GetResourceManager().LoadSerializedPart<T>(VirtualPath(fileName), part);
        }
    };

    TEST_F(AssetPartsTest, ThePartNamesAndTheSplitPath) {
        EXPECT_EQ(PartName(AssetPurpose::Sim), "sim");
        EXPECT_EQ(PartName(AssetPurpose::Visual), "visual");
        EXPECT_EQ(PartName(AssetPurpose::Editor), "editor");
        EXPECT_TRUE(PartName(AssetPurpose::Common).empty());

        EXPECT_EQ(SplitPartPath("gems/gem.asset.xml", AssetPurpose::Sim), "gems/gem.sim.xml");
        EXPECT_EQ(SplitPartPath("gem.asset.xml", AssetPurpose::Visual), "gem.visual.xml");
        EXPECT_EQ(SplitPartPath("gem.asset.xml", AssetPurpose::Editor), "gem.editor.xml");
        EXPECT_TRUE(SplitPartPath("gem.xml", AssetPurpose::Sim).empty());
        EXPECT_TRUE(SplitPartPath("gem.asset.bin", AssetPurpose::Sim).empty());
        EXPECT_TRUE(SplitPartPath("gem.asset.xml", AssetPurpose::Common).empty());
        EXPECT_TRUE(SplitPartPath(".asset.xml.bak", AssetPurpose::Sim).empty());
    }

    TEST_F(AssetPartsTest, EachPartGivesOnlyItsOwnObjectAndNothingOfTheOthersIsCreated) {
        WriteFile("gem.asset.xml", kWholeXml);

        const auto sim = Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim);
        ASSERT_TRUE(sim.has_value());
        EXPECT_EQ(sim->value, kSimValue);
        EXPECT_EQ(PartVisualDerived::constructed, 0);

        const auto visual = Load<PartVisualProbe>("gem.asset.xml", AssetPurpose::Visual);
        ASSERT_TRUE(visual.has_value());
        EXPECT_EQ(visual->value, kVisualValue);
        const auto editor = Load<PartEditorProbe>("gem.asset.xml", AssetPurpose::Editor);
        ASSERT_TRUE(editor.has_value());
        EXPECT_EQ(editor->value, kEditorValue);
    }

    TEST_F(AssetPartsTest, AnAbsentPartObjectOrFileGivesEmpty) {
        WriteFile("gem.asset.xml", R"(<asset><sim><PartSimProbe value="1"/></sim></asset>)");

        EXPECT_FALSE(Load<PartEditorProbe>("gem.asset.xml", AssetPurpose::Editor).has_value());
        EXPECT_FALSE(Load<PartCommonProbe>("gem.asset.xml", AssetPurpose::Sim).has_value());
        EXPECT_FALSE(Load<PartSimProbe>("missing.asset.xml", AssetPurpose::Sim).has_value());
        EXPECT_FALSE(Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Common).has_value());
    }

    TEST_F(AssetPartsTest, AVisualTypeInTheSimPartIsRefusedAtItsPathAndNothingOfItIsCreatedOrFilled) {
        WriteFile("gem.asset.xml", R"(<asset><sim><PartSimHolder>
            <simPart value="1"/>
            <visualPart value="5"/>
            <elements><element type="PartVisualDerived" value="6"/></elements>
        </PartSimHolder></sim></asset>)");

        auto opened = OpenAssetPart(VirtualPath("gem.asset.xml"), AssetPurpose::Sim);
        ASSERT_TRUE(opened.has_value());
        ASSERT_TRUE(*opened);
        EXPECT_EQ((*opened)->GetPurposeFilter(), AssetPurpose::Sim);
        ASSERT_TRUE((*opened)->BeginObject("PartSimHolder"));
        PartSimHolder holder;
        holder.Deserialize(**opened);
        (*opened)->EndObject();

        EXPECT_EQ(holder.simPart.value, kSimValue);
        EXPECT_EQ(holder.visualPart.value, 0);
        EXPECT_TRUE(holder.elements.empty());
        EXPECT_EQ(PartVisualDerived::constructed, 0);
        ASSERT_EQ((*opened)->GetErrors().size(), 2u);
        // The reader of a whole file stands inside the part element, so the path starts with the part
        EXPECT_EQ((*opened)->GetErrors()[0].path, "sim.PartSimHolder.visualPart");

        const auto loaded = Load<PartSimHolder>("gem.asset.xml", AssetPurpose::Sim);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(loaded->visualPart.value, 0);
    }

    TEST_F(AssetPartsTest, AVisualObjectNamedInTheSimPartStaysDefault) {
        WriteFile("gem.asset.xml", R"(<asset><sim><PartVisualProbe value="5"/></sim></asset>)");

        const auto loaded = Load<PartVisualProbe>("gem.asset.xml", AssetPurpose::Sim);
        ASSERT_TRUE(loaded.has_value());
        EXPECT_EQ(loaded->value, 0);
    }

    TEST_F(AssetPartsTest, ANewerSplitFileOfThePartWins) {
        WriteFile("gem.asset.xml", kWholeXml);
        Age("gem.asset.xml", kOlder);
        WriteFile("gem.sim.xml", kSplitSimXml);

        const auto sim = Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim);
        ASSERT_TRUE(sim.has_value());
        EXPECT_EQ(sim->value, kSplitValue);
        // The other parts have no split file: they come from the whole file
        const auto visual = Load<PartVisualProbe>("gem.asset.xml", AssetPurpose::Visual);
        ASSERT_TRUE(visual.has_value());
        EXPECT_EQ(visual->value, kVisualValue);
    }

    TEST_F(AssetPartsTest, AnOlderSplitFileIsIgnored) {
        WriteFile("gem.sim.xml", kSplitSimXml);
        Age("gem.sim.xml", kOlder);
        WriteFile("gem.asset.xml", kWholeXml);

        const auto sim = Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim);
        ASSERT_TRUE(sim.has_value());
        EXPECT_EQ(sim->value, kSimValue);
    }

    TEST_F(AssetPartsTest, ASplitFileServesWhenTheWholeFileIsMissing) {
        WriteFile("gem.sim.xml", kSplitSimXml);

        const auto sim = Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim);
        ASSERT_TRUE(sim.has_value());
        EXPECT_EQ(sim->value, kSplitValue);
    }

    TEST_F(AssetPartsTest, ASplitAsOldAsTheWholeFileIsStale) {
        WriteFile("gem.asset.xml", kWholeXml);
        WriteFile("gem.sim.xml", kSplitSimXml);
        CopyWriteTime(_dir / "gem.asset.xml", _dir / "gem.sim.xml");
        ASSERT_EQ(Require(GetFileInfo(_dir / "gem.sim.xml")).modifyTimeNs, Require(GetFileInfo(_dir / "gem.asset.xml")).modifyTimeNs);

        EXPECT_EQ(SimValue(), kSimValue);
    }

    TEST_F(AssetPartsTest, AnOverrideOfTheWholeFileBeatsANewerSplitOfALowerLayer) {
        ASSERT_NO_FATAL_FAILURE(MountUpperLayer());
        WriteFile("gem.asset.xml", kWholeXml);
        Age("gem.asset.xml", 2 * kOlder);
        WriteFile("upper/gem.asset.xml", WholeSimXml(kUpperValue));
        Age("upper/gem.asset.xml", kOlder);
        WriteFile("gem.sim.xml", kSplitSimXml);

        EXPECT_EQ(SimValue(), kUpperValue);
    }

    TEST_F(AssetPartsTest, TheFreshSplitBesideTheWinningWholeFileServes) {
        ASSERT_NO_FATAL_FAILURE(MountUpperLayer());
        WriteFile("gem.asset.xml", kWholeXml);
        Age("gem.asset.xml", kOlder);
        WriteFile("gem.sim.xml", kSplitSimXml);
        WriteFile("upper/gem.asset.xml", WholeSimXml(kUpperValue));
        Age("upper/gem.asset.xml", kOlder);
        WriteFile("upper/gem.sim.xml", SplitSimXml(kUpperSplitValue));

        EXPECT_EQ(SimValue(), kUpperSplitValue);
    }

    TEST_F(AssetPartsTest, ASplitAloneInAHigherLayerDoesNotBeatALowerWholeFile) {
        ASSERT_NO_FATAL_FAILURE(MountUpperLayer());
        WriteFile("gem.asset.xml", kWholeXml);
        Age("gem.asset.xml", kOlder);
        WriteFile("gem.sim.xml", kSplitSimXml);
        WriteFile("upper/gem.sim.xml", SplitSimXml(kUpperSplitValue));

        EXPECT_EQ(SimValue(), kSplitValue);
    }

    TEST_F(AssetPartsTest, WithNoWholeFileTheSplitOfTheTopLayerServes) {
        ASSERT_NO_FATAL_FAILURE(MountUpperLayer());
        WriteFile("gem.sim.xml", kSplitSimXml);
        WriteFile("upper/gem.sim.xml", SplitSimXml(kUpperSplitValue));

        EXPECT_EQ(SimValue(), kUpperSplitValue);
    }

    TEST_F(AssetPartsTest, ABinaryWholeFileIsReadByPartName) {
        BinarySerializer serializer;
        const auto writePart = [&serializer](StringView part, StringView object, int32_t value) {
            ASSERT_TRUE(serializer.BeginObject(part));
            ASSERT_TRUE(serializer.BeginObject(object));
            serializer.WriteAttribute("value", value);
            serializer.EndObject();
            serializer.EndObject();
        };
        ASSERT_NO_FATAL_FAILURE(writePart("sim", "PartSimProbe", kSimValue));
        ASSERT_NO_FATAL_FAILURE(writePart("visual", "PartVisualProbe", kVisualValue));
        ASSERT_TRUE(serializer.SaveToFile(_dir / "gem.asset.bin"));

        const auto sim = Load<PartSimProbe>("gem.asset.bin", AssetPurpose::Sim);
        ASSERT_TRUE(sim.has_value());
        EXPECT_EQ(sim->value, kSimValue);
        const auto visual = Load<PartVisualProbe>("gem.asset.bin", AssetPurpose::Visual);
        ASSERT_TRUE(visual.has_value());
        EXPECT_EQ(visual->value, kVisualValue);
        EXPECT_FALSE(Load<PartEditorProbe>("gem.asset.bin", AssetPurpose::Editor).has_value());
    }

    TEST_F(AssetPartsTest, TheAsyncCallsReadThePathAsItWasAtTheCall) {
        WriteFile("gem.asset.xml", kWholeXml);
        WriteFile("probe.xml", R"(<root><PartSimProbe value="1"/></root>)");
        auto& resources = CoreManager::GetResourceManager();

        String partPath = VirtualPath("gem.asset.xml");
        auto partTask = resources.LoadSerializedPartAsync<PartSimProbe>(partPath, AssetPurpose::Sim);
        partPath.assign(partPath.size(), 'x');

        String wholePath = VirtualPath("probe.xml");
        auto wholeTask = resources.LoadSerializedAsync<PartSimProbe>(wholePath);
        wholePath.assign(wholePath.size(), 'x');

        auto partHandle = CoreManager::GetTaskManager().Run(std::move(partTask));
        auto wholeHandle = CoreManager::GetTaskManager().Run(std::move(wholeTask));
        auto part = partHandle->GetResult();
        auto whole = wholeHandle->GetResult();

        ASSERT_TRUE(part.has_value());
        ASSERT_TRUE(part->has_value());
        EXPECT_EQ((*part)->value, kSimValue);
        ASSERT_TRUE(whole.has_value());
        EXPECT_EQ(whole->value, kSimValue);
    }

    TEST_F(AssetPartsTest, TheAsyncVersionLoadsTheSamePart) {
        WriteFile("gem.asset.xml", kWholeXml);

        auto handle = CoreManager::GetTaskManager().Run(LoadSimAsync(VirtualPath("gem.asset.xml")));
        auto result = handle->GetResult();

        ASSERT_TRUE(result.has_value());
        ASSERT_TRUE(result->has_value());
        EXPECT_EQ((*result)->value, kSimValue);
    }

    TEST_F(AssetPartsTest, SplitMakesEachPartPresentADocumentRootedAtThePartElement) {
        const auto texts = SplitAssetXml(R"(<?xml version="1.0"?><asset>
            <!-- a comment of the whole file -->
            <editor><PartEditorProbe value="3"/></editor>
            <sim><PartSimProbe value="1"/></sim>
        </asset>)");

        ASSERT_TRUE(texts.has_value()) << texts.error().c_str();
        ASSERT_TRUE(texts->sim.has_value());
        EXPECT_EQ(texts->sim->rfind("<sim>", 0), 0u);
        EXPECT_NE(texts->sim->find("PartSimProbe"), String::npos);
        EXPECT_EQ(texts->sim->find("PartEditorProbe"), String::npos);
        EXPECT_FALSE(texts->visual.has_value());
        ASSERT_TRUE(texts->Get(AssetPurpose::Editor).has_value());
        EXPECT_EQ(texts->Get(AssetPurpose::Editor)->rfind("<editor>", 0), 0u);
        EXPECT_EQ(texts->Get(AssetPurpose::Editor), texts->editor);
        EXPECT_EQ(texts->sim->find("comment"), String::npos);
    }

    TEST_F(AssetPartsTest, SplitOfADocumentThatDoesNotSplitIsAnErrorThatNamesTheCause) {
        const auto unknown = SplitAssetXml(R"(<asset><sim><PartSimProbe/></sim><audio/></asset>)");
        ASSERT_FALSE(unknown.has_value());
        EXPECT_NE(unknown.error().find("'audio'"), String::npos);

        const auto twice = SplitAssetXml(R"(<asset><sim/><sim/></asset>)");
        ASSERT_FALSE(twice.has_value());
        EXPECT_NE(twice.error().find("'sim'"), String::npos);

        EXPECT_FALSE(SplitAssetXml("<asset/>").has_value());
        EXPECT_FALSE(SplitAssetXml("<asset><!-- no part --></asset>").has_value());
        EXPECT_FALSE(SplitAssetXml("<asset><sim>").has_value());
        EXPECT_FALSE(SplitAssetXml("").has_value());
    }

    TEST_F(AssetPartsTest, SplitFilesLoadTheSameObjectsAsTheWholeFile) {
        WriteFile("gem.asset.xml", kWholeXml);
        const String simWhole = Serialized(Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim));
        const String visualWhole = Serialized(Load<PartVisualProbe>("gem.asset.xml", AssetPurpose::Visual));
        const String editorWhole = Serialized(Load<PartEditorProbe>("gem.asset.xml", AssetPurpose::Editor));

        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));
        EXPECT_TRUE(FileExists("gem.sim.xml"));
        EXPECT_TRUE(FileExists("gem.visual.xml"));
        EXPECT_TRUE(FileExists("gem.editor.xml"));
        const auto removed = RemoveFile(_dir / "gem.asset.xml");
        ASSERT_TRUE(removed.has_value()) << removed.error().c_str();

        EXPECT_EQ(Serialized(Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim)), simWhole);
        EXPECT_EQ(Serialized(Load<PartVisualProbe>("gem.asset.xml", AssetPurpose::Visual)), visualWhole);
        EXPECT_EQ(Serialized(Load<PartEditorProbe>("gem.asset.xml", AssetPurpose::Editor)), editorWhole);
        EXPECT_NE(simWhole, visualWhole);
    }

    TEST_F(AssetPartsTest, TheSplitFilesAreTheOnesTheLoaderPrefersAfterAnEdit) {
        WriteFile("gem.asset.xml", kWholeXml);
        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));

        WriteFile("gem.asset.xml", R"(<asset><sim><PartSimProbe value="7"/></sim></asset>)");
        // The edit made the split files stale: the whole file serves until it is split again
        Age("gem.sim.xml", kOlder);
        EXPECT_EQ(Require(Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim)).value, 7);

        Age("gem.asset.xml", kOlder);
        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));
        EXPECT_EQ(Require(Load<PartSimProbe>("gem.asset.xml", AssetPurpose::Sim)).value, 7);
        EXPECT_FALSE(Load<PartVisualProbe>("gem.asset.xml", AssetPurpose::Visual).has_value());
    }

    TEST_F(AssetPartsTest, ASplitInANonAsciiFolderServesWhileFreshAndNotWhenTheWholeFileIsNewer) {
        const char* const folder = "caf\xC3\xA9";
        const String whole = Format("{}/gem.asset.xml", folder);
        WriteFile(whole.c_str(), kWholeXml);

        ASSERT_TRUE(SplitAssetFile(VirtualPath(whole.c_str())));
        EXPECT_TRUE(FileExists(Format("{}/gem.sim.xml", folder).c_str()));
        EXPECT_TRUE(FileExists(Format("{}/gem.visual.xml", folder).c_str()));
        EXPECT_TRUE(FileExists(Format("{}/gem.editor.xml", folder).c_str()));

        // A split file written after the whole file wins over it
        Age(whole.c_str(), kOlder);
        WriteFile(Format("{}/gem.sim.xml", folder).c_str(), kSplitSimXml);
        EXPECT_EQ(Require(Load<PartSimProbe>(whole.c_str(), AssetPurpose::Sim)).value, kSplitValue);

        // A whole file that is newer than its split files serves instead
        Age(Format("{}/gem.sim.xml", folder).c_str(), 2 * kOlder);
        EXPECT_EQ(Require(Load<PartSimProbe>(whole.c_str(), AssetPurpose::Sim)).value, kSimValue);
    }

    TEST_F(AssetPartsTest, AResplitRemovesTheFileOfAPartThatIsGone) {
        WriteFile("gem.asset.xml", kWholeXml);
        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));
        ASSERT_TRUE(FileExists("gem.editor.xml"));

        WriteFile("gem.asset.xml", R"(<asset><sim><PartSimProbe value="1"/></sim><visual><PartVisualProbe value="2"/></visual></asset>)");
        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));

        EXPECT_TRUE(FileExists("gem.sim.xml"));
        EXPECT_TRUE(FileExists("gem.visual.xml"));
        EXPECT_FALSE(FileExists("gem.editor.xml"));
        // Nothing left to remove is no failure
        EXPECT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));
    }

    TEST_F(AssetPartsTest, AGonePartWhoseOldFileCannotBeRemovedFailsTheSplitAndTheOtherPartsAreWritten) {
        WriteFile("gem.asset.xml", R"(<asset><visual><PartVisualProbe value="2"/></visual><editor><PartEditorProbe value="3"/></editor></asset>)");
        // A folder under the name of the first part the split handles
        MakeDirectory(_dir / "gem.sim.xml");
        LogRecorder log;

        EXPECT_FALSE(SplitAssetFile(VirtualPath("gem.asset.xml")));

        LogEvent::Flush();
        EXPECT_NE(log.Find(LogLevel::Error, {"SplitAssetFile", "gem.sim.xml"}), nullptr);
        EXPECT_TRUE(FileExists("gem.visual.xml"));
        EXPECT_TRUE(FileExists("gem.editor.xml"));
    }

    TEST_F(AssetPartsTest, TheOutputFolderTakesTheFilesAndTheSourceFolderNone) {
        WriteFile("gem.asset.xml", kWholeXml);
        MakeDirectory(_dir / "packed");
        ASSERT_TRUE(IsFolder(_dir / "packed"));

        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml"), VirtualPath("packed")));
        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml"), VirtualPath("made/deep")));

        EXPECT_TRUE(FileExists("packed/gem.sim.xml"));
        EXPECT_TRUE(FileExists("packed/gem.visual.xml"));
        EXPECT_TRUE(FileExists("made/deep/gem.editor.xml"));
        EXPECT_FALSE(FileExists("gem.sim.xml"));
        EXPECT_FALSE(SplitAssetFile(VirtualPath("gem.asset.xml"), "NoSuchMountPoint/out"));
    }

    TEST_F(AssetPartsTest, ASourceThatDoesNotSplitLeavesTheFilesAlone) {
        WriteFile("gem.asset.xml", kWholeXml);
        ASSERT_TRUE(SplitAssetFile(VirtualPath("gem.asset.xml")));

        WriteFile("gem.asset.xml", "<asset><audio/></asset>");
        EXPECT_FALSE(SplitAssetFile(VirtualPath("gem.asset.xml")));
        EXPECT_TRUE(FileExists("gem.sim.xml"));
        EXPECT_TRUE(FileExists("gem.visual.xml"));

        EXPECT_FALSE(SplitAssetFile(VirtualPath("missing.asset.xml")));
        WriteFile("gem.xml", kWholeXml);
        EXPECT_FALSE(SplitAssetFile(VirtualPath("gem.xml")));
        WriteFile("broken.asset.xml", "<asset><sim>");
        EXPECT_FALSE(SplitAssetFile(VirtualPath("broken.asset.xml")));
        EXPECT_FALSE(FileExists("broken.sim.xml"));
    }

}  // namespace BECore::Tests
