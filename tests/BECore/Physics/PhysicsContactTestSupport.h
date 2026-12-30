#pragma once

#include <BECore/Types/Types.h>
#include <Common/Printers.h>
#include <Physics/PhysicsContacts.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline String NameOf(const PhysicsContactSide& side) {
        return side.node ? String(side.node->GetName().CStr()) : String();
    }

    /// The one contact of @p contacts, its sides named @p first and @p second whichever way round
    inline PhysicsContact OnlyContact(Span<const PhysicsContact> contacts, StringView first, StringView second) {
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

}  // namespace BECore::Tests
