// The same 3D scene stepped for the same number of steps gives the same bits on every thread count and platform: the file Determinism3DReference.txt is the proof.
// The scene (data/Determinism3DScene.xml) has every kind of shape and body: a mesh terrain, a hull on a static, a kinematic and a dynamic body, a kinematic mesh, a compound
// body, bodies under a turned and scaled parent, a sensor, layers that ignore each other and a pile of 40 bodies that collides with all of it. The reference is replaced by
// hand only after the cause of a miss is shown (a build, a fused multiply-add, a libm call, the order of creation, Jolt's math): never to make the test pass.

#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Scene/SceneLoader.h>
#include <Common/TestFiles.h>
#include <Physics/Components/RigidBodyComponent.h>
#include <bit>
#include <cstdint>

namespace BECore::Tests {

    namespace {

        constexpr int kDeterminismSteps = 600;
        /// What a miss of the reference says: the reference is not to be updated until the cause is known
        constexpr StringView kMissAdvice =
            "The numbers differ from tests/BECore/Physics/data/Determinism3DReference.txt. A build or a piece of math changed (a fused multiply-add, a libm call, the order of creation, "
            "Jolt's math) until shown otherwise; replace the file by hand only after that, with the lines below.";

        Path DataFile(StringView name) {
            return Path(__FILE__).Parent() / "data" / name;
        }

        /// The lines of the reference file without its comments
        String ReferenceLines() {
            const String text = ReadFile(DataFile("Determinism3DReference.txt"));
            String lines;
            StringView rest = text;
            while (!rest.empty()) {
                const size_t end = rest.find('\n');
                const StringView line = rest.substr(0, end);
                rest.remove_prefix(end == StringView::npos ? rest.size() : end + 1);
                if (!line.empty() && line.front() != '#') {
                    lines.append(line.data(), line.size());
                    lines.push_back('\n');
                }
            }
            return lines;
        }

        /// The bits of the position and of the rotation that the steps wrote, a line per body in tree order
        void AppendBodies(const SceneNode& node, String& lines) {
            if (node.GetComponent<RigidBodyComponent>() != nullptr) {
                const TransformComponent& transform = Require(node.GetComponent<TransformComponent>());
                const Vec3 position = transform.GetPosition();
                const Quat& rotation = transform.GetRotation();
                lines += Format("{} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x}\n", node.GetName().CStr(), std::bit_cast<uint32_t>(position.x), std::bit_cast<uint32_t>(position.y),
                                std::bit_cast<uint32_t>(position.z), std::bit_cast<uint32_t>(rotation.x), std::bit_cast<uint32_t>(rotation.y), std::bit_cast<uint32_t>(rotation.z),
                                std::bit_cast<uint32_t>(rotation.w));
            }
            for (const auto& child : node.GetChildren()) {
                AppendBodies(*child, lines);
            }
        }

        class PhysicsDeterminism3DTest : public PhysicsModelScene3DTest {
        protected:
            void LoadReferenceScene() {
                ASSERT_NO_FATAL_FAILURE(LoadXml(ReadFile(DataFile("Determinism3DScene.xml"))));
            }

            /// The scene from its file stepped on @p threads
            String RunWith(uint32_t threads) {
                LoadReferenceScene();
                Physics3D().SetThreadCount(threads);
                Step(kDeterminismSteps);
                return Bodies();
            }

            String Bodies() const {
                String lines;
                AppendBodies(Main().GetRootNode(), lines);
                return lines;
            }

