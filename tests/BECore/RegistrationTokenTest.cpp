#include <BECore/Types/Types.h>
#include <BECore/Utils/RegistrationToken.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class Owner {
        private:
            void Unregister(uint64_t token) {
                ended.push_back(token);
                if (resetOnUnregister != nullptr) {
                    resetOnUnregister->Reset();
                }
            }

        public:
            using Token = RegistrationToken<Owner, &Owner::Unregister>;

            Vector<uint64_t> ended;
            Token* resetOnUnregister = nullptr;
        };

    }  // namespace

    TEST(RegistrationTokenTest, EndsItsRegistrationOnceWhenDestroyed) {
        Owner owner;
        {
            const Owner::Token token(owner, 7);
            EXPECT_TRUE(token);
            EXPECT_TRUE(owner.ended.empty());
        }
        EXPECT_EQ(owner.ended, Vector<uint64_t>{7});
    }

    TEST(RegistrationTokenTest, ASecondResetDoesNothing) {
        Owner owner;
        {
            Owner::Token token(owner, 7);
            token.Reset();
            EXPECT_FALSE(token);
            token.Reset();
        }
        EXPECT_EQ(owner.ended, Vector<uint64_t>{7});
    }

    TEST(RegistrationTokenTest, ADefaultOneIsEmpty) {
        Owner::Token token;
        EXPECT_FALSE(token);
        token.Reset();
    }

    TEST(RegistrationTokenTest, AMoveHandsTheRegistrationOver) {
        Owner owner;
        {
            Owner::Token first(owner, 7);
            const Owner::Token second(std::move(first));
            EXPECT_FALSE(first);
            EXPECT_TRUE(second);
            first.Reset();
            EXPECT_TRUE(owner.ended.empty());
        }
        EXPECT_EQ(owner.ended, Vector<uint64_t>{7});
    }

    TEST(RegistrationTokenTest, AssigningOverALiveOneEndsTheOldRegistration) {
        Owner owner;
        {
            Owner::Token kept(owner, 1);
            Owner::Token incoming(owner, 2);
            kept = std::move(incoming);
            EXPECT_EQ(owner.ended, Vector<uint64_t>{1});
            EXPECT_TRUE(kept);
            EXPECT_FALSE(incoming);
        }
        EXPECT_EQ(owner.ended, (Vector<uint64_t>{1, 2}));
    }

    TEST(RegistrationTokenTest, AssigningToItselfKeepsTheRegistration) {
        Owner owner;
        Owner::Token token(owner, 7);
        Owner::Token& same = token;
        token = std::move(same);
        EXPECT_TRUE(token);
        EXPECT_TRUE(owner.ended.empty());
    }

    TEST(RegistrationTokenTest, AResetFromInsideUnregisterDoesNotUnregisterTwice) {
        Owner owner;
        Owner::Token token(owner, 7);
        owner.resetOnUnregister = &token;
        token.Reset();
        EXPECT_EQ(owner.ended, Vector<uint64_t>{7});
    }

}  // namespace BECore::Tests
