#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/Skeleton2D/SkeletonValidate.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <TaskSystem/TaskManager.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_skeletons";

        template <typename TSerializer>
        void WriteRoot(TSerializer& serializer, const SkeletonData& data) {
            if (serializer.BeginObject(kSkeletonRootName)) {
                data.Serialize(serializer);
                serializer.EndObject();
            }
        }

        String SaveXml(const SkeletonData& data) {
            XmlSerializer serializer;
            WriteRoot(serializer, data);
            return serializer.SaveToString();
        }

        String VirtualPath(const char* name) {
            return Format("{}/{}", kMount, name);
        }

    }  // namespace

    /// Needs FileSystem, ResourceManager and TaskManager; a folder of the test is mounted
    class SkeletonLoaderTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kMount), Path(_folder.PathOf(""))));
        }

        void TearDown() override {
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kMount));
        }

        void WriteXml(const char* name, const SkeletonData& data) const {
            _folder.Write(name, SaveXml(data));
        }

        void WriteBinary(const char* name, const SkeletonData& data) const {
            BinarySerializer serializer;
            WriteRoot(serializer, data);
            ASSERT_TRUE(serializer.SaveToFile(Path(_folder.PathOf(name))));
        }

        /// The log lines at error level that name @p name
        static size_t ErrorLines(const LogRecorder& log, const char* name) {
            LogEvent::Flush();
            return log.Count(LogLevel::Error, {name});
        }

        TestTempFolder _folder{"bagi_skeleton_loader"};
    };

    TEST_F(SkeletonLoaderTest, XmlAndBinaryFilesGiveTheSameSkeleton) {
        const SkeletonData original = MakeArmSkeleton();
        WriteXml("arm.skeleton.xml", original);
        ASSERT_NO_FATAL_FAILURE(WriteBinary("arm.skeleton.bin", original));

        const auto fromXml = CoreManager::GetResourceManager().Load<SkeletonResource>(VirtualPath("arm.skeleton.xml"));
        const auto fromBinary = CoreManager::GetResourceManager().Load<SkeletonResource>(VirtualPath("arm.skeleton.bin"));

        ASSERT_TRUE(fromXml);
        ASSERT_TRUE(fromBinary);
        ASSERT_EQ(fromXml->GetState(), ResourceState::Loaded);
        ASSERT_EQ(fromBinary->GetState(), ResourceState::Loaded);
        EXPECT_EQ(fromXml->GetTypeName(), "SkeletonResource"_intern);
        EXPECT_EQ(SaveXml(fromXml->GetData()), SaveXml(original));
        EXPECT_EQ(SaveXml(fromBinary->GetData()), SaveXml(original));
        EXPECT_EQ(fromBinary->GetData().clips[ArmSkeleton::kWaveClip].events.size(), 2u);
        EXPECT_GT(fromXml->GetMemoryUsage(), sizeof(SkeletonResource));
        EXPECT_EQ(CoreManager::GetResourceManager().Load<SkeletonResource>(VirtualPath("arm.skeleton.xml")).Get(), fromXml.Get());
    }

    TEST_F(SkeletonLoaderTest, ASkeletonLoadsInTheBackground) {
        WriteXml("arm.skeleton.xml", MakeArmSkeleton());

        const auto task = CoreManager::GetTaskManager().Run(CoreManager::GetResourceManager().LoadAsync<SkeletonResource>(VirtualPath("arm.skeleton.xml")));
        const auto skeleton = task->GetResult();

        ASSERT_TRUE(skeleton.has_value());
        ASSERT_TRUE(*skeleton);
        ASSERT_EQ((*skeleton)->GetState(), ResourceState::Loaded);
        EXPECT_EQ((*skeleton)->GetData().bones.size(), 3u);
    }

    TEST_F(SkeletonLoaderTest, ASkeletonTheValidatorRefusesIsFailedAndOneLogLine) {
        SkeletonData hostile = MakeArmSkeleton();
        hostile.bones[2].parent = 2;
        ASSERT_FALSE(ValidateSkeleton(hostile));
        WriteXml("hostile.skeleton.xml", hostile);
        ASSERT_NO_FATAL_FAILURE(WriteBinary("hostile.skeleton.bin", hostile));

        for (const char* name : {"hostile.skeleton.xml", "hostile.skeleton.bin"}) {
            const LogRecorder log;
            const auto skeleton = CoreManager::GetResourceManager().Load<SkeletonResource>(VirtualPath(name));

            ASSERT_TRUE(skeleton) << name;
            EXPECT_EQ(skeleton->GetState(), ResourceState::Failed) << name;
            EXPECT_TRUE(skeleton->GetData().bones.empty()) << name;
            EXPECT_EQ(ErrorLines(log, name), 1u) << name;
        }
    }

    TEST_F(SkeletonLoaderTest, GarbageAMissingFileAndAFileWithNoSkeletonAreFailed) {
        _folder.Write("garbage.skeleton.xml", "<root><skeleton><bones>");
        _folder.Write("garbage.skeleton.bin", "not a binary file at all");
        _folder.Write("other.skeleton.xml", "<root><something/></root>");
        _folder.Write("badvalue.skeleton.xml", R"(<root><skeleton><bones><item rotation="abc"/></bones></skeleton></root>)");

        for (const char* name : {"garbage.skeleton.xml", "garbage.skeleton.bin", "other.skeleton.xml", "badvalue.skeleton.xml", "missing.skeleton.xml"}) {
            const LogRecorder log;
            const auto skeleton = CoreManager::GetResourceManager().Load<SkeletonResource>(VirtualPath(name));

            ASSERT_TRUE(skeleton) << name;
            EXPECT_EQ(skeleton->GetState(), ResourceState::Failed) << name;
            EXPECT_EQ(ErrorLines(log, name), 1u) << name;
        }
    }

    TEST_F(SkeletonLoaderTest, OnlyTheTwoSkeletonSuffixesAreTakenAndTheyBeatPlainXml) {
        SkeletonLoader loader;
        EXPECT_TRUE(loader.CanLoad(".skeleton.xml"));
        EXPECT_TRUE(loader.CanLoad(".skeleton.bin"));
        EXPECT_FALSE(loader.CanLoad(".xml"));
        EXPECT_FALSE(loader.CanLoad(".bin"));

        WriteXml("arm.skeleton.xml", MakeArmSkeleton());
        const auto skeleton = CoreManager::GetResourceManager().Load<SkeletonResource>(VirtualPath("arm.skeleton.xml"));
        ASSERT_TRUE(skeleton);
        EXPECT_EQ(skeleton->GetState(), ResourceState::Loaded);
    }

    /// The hand-written seeds of the fuzz target mean what their names say, so a change of the validator cannot turn a near miss into a plain refusal unseen
    TEST(SkeletonSeedTest, TheSeedsOfTheFuzzTargetAreAcceptedOrRefusedAsTheirNamesSay) {
        const Path folder = AbsoluteNormalPath(Path(__FILE__).Parent().Parent() / "Fuzz" / "corpus" / "skeleton");
        const char* const accepted[] = {"mini.xml", "weighted-mesh.xml", "finite-but-overflowing-scales.xml", "arm.xml"};
        const char* const refused[] = {"near-miss-parent-after-child.xml", "near-miss-no-default-skin.xml",        "near-miss-nan-rotation.xml", "near-miss-key-times-not-rising.xml",
                                       "near-miss-key-after-duration.xml", "near-miss-bezier-control-outside.xml", "near-miss-weights-sum.xml"};
        for (const char* name : accepted) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(ReadFile(folder / name))) << name;
            const auto skeleton = ReadSkeletonData(deserializer);
            EXPECT_TRUE(skeleton.has_value()) << name << ": " << (skeleton ? "" : skeleton.error().c_str());
        }
        for (const char* name : refused) {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(ReadFile(folder / name))) << name;
            EXPECT_FALSE(ReadSkeletonData(deserializer).has_value()) << name;
        }
    }

}  // namespace BECore::Tests
