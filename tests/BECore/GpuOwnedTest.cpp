#include <BECore/Renderer/Gpu/GpuOwned.h>
#include <gtest/gtest.h>

// The ownership every GPU backend's resources have, over an owner that only notes what it releases

namespace BECore::Tests {

    namespace {

        // Move only, as the image of a WebGPU texture is
        struct FakeHandles {
            UniquePtr<int> name;

            [[nodiscard]] bool IsEmpty() const {
                return name == nullptr;
            }
        };

        class FakeOwner;
        using FakeOwned = GpuOwned<FakeHandles, FakeOwner>;

        class FakeOwner {
        public:
            explicit FakeOwner(Vector<int>& released) : _released(released) {}
            ~FakeOwner() {
                Destroy();
            }

            void Destroy() {
                _owners.ReleaseAll([this](FakeHandles& handles) { Note(handles); });
            }
            /// The handles go without a release, as with a lost context
            void Lose() {
                _owners.ForEach([](FakeHandles& handles) { handles = {}; });
            }
            void DisownEmpty() {
                _owners.DisownIf([](const FakeHandles& handles) { return handles.IsEmpty(); });
            }

        private:
            friend FakeOwned;

            void Adopt(FakeOwned& owned) {
                _owners.Add(owned);
            }
            void Release(FakeOwned& owned) {
                _owners.Release(owned, [this](FakeHandles& handles) { Note(handles); });
            }
            void Note(const FakeHandles& handles) {
                if (!handles.IsEmpty()) {
                    _released.push_back(*handles.name);
                }
            }

            Vector<int>& _released;
            GpuOwnedList<FakeOwned> _owners;
        };

        FakeHandles Named(int name) {
            return {MakeUnique<int>(name)};
        }

        int NameOf(const FakeOwned& owned) {
            return owned.Get().IsEmpty() ? 0 : *owned.Get().name;
        }

    }  // namespace

    TEST(GpuOwnedTest, ReleasedOnceAsItGoes) {
        Vector<int> released;
        FakeOwner owner(released);
        {
            const FakeOwned owned(owner, Named(1));
            EXPECT_TRUE(owned.IsOwnedBy(owner));
            EXPECT_TRUE(released.empty());
        }
        EXPECT_EQ(released, (Vector<int>{1}));

        // It is off the list: nothing is left to release
        owner.Destroy();
        EXPECT_EQ(released, (Vector<int>{1}));
    }

    TEST(GpuOwnedTest, AnOwnerThatGoesFirstReleasesAndLeavesItEmpty) {
        Vector<int> released;
        auto owner = MakeUnique<FakeOwner>(released);
        {
            const FakeOwned owned(*owner, Named(1));
            owner->Destroy();
            EXPECT_EQ(released, (Vector<int>{1}));
            EXPECT_TRUE(owned.Get().IsEmpty());
            EXPECT_EQ(owned.GetOwner(), nullptr);
            EXPECT_FALSE(owned.IsOwnedBy(*owner));
            owner.reset();
        }
        EXPECT_EQ(released, (Vector<int>{1}));
    }

    TEST(GpuOwnedTest, AnEmptiedOneTakesNewHandlesAndADisownedOneIsLeftAlone) {
        Vector<int> released;
        FakeOwner owner(released);
        {
            FakeOwned remade(owner, Named(1));
            const FakeOwned refused(owner, Named(2));
            owner.Lose();
            remade.Adopt(Named(3));
            owner.DisownEmpty();
            EXPECT_TRUE(remade.IsOwnedBy(owner));
            EXPECT_EQ(refused.GetOwner(), nullptr);
        }
        EXPECT_EQ(released, (Vector<int>{3}));
    }

    TEST(GpuOwnedTest, HandlesAreNotSwappedAcrossOwners) {
        Vector<int> released;
        FakeOwner owner(released);
        FakeOwner another(released);
        FakeOwned first(owner, Named(1));
        FakeOwned second(another, Named(2));

        EXPECT_FALSE(first.SwapHandles(second));
        EXPECT_EQ(NameOf(first), 1);
        EXPECT_EQ(NameOf(second), 2);

        another.Destroy();
        EXPECT_FALSE(second.SwapHandles(second));
    }

    TEST(GpuOwnedTest, AFailedContentTakesAFreshOneWhichEndsFailed) {
        Vector<int> released;
        FakeOwner owner(released);
        Optional<FakeOwned> held;
        Optional<FakeOwned> fresh;
        fresh.emplace(owner, Named(1));

        ASSERT_TRUE(TradeGpuContent(held, fresh));
        EXPECT_FALSE(fresh.has_value());
        ASSERT_TRUE(held.has_value());
        EXPECT_EQ(NameOf(*held), 1);
        EXPECT_TRUE(released.empty());
    }

    TEST(GpuOwnedTest, AHeldContentTradesPlacesWithTheFreshOne) {
        Vector<int> released;
        FakeOwner owner(released);
        Optional<FakeOwned> held;
        Optional<FakeOwned> fresh;
        held.emplace(owner, Named(1));
        fresh.emplace(owner, Named(2));

        ASSERT_TRUE(TradeGpuContent(held, fresh));
        EXPECT_EQ(NameOf(*held), 2);
        ASSERT_TRUE(fresh.has_value());
        EXPECT_EQ(NameOf(*fresh), 1);
    }

    TEST(GpuOwnedTest, AContentWithoutALiveOwnerIsNotTaken) {
        Vector<int> released;
        FakeOwner owner(released);
        Optional<FakeOwned> held;
        Optional<FakeOwned> fresh;
        EXPECT_FALSE(TradeGpuContent(held, fresh));

        fresh.emplace(owner, Named(1));
        owner.Destroy();
        EXPECT_FALSE(TradeGpuContent(held, fresh));
        EXPECT_FALSE(held.has_value());
    }

}  // namespace BECore::Tests
