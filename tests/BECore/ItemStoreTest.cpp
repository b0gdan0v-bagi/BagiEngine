#include <BECore/Board/ItemStore.h>
#include <BECore/RefCounted/New.h>
#include <BECore/RefCounted/RefCounted.h>
#include <Common/AllocCheck.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kRecords = 8;

        struct Record {
            int32_t key = 0;
            int32_t payload = 0;
        };

        class Held : public RefCountedNonAtomic {};

        /// The keys of the records in the order a walk meets them
        Vector<int32_t> KeysOf(const ItemStore<Record>& store) {
            Vector<int32_t> keys;
            for (const Record& record : store.GetRecords()) {
                keys.push_back(record.key);
            }
            return keys;
        }

    }  // namespace

    TEST(ItemStoreTest, AHandleFindsItsRecordAndADefaultOneNothing) {
        ItemStore<Record> store;
        EXPECT_EQ(store.Find(ItemHandle{}), nullptr);
        EXPECT_TRUE(store.IsEmpty());

        const ItemHandle first = store.Add({.key = 1});
        const ItemHandle second = store.Add({.key = 2});

        EXPECT_EQ(store.Find(ItemHandle{}), nullptr) << "the first slot is taken now";
        ASSERT_NE(store.Find(first), nullptr);
        EXPECT_EQ(store.Find(first)->key, 1);
        EXPECT_EQ(store.Find(second)->key, 2);
        EXPECT_EQ(store.GetSize(), 2u);
        EXPECT_EQ(store.Find(ItemHandle{.slot = 100, .generation = 1}), nullptr);
    }

    TEST(ItemStoreTest, ARemovalMovesTheLastRecordIntoTheGapAndKeepsEveryOtherHandle) {
        ItemStore<Record> store;
        Vector<ItemHandle> handles;
        for (int32_t key = 0; key < 4; ++key) {
            handles.push_back(store.Add({.key = key}));
        }

        EXPECT_TRUE(store.Remove(handles[1]));

        EXPECT_EQ(KeysOf(store), (Vector<int32_t>{0, 3, 2}));
        EXPECT_EQ(store.Find(handles[1]), nullptr);
        for (const int32_t key : {0, 2, 3}) {
            ASSERT_NE(store.Find(handles[static_cast<size_t>(key)]), nullptr) << key;
            EXPECT_EQ(store.Find(handles[static_cast<size_t>(key)])->key, key);
        }
        for (size_t position = 0; position < store.GetSize(); ++position) {
            EXPECT_EQ(store.Find(store.GetHandle(position)), &store.GetRecords()[position]);
        }
        EXPECT_FALSE(store.Remove(handles[1])) << "removed already";
        EXPECT_EQ(store.GetSize(), 3u);
    }

    TEST(ItemStoreTest, AStaleHandleDoesNotFindWhatTookItsSlot) {
        ItemStore<Record> store;
        const ItemHandle old = store.Add({.key = 1});
        store.Remove(old);

        const ItemHandle fresh = store.Add({.key = 2});

        EXPECT_EQ(fresh.slot, old.slot) << "a free slot is used again";
        EXPECT_NE(fresh.generation, old.generation);
        EXPECT_EQ(store.Find(old), nullptr);
        EXPECT_FALSE(store.Remove(old));
        EXPECT_EQ(store.Find(fresh)->key, 2);

        store.Clear();
        EXPECT_TRUE(store.IsEmpty());
        const ItemHandle after = store.Add({.key = 3});
        EXPECT_EQ(store.Find(fresh), nullptr);
        EXPECT_EQ(store.Find(after)->key, 3);
    }

    TEST(ItemStoreTest, ARemovedRecordLetsGoOfWhatItHeld) {
        ItemStore<IntrusivePtr<Held>> store;
        const auto first = New<Held>();
        const auto second = New<Held>();
        const ItemHandle handle = store.Add(first);
        store.Add(second);

        store.Remove(handle);

        EXPECT_EQ(first->GetRefCount(), 1);
        EXPECT_EQ(second->GetRefCount(), 2);
        store.Clear();
        EXPECT_EQ(second->GetRefCount(), 1);
    }

    TEST(ItemStoreTest, AStoreWithinItsSizeAllocatesNothing) {
        ItemStore<Record> store;
        store.Reserve(kRecords);
        Vector<ItemHandle> handles;
        handles.resize(kRecords);

        ExpectNoAllocations([&] {
            for (int32_t round = 0; round < 3; ++round) {
                for (size_t i = 0; i < kRecords; ++i) {
                    handles[i] = store.Add({.key = static_cast<int32_t>(i)});
                }
                for (size_t i = 0; i < kRecords; i += 2) {
                    store.Remove(handles[i]);
                }
                store.Clear();
            }
        });
        EXPECT_TRUE(store.IsEmpty());
    }

}  // namespace BECore::Tests
