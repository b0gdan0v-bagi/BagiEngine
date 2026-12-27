#include <BECore/Utils/NamedRegistry.h>
#include <Common/LogRecorder.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using Registry = NamedRegistry<UniquePtr<int>>;

        UniquePtr<int> Value(int number) {
            return MakeUnique<int>(number);
        }

        /// The number under @p name, 0 when there is none
        int ValueOf(const Registry& registry, StringView name) {
            const UniquePtr<int>* found = registry.Find(name);
            return found != nullptr ? **found : 0;
        }

    }  // namespace

    TEST(NamedRegistryTest, AValueLivesAsLongAsItsHandle) {
        Registry registry("test");
        {
            const Registry::Handle handle = registry.Register("one", Value(1));
            EXPECT_EQ(ValueOf(registry, "one"), 1);
            EXPECT_FALSE(registry.Contains("two"));
        }
        EXPECT_EQ(registry.Find("one"), nullptr);
    }

    TEST(NamedRegistryTest, ASameNameIsReplacedAndTheOlderHandleRemovesNothing) {
        Registry registry("test");
        LogRecorder log;
        Registry::Handle older = registry.Register("one", Value(1));
        Registry::Handle newer = registry.Register("one", Value(2));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"[test]", "'one'"}), 1u);
        EXPECT_EQ(ValueOf(registry, "one"), 2);

        older.Reset();
        EXPECT_EQ(ValueOf(registry, "one"), 2);
        newer.Reset();
        EXPECT_FALSE(registry.Contains("one"));
    }

    TEST(NamedRegistryTest, AnOwnNameWinsAndAnUnknownOneIsAskedOfTheParent) {
        Registry parent("parent");
        Registry child("child");
        child.SetParent(&parent);
        const Registry::Handle shared = parent.Register("shared", Value(1));
        const Registry::Handle hidden = parent.Register("both", Value(2));
        {
            const Registry::Handle own = child.Register("both", Value(3));
            EXPECT_EQ(ValueOf(child, "shared"), 1);
            EXPECT_EQ(ValueOf(child, "both"), 3);
            EXPECT_EQ(ValueOf(parent, "both"), 2);
        }
        EXPECT_EQ(ValueOf(child, "both"), 2);
    }

    TEST(NamedRegistryTest, ItselfIsRefusedAsAParent) {
        Registry registry("test");
        LogRecorder log;
        registry.SetParent(&registry);
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"[test]"}), 1u);
        // A registry that took itself would look for an unknown name forever
        EXPECT_EQ(registry.Find("unknown"), nullptr);
    }

}  // namespace BECore::Tests
