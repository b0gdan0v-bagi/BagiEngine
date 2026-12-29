#include <Widgets/EditorLayout/SingleRegistry.h>
#include <gtest/gtest.h>
#include <utility>

namespace BECore::Tests {

    namespace {

        class NumberRegistry : public SingleRegistry<NumberRegistry, int> {
        public:
            static constexpr StringView kReplacedWarning = "[SingleRegistryTest] registered again";

            NumberRegistry() = default;
        };

        using NumberHandle = RegistrationHandle<NumberRegistry>;

        class SingleRegistryTest : public testing::Test {
        protected:
            void TearDown() override {
                NumberRegistry::DestroyInstance();
            }

            int _first = 1;
            int _second = 2;
        };

    }  // namespace

    TEST_F(SingleRegistryTest, ASecondRegistrationReplacesAndTheFirstHandleRemovesNothing) {
        NumberRegistry& registry = NumberRegistry::GetInstance();
        NumberHandle first = registry.Register(_first);
        const NumberHandle second = registry.Register(_second);
        EXPECT_EQ(registry.Get(), &_second);

        first.Reset();
        EXPECT_EQ(registry.Get(), &_second);
    }

    TEST_F(SingleRegistryTest, AMovedHandleUnregistersOnce) {
        NumberRegistry& registry = NumberRegistry::GetInstance();
        NumberHandle handle = registry.Register(_first);
        NumberHandle moved = std::move(handle);
        EXPECT_FALSE(handle);
        handle.Reset();
        EXPECT_EQ(registry.Get(), &_first);

        moved = NumberHandle();
        EXPECT_EQ(registry.Get(), nullptr);
    }

    TEST_F(SingleRegistryTest, AHandleThatOutlivesTheRegistryDoesNothing) {
        NumberHandle handle = NumberRegistry::GetInstance().Register(_first);
        NumberRegistry::DestroyInstance();

        handle.Reset();
        EXPECT_FALSE(NumberRegistry::IsInstanceCreated());
    }

}  // namespace BECore::Tests