            /// Every contact of the step just made as lines, floats by their bits: equal text is equal arrays
            String ContactLines() const {
                String lines;
                for (const PhysicsContactKind kind :
                     {PhysicsContactKind::EndTouch, PhysicsContactKind::BeginTouch, PhysicsContactKind::Hit, PhysicsContactKind::SensorBegin, PhysicsContactKind::SensorEnd}) {
                    for (const PhysicsContact& contact : Contacts(kind)) {
                        lines += Format("{} {}>{} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x}\n", EnumUtils<PhysicsContactKind>::ToString(kind).data(), NameOf(contact.a).c_str(),
                                        NameOf(contact.b).c_str(), std::bit_cast<uint32_t>(contact.point.x), std::bit_cast<uint32_t>(contact.point.y), std::bit_cast<uint32_t>(contact.point.z),
                                        std::bit_cast<uint32_t>(contact.normal.x), std::bit_cast<uint32_t>(contact.normal.y), std::bit_cast<uint32_t>(contact.normal.z),
                                        std::bit_cast<uint32_t>(contact.approachSpeed));
                    }
                }
                return lines;
            }

            /// The scene stepped on @p threads, the contacts of every step in one text
            String ContactsWith(uint32_t threads) {
                LoadReferenceScene();
                Physics3D().SetThreadCount(threads);
                String log;
                for (int i = 0; i < kDeterminismSteps; ++i) {
                    Step();
                    log += ContactLines();
                }
                return log;
            }
        };

    }  // namespace

    TEST_F(PhysicsDeterminism3DTest, TheSceneHasNoFindingSoNoBodyOrShapeIsRefused) {
        ASSERT_NO_FATAL_FAILURE(LoadReferenceScene());

        const ContentFindings findings = Validate();

        EXPECT_TRUE(findings.GetKept().empty()) << "a refused shape or body would leave the reference proving less than it says";
    }

    TEST_F(PhysicsDeterminism3DTest, TheSceneGivesTheReferenceAtOneThreadAndAtEight) {
        const String reference = ReferenceLines();
        ASSERT_FALSE(reference.empty());

        const String one = RunWith(1);
        EXPECT_EQ(one, reference) << kMissAdvice.data() << "\n" << one.c_str();

#if !BE_SINGLE_THREAD
        const String eight = RunWith(8);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u) << "the pool was not used";
        EXPECT_EQ(eight, one) << eight.c_str();
#endif
    }

    TEST_F(PhysicsDeterminism3DTest, TheContactArraysOfEveryStepAreEqualAtOneThreadAndAtEight) {
        const String one = ContactsWith(1);
        EXPECT_NE(one.find("BeginTouch"), String::npos);
        EXPECT_NE(one.find("SensorBegin"), String::npos) << "the ball that crosses the gate";

#if !BE_SINGLE_THREAD
        const String eight = ContactsWith(8);
        EXPECT_GT(Physics3D().GetThreadCount(), 1u) << "the pool was not used";
        EXPECT_EQ(eight, one);
#endif
    }

    TEST_F(PhysicsDeterminism3DTest, ARestoredSnapshotGivesTheReferenceAgain) {
        ASSERT_NO_FATAL_FAILURE(LoadReferenceScene());
        const SceneStateSnapshot snapshot = SceneStateSnapshot::Capture(*_manager);
        Step(kDeterminismSteps / 2);
        ASSERT_TRUE(snapshot.Restore(*_manager));

        Step(kDeterminismSteps);

        const String restored = Bodies();
        EXPECT_EQ(restored, ReferenceLines()) << kMissAdvice.data() << "\n" << restored.c_str();
    }

    TEST_F(PhysicsDeterminism3DTest, ASceneReadFromItsBinaryFormGivesTheReference) {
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
        EXPECT_EQ(read, ReferenceLines()) << kMissAdvice.data() << "\n" << read.c_str();
    }

    TEST_F(PhysicsDeterminism3DTest, AStartOneUlpApartLeavesTheReference) {
        ASSERT_NO_FATAL_FAILURE(LoadReferenceScene());
        TransformComponent& transform = Component<TransformComponent>("Pile20");
        const Vec3 start = transform.GetPosition();
        transform.SetPosition({start.x, std::bit_cast<float>(std::bit_cast<uint32_t>(start.y) + 1u), start.z});

        Step(kDeterminismSteps);

        EXPECT_NE(Bodies(), ReferenceLines());
    }

}  // namespace BECore::Tests
