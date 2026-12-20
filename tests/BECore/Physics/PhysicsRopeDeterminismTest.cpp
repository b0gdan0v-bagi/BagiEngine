// The ropes of one scene stepped for the same number of steps have the same bits on every thread count and platform: the file RopeDeterminismReference.txt is the proof.
// The scene is data/RopeDeterminismScene.xml. The reference is replaced by hand only after the cause of a miss is shown, as that of PhysicsDeterminism3DTest.

#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Physics/PhysicsReferenceFile.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Scene/SceneLoader.h>
#include <Physics/Components/RopeComponent.h>
#include <bit>
#include <cstdint>

namespace BECore::Tests {

    namespace {

        constexpr int kRopeSteps = 300;
        constexpr Array<StringView, 5> kRopeNames{"Lifted", "Draped", "Dragged", "Slung", "Picky"};
        constexpr StringView kMissAdvice =
            "The numbers differ from tests/BECore/Physics/data/RopeDeterminismReference.txt. A build or a piece of math changed (a fused multiply-add, a libm call, the order of the "
            "obstacles, Jolt's math) until shown otherwise; replace the file by hand only after that, with the lines below.";

        class PhysicsRopeDeterminismTest : public PhysicsModelScene3DTest {
        protected:
            void LoadRopeScene() {
                ASSERT_NO_FATAL_FAILURE(LoadXml(ReadFile(PhysicsDataFile("RopeDeterminismScene.xml"))));
            }

            Span<const Vec3> Particles(StringView rope) const {
                return Component<RopeComponent>(rope).GetParticles();
            }

            /// The bits of the particles of every rope, a line per particle
            String Ropes() const {
                String lines;
                for (const StringView name : kRopeNames) {
                    const Span<const Vec3> particles = Particles(name);
                    for (size_t i = 0; i < particles.size(); ++i) {
                        lines +=
                            Format("{} {} {:08x} {:08x} {:08x}\n", name, i, std::bit_cast<uint32_t>(particles[i].x), std::bit_cast<uint32_t>(particles[i].y), std::bit_cast<uint32_t>(particles[i].z));
                    }
                }
                return lines;
            }

            /// The scene from its file stepped on @p threads
            String RunWith(uint32_t threads) {
                LoadRopeScene();
                Physics3D().SetThreadCount(threads);
                Step(kRopeSteps);
                return Ropes();
            }
        };

    }  // namespace

    TEST_F(PhysicsRopeDeterminismTest, EveryRopeOfTheSceneMeetsSomething) {
        ASSERT_NO_FATAL_FAILURE(LoadRopeScene());
        EXPECT_TRUE(Validate().GetKept().empty()) << "a refused shape or rope would leave the reference proving less than it says";
        Step(kRopeSteps);
        Array<Vector<Vec3>, kRopeNames.size()> met;
        for (size_t i = 0; i < kRopeNames.size(); ++i) {
            const Span<const Vec3> particles = Particles(kRopeNames[i]);
            met[i].assign(particles.begin(), particles.end());
        }

        ASSERT_NO_FATAL_FAILURE(LoadRopeScene());
        for (const StringView name : kRopeNames) {
            Component<RopeComponent>(name).SetCollidesWith({"Nothing"_intern});
        }
        Step(kRopeSteps);

        for (size_t i = 0; i < kRopeNames.size(); ++i) {
            const Span<const Vec3> alone = Particles(kRopeNames[i]);
            EXPECT_FALSE(met[i].size() == alone.size() && eastl::equal(alone.begin(), alone.end(), met[i].begin())) << kRopeNames[i].data();
        }
    }

    TEST_F(PhysicsRopeDeterminismTest, TheSceneGivesTheReferenceAtOneThreadAndAtEight) {
        const String reference = ReadReferenceLines("RopeDeterminismReference.txt");

        const String one = RunWith(1);
        EXPECT_EQ(one, reference) << kMissAdvice.data() << "\n" << one.c_str();

#if !BE_SINGLE_THREAD
        const String eight = RunWith(8);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u) << "the pool was not used";
        EXPECT_EQ(eight, one) << eight.c_str();
#endif
    }

    TEST_F(PhysicsRopeDeterminismTest, ARestoredSnapshotWithItsWorldBuiltAnewGivesTheReferenceAgain) {
        ASSERT_NO_FATAL_FAILURE(LoadRopeScene());
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        Step(kRopeSteps / 2);
        ASSERT_TRUE(snapshot.Restore(*_manager));

        Step(kRopeSteps);

        const String restored = Ropes();
        EXPECT_EQ(restored, ReadReferenceLines("RopeDeterminismReference.txt")) << kMissAdvice.data() << "\n" << restored.c_str();
    }

    TEST_F(PhysicsRopeDeterminismTest, ASceneReadFromItsBinaryFormGivesTheReference) {
        ASSERT_NO_FATAL_FAILURE(LoadRopeScene());
        BinarySerializer writer;
        ASSERT_TRUE(WriteContentStamp(writer, kSceneManagerRootType));
        _manager->Serialize(writer);
        const Vector<uint8_t> bytes = writer.GetData();

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromView(bytes.data(), bytes.size()));
        _manager = LoadSceneManagerFromBinary(reader);
        ASSERT_NE(_manager.Get(), nullptr);
        _manager->Initialize();
        Step(kRopeSteps);

        const String read = Ropes();
        EXPECT_EQ(read, ReadReferenceLines("RopeDeterminismReference.txt")) << kMissAdvice.data() << "\n" << read.c_str();
    }

}  // namespace BECore::Tests
