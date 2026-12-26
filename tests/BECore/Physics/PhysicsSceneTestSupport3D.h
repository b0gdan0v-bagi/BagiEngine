#pragma once

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/GlbBuilder.h>
#include <Common/TempPath.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsContacts.h>
#include <Physics/PhysicsWorld3D.h>
#include <bit>
#include <cmath>

namespace BECore::Tests {

    inline constexpr StringView kWorld3D = R"(<node name="World3D"><components><component type="PhysicsWorld3DComponent"/></components></node>)";

    /// The scene fixture of 2D with the 3D system of the main scene: gravity is -Y, and a scene unit is a metre
    class PhysicsScene3DTest : public PhysicsSceneTest {
    protected:
        PhysicsWorld3D& Physics3D() const {
            return Main().GetOrMakeSystem<PhysicsWorld3D>();
        }

        /// The Jolt system of the built world; requires one
        JPH::PhysicsSystem& JoltSystem() const {
            return const_cast<PhysicsWorld3DState&>(Physics3D().GetState()).world.GetSystem();
        }
    };

    /// A static floor of 20 by 1 by 20 metres whose top is at y = 0, with the attributes @p collider of its shape
    inline String ContactFloor3D(StringView collider = {}) {
        return Format(R"(<node name="Floor"><components><component type="TransformComponent" y="-0.5"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent" {}><size x="20" y="1" z="20"/></component></components></node>)",
                      collider);
    }

    /// A ball of radius 0.5 at (@p x, @p y, 0), with the attributes @p body of its body and @p collider of its shape
    inline String ContactBall3D(StringView name, float x, float y, StringView collider = {}, StringView body = {}) {
        return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"/><component type="RigidBodyComponent" {}/>
            <component type="SphereColliderComponent" radius="0.5" {}/></components></node>)",
                      name, x, y, body, collider);
    }

    /// A static box of @p size about @p centre, with the attributes @p collider of its shape
    inline String StaticBox3D(StringView name, const Vec3& centre, const Vec3& size, StringView collider = {}) {
        return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" z="{}"/><component type="RigidBodyComponent" bodyType="Static"/>
            <component type="BoxColliderComponent" {}><size x="{}" y="{}" z="{}"/></component></components></node>)",
                      name, centre.x, centre.y, centre.z, collider, size.x, size.y, size.z);
    }

    /// A static ramp 4 metres wide along X: its face starts at (@p x, 0) and rises at @p degrees for @p length metres
    inline String RampBox3D(StringView name, float x, float degrees, float length) {
        constexpr float kThickness = 0.2f;
        const float radians = degrees * 3.14159265f / 180.0f;
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        // The middle of the box lies half its length along the face from its lower end, and half its thickness below the face
        const float centreX = x + 0.5f * length * cosine + 0.5f * kThickness * sine;
        const float centreY = 0.5f * length * sine - 0.5f * kThickness * cosine;
        return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}"><rotation x="0" y="0" z="{}" w="{}"/></component>
            <component type="RigidBodyComponent" bodyType="Static"/><component type="BoxColliderComponent"><size x="{}" y="{}" z="4"/></component></components></node>)",
                      name, centreX, centreY, std::sin(0.5f * radians), std::cos(0.5f * radians), length, kThickness);
    }

    /// The scene fixture of the contacts of a 3D world: the arrays of the last step and who they name
    class PhysicsContactScene3DTest : public PhysicsScene3DTest {
    protected:
        Span<const PhysicsContact> Contacts(PhysicsContactKind kind) const {
            return Physics3D().GetContacts(kind);
        }

        /// Steps until the world has a contact of @p kind
        void StepUntil(PhysicsContactKind kind, int most = 5 * kStepsPerSecond) {
            for (int i = 0; i < most; ++i) {
                Step();
                if (!Contacts(kind).empty()) {
                    return;
                }
            }
            FAIL() << "no contact of the kind " << EnumUtils<PhysicsContactKind>::ToString(kind).data() << " in " << most << " steps";
        }

        static String NameOf(const PhysicsContactSide& side) {
            return side.node ? String(side.node->GetName().CStr()) : String();
        }

        /// Every contact of the last step as lines, floats by their bits: equal text is equal arrays
        String DumpContacts() const {
            String lines;
            for (const PhysicsContactKind kind : {PhysicsContactKind::EndTouch, PhysicsContactKind::BeginTouch, PhysicsContactKind::Hit}) {
                for (const PhysicsContact& contact : Contacts(kind)) {
                    lines += Format("{} {}>{} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x} {:08x}\n", EnumUtils<PhysicsContactKind>::ToString(kind).data(), NameOf(contact.a).c_str(),
                                    NameOf(contact.b).c_str(), std::bit_cast<uint32_t>(contact.point.x), std::bit_cast<uint32_t>(contact.point.y), std::bit_cast<uint32_t>(contact.point.z),
                                    std::bit_cast<uint32_t>(contact.normal.x), std::bit_cast<uint32_t>(contact.normal.y), std::bit_cast<uint32_t>(contact.normal.z),
                                    std::bit_cast<uint32_t>(contact.approachSpeed));
                }
            }
            return lines;
        }

        /// The one contact of @p kind, its sides named @p first and @p second whichever way round
        PhysicsContact Only(PhysicsContactKind kind, StringView first, StringView second) const {
            const Span<const PhysicsContact> contacts = Contacts(kind);
            EXPECT_EQ(contacts.size(), 1u);
            if (contacts.empty()) {
                return {};
            }
            PhysicsContact contact = contacts[0];
            if (NameOf(contact.a) != first) {
                eastl::swap(contact.a, contact.b);
                contact.normal = {-contact.normal.x, -contact.normal.y, -contact.normal.z};
            }
            EXPECT_EQ(NameOf(contact.a), first);
            EXPECT_EQ(NameOf(contact.b), second);
            return contact;
        }
    };

    inline constexpr StringView kModelMount = "physics_models";

    /// A `.glb` of one mesh on one node: @p positions as VEC3 floats, @p indices as triangles counter-clockwise seen from where the normal points
    inline String MeshGlb(Span<const float> positions, Span<const uint16_t> indices) {
        GlbBuilder builder;
        const uint32_t vertices = builder.Accessor<float>("VEC3", positions);
        const uint32_t triangles = builder.Accessor<uint16_t>("SCALAR", indices);
        const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", vertices, triangles));
        return String(reinterpret_cast<const char*>(file.data()), file.size());
    }

    /// The cube of side @p side about the origin, 12 triangles facing out
    inline String CubeGlb(float side) {
        const float h = 0.5f * side;
        const float corners[] = {-h, -h, -h, h, -h, -h, h, h, -h, -h, h, -h, -h, -h, h, h, -h, h, h, h, h, -h, h, h};
        constexpr uint16_t kIndices[] = {0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2};
        return MeshGlb(corners, kIndices);
    }

    /// The octahedron whose points are @p reach from the origin on each axis, 8 triangles facing out: a closed shape whose contacts change when it turns, unlike a cube's
    inline String GemGlb(float reach) {
        const float points[] = {reach, 0, 0, -reach, 0, 0, 0, reach, 0, 0, -reach, 0, 0, 0, reach, 0, 0, -reach};
        Vector<uint16_t> indices;
        for (int sx = 0; sx < 2; ++sx) {
            for (int sy = 0; sy < 2; ++sy) {
                for (int sz = 0; sz < 2; ++sz) {
                    const uint16_t x = static_cast<uint16_t>(sx);
                    const uint16_t y = static_cast<uint16_t>(2 + sy);
                    const uint16_t z = static_cast<uint16_t>(4 + sz);
                    // Counter-clockwise seen from outside when the signs of the three axes multiply to +1, the other way round when to -1
                    const bool positive = ((sx + sy + sz) % 2) == 0;
                    const uint16_t face[] = {x, positive ? y : z, positive ? z : y};
                    indices.insert(indices.end(), face, face + 3);
                }
            }
        }
        return MeshGlb(points, indices);
    }

    /// A node of BoxNodesGlb(): the cube of 1 m scaled to @p size about @p centre
    struct BoxNode3D {
        StringView name;
        Vec3 centre;
        Vec3 size;
    };

    /// A `.glb` whose nodes are boxes of one mesh: a node named `UCX_*` is a collision part, any other is drawn
    inline String BoxNodesGlb(Span<const BoxNode3D> boxes) {
        constexpr float kCorners[] = {-0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f};
        constexpr uint16_t kIndices[] = {0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2};
        GlbBuilder builder;
        const uint32_t vertices = builder.Accessor<float>("VEC3", kCorners);
        const uint32_t triangles = builder.Accessor<uint16_t>("SCALAR", kIndices);
        String nodes;
        for (const BoxNode3D& box : boxes) {
            nodes += Format(R"({}{{"name":"{}","mesh":0,"translation":[{},{},{}],"scale":[{},{},{}]}})", nodes.empty() ? "" : ",", box.name, box.centre.x, box.centre.y, box.centre.z, box.size.x,
                            box.size.y, box.size.z);
        }
        const Vector<uint8_t> file = builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{}])", vertices, triangles, nodes));
        return String(reinterpret_cast<const char*>(file.data()), file.size());
    }

    /// Terrain of 20 by 20 metres facing up, 10 triangles: a 3 by 3 grid that rises toward +Z (0 at z = -10, 1.5 m at the far corner) and a separate 6 by 6 m pad 0.8 m above the
    /// ground at x and z from -8 to -2, whose edge is a step down
    inline String BumpsGlb() {
        constexpr float kGrid[] = {-10.0f, 0.0f, 10.0f};
        constexpr float kHeights[3][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.5f}, {0.5f, 1.0f, 1.5f}};
        Vector<float> points;
        for (int z = 0; z < 3; ++z) {
            for (int x = 0; x < 3; ++x) {
                points.insert(points.end(), {kGrid[x], kHeights[z][x], kGrid[z]});
            }
        }
        Vector<uint16_t> indices;
        // A quad with corners a (x0, z0), b (x1, z0), c (x1, z1), d (x0, z1) is the triangles a d c and a c b: both face up
        const auto quad = [&indices](uint16_t a, uint16_t b, uint16_t c, uint16_t d) { indices.insert(indices.end(), {a, d, c, a, c, b}); };
        for (uint16_t z = 0; z < 2; ++z) {
            for (uint16_t x = 0; x < 2; ++x) {
                quad(static_cast<uint16_t>(3 * z + x), static_cast<uint16_t>(3 * z + x + 1), static_cast<uint16_t>(3 * (z + 1) + x + 1), static_cast<uint16_t>(3 * (z + 1) + x));
            }
        }
        points.insert(points.end(), {-8.0f, 0.8f, -8.0f, -2.0f, 0.8f, -8.0f, -2.0f, 0.8f, -2.0f, -8.0f, 0.8f, -2.0f});
        quad(9, 10, 11, 12);
        return MeshGlb(points, indices);
    }

    /// A 3D scene with the models of `ModelFile()` mounted as `physics_models/<name>`: box.glb (a cube of 1 m), big.glb (a cube of 2 m), floor.glb (two triangles, 20 by 20 m, in the
    /// plane y = 0, facing up), flat.glb (one triangle), empty.glb (a node with no mesh), gem.glb (an octahedron 1 m across) and bumps.glb (`BumpsGlb()`)
    class PhysicsModelScene3DTest : public PhysicsContactScene3DTest {
    protected:
        void SetUp() override {
            PhysicsContactScene3DTest::SetUp();
            CoreManager::GetResourceManager().ClearCache();
            _models = MakeUnique<TestTempFolder>("physics_models");
            constexpr float kFloor[] = {-10, 0, -10, 10, 0, -10, 10, 0, 10, -10, 0, 10};
            constexpr uint16_t kFloorTriangles[] = {0, 3, 2, 0, 2, 1};
            constexpr float kTriangle[] = {0, 0, 0, 1, 0, 0, 0, 0, 1};
            constexpr uint16_t kTriangleIndices[] = {0, 2, 1};
            WriteModel("box.glb", CubeGlb(1.0f));
            WriteModel("big.glb", CubeGlb(2.0f));
            WriteModel("floor.glb", MeshGlb(kFloor, kFloorTriangles));
            WriteModel("flat.glb", MeshGlb(kTriangle, kTriangleIndices));
            WriteModel("gem.glb", GemGlb(0.5f));
            WriteModel("bumps.glb", BumpsGlb());
            GlbBuilder none;
            const Vector<uint8_t> file = none.Build(R"("nodes":[{}])");
            WriteModel("empty.glb", String(reinterpret_cast<const char*>(file.data()), file.size()));
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount(PoolString::Intern(kModelMount), Path(_models->PathOf("box.glb")).Parent()));
        }

        void TearDown() override {
            PhysicsContactScene3DTest::TearDown();
            CoreManager::GetFileSystem().Unmount(PoolString::Intern(kModelMount));
            CoreManager::GetResourceManager().ClearCache();
            _models.reset();
        }

        /// The path a component names a model of the mounted folder by
        static String ModelFile(StringView name) {
            return Format("{}/{}", kModelMount, name);
        }

        /// Replaces the file @p name of the folder; the next load of it reads the new bytes
        void WriteModel(const char* name, const String& bytes) const {
            _models->Write(name, bytes);
        }

        /// The cooked shapes the world's cache made, which a test reads to see that a model is cooked once
        uint32_t CookCount() const {
            return Physics3D().GetState().modelShapes.GetCookCount();
        }

    private:
        UniquePtr<TestTempFolder> _models;
    };

}  // namespace BECore::Tests
