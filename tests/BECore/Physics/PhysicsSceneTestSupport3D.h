#pragma once

#include <BECore/Physics/PhysicsSceneTestSupport.h>
#include <Physics/Jolt/PhysicsWorld3DState.h>
#include <Physics/PhysicsContacts.h>
#include <Physics/PhysicsWorld3D.h>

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

}  // namespace BECore::Tests
