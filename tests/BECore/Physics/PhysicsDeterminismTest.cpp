// The same scene stepped for the same number of steps gives the same bits on every thread count and platform: the file DeterminismReference.txt is the proof

#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Physics/PhysicsReferenceFile.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Scene/SceneLoader.h>
#include <Common/ReferenceLines.h>
#include <Common/TestFiles.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <bit>
#include <cstdint>

namespace BECore::Tests {

    namespace {

        constexpr int kDeterminismSteps = 600;
        /// What a miss of the reference says: the reference is not to be updated until the cause is known
        constexpr StringView kMissAdvice =
            "The numbers differ from tests/BECore/Physics/data/DeterminismReference.txt. A build or a piece of math changed (a fused multiply-add, a libm call, the order of creation, "
            "Box2D's SIMD choice) until shown otherwise; replace the file by hand only after that, with the lines below.";

        /// The bits of the positions and of the turns about Z that the steps wrote, a line per body in tree order
        void AppendBodies(const SceneNode& node, String& lines) {
            if (node.GetComponent<RigidBodyComponent>() != nullptr) {
                AppendBodyLine2D(node, lines);
            }
            for (const auto& child : node.GetChildren()) {
                AppendBodies(*child, lines);
            }
        }

        class PhysicsDeterminismTest : public PhysicsSceneTest {
        protected:
            void LoadReferenceScene() {
                ASSERT_NO_FATAL_FAILURE(LoadXml(ReadFile(PhysicsDataFile("DeterminismScene.xml"))));
            }

            /// The scene from its file stepped on @p threads
            String RunWith(uint32_t threads) {
                LoadReferenceScene();
                Physics().SetThreadCount(threads);
                Step(kDeterminismSteps);
                return Bodies();
            }

            String Bodies() const {
                String lines;
                AppendBodies(Main().GetRootNode(), lines);
                return lines;
            }

            uint64_t TasksOfTheWorld() const {
                const UniquePtr<Box2dTaskBridge>& bridge = Physics().GetState().bridge;
                return bridge ? bridge->GetEnqueuedTaskCount() : 0;
            }
        };

    }  // namespace

    TEST_F(PhysicsDeterminismTest, TheSceneGivesTheReferenceAtOneThreadAndAtEight) {
        const String reference = ReadReferenceLines("DeterminismReference.txt");
        ASSERT_FALSE(reference.empty());

        const String one = RunWith(1);
        EXPECT_EQ(one, reference) << kMissAdvice.data() << "\n" << one.c_str();

#if !BE_SINGLE_THREAD
        const String eight = RunWith(8);
        EXPECT_GT(TasksOfTheWorld(), 0u) << "the Box2D tasks were not used";
        EXPECT_EQ(eight, one) << eight.c_str();
#endif
    }

    TEST_F(PhysicsDeterminismTest, ARestoredSnapshotGivesTheReferenceAgain) {
        ASSERT_NO_FATAL_FAILURE(LoadReferenceScene());
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        Step(kDeterminismSteps / 2);
        ASSERT_TRUE(snapshot.Restore(*_manager));

        Step(kDeterminismSteps);

        const String restored = Bodies();
        EXPECT_EQ(restored, ReadReferenceLines("DeterminismReference.txt")) << kMissAdvice.data() << "\n" << restored.c_str();
    }

    TEST_F(PhysicsDeterminismTest, ASceneReadFromItsBinaryFormGivesTheReference) {
        ASSERT_NO_FATAL_FAILURE(LoadReferenceScene());
        BinarySerializer writer;
        ASSERT_TRUE(WriteContentStamp(writer, kSceneManagerRootType));
        _manager->Serialize(writer);
        const Vector<uint8_t> bytes = writer.GetData();

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromView(bytes.data(), bytes.size()));
        _manager = LoadSceneManagerFromBinary(reader);
        ASSERT_NE(_manager.Get(), nullptr);
        _manager->Initialize();
        Step(kDeterminismSteps);

        const String read = Bodies();
        EXPECT_EQ(read, ReadReferenceLines("DeterminismReference.txt")) << kMissAdvice.data() << "\n" << read.c_str();
    }

    TEST_F(PhysicsDeterminismTest, AStartOneUlpApartLeavesTheReference) {
        ASSERT_NO_FATAL_FAILURE(LoadReferenceScene());
        TransformComponent& transform = Component<TransformComponent>("Pile20");
        const Vec2 start = transform.GetPosition2D();
        transform.SetPosition2D({start.x, std::bit_cast<float>(std::bit_cast<uint32_t>(start.y) + 1u)});

        Step(kDeterminismSteps);

        EXPECT_NE(Bodies(), ReadReferenceLines("DeterminismReference.txt"));
    }

}  // namespace BECore::Tests
