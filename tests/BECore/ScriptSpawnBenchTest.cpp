// Disabled benchmark of `self:spawn`, `self:clone` and `node:remove` (`.claude/rules/perf-project.md`): handlers that make or remove a batch of nodes among a
// few thousand that stay alive. A line per operation and batch, every number per node: `ns` and `allocs` of a spawn or a clone are those of the call,
// those of a removal are what the frame that takes the nodes out costs over a frame with nothing to remove, the call included.

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/AllocCheck.h>
#include <Events/InputEvents.h>
#include <LuauHost/LuauLimits.h>
#include <LuauHost/ScriptSystem.h>
#include <chrono>
#include <gtest/gtest.h>
#include <iostream>

namespace BECore::Tests {

    namespace {

        constexpr int kAlive = 3000;
        constexpr int kRounds = 10;
        constexpr Array<int, 2> kBatches = {100, 1000};

        class ScriptSpawnBenchTest : public ScriptSceneTest {
        protected:
            ScriptSpawnBenchTest() : ScriptSceneTest("script_spawn_bench") {}

            struct Cost {
                double ns = std::numeric_limits<double>::max();
                AllocCount allocations{};
            };

            void SetUp() override {
                ScriptSceneTest::SetUp();
                FileSystem& files = CoreManager::GetFileSystem();
                _engineLayers = files.GetMountLayers(MountPoints::config);
                MakeDirectory(_dir / "config");
                MakeDirectory(_dir / "config" / "nodes");
                ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
            }

            void TearDown() override {
                FileSystem& files = CoreManager::GetFileSystem();
                files.Unmount(MountPoints::config);
                for (const Path& layer : _engineLayers) {
                    EXPECT_TRUE(files.Mount(MountPoints::config, layer));
                }
                ScriptSceneTest::TearDown();
            }

            /// The fastest of the rounds of @p body, with what one of them allocated; @p prepare and @p restore run around each, not measured
            template <typename TPrepare, typename TBody, typename TRestore>
            static Cost Measure(TPrepare&& prepare, TBody&& body, TRestore&& restore) {
                Cost cost;
                for (int round = 0; round < kRounds; ++round) {
                    FrameArena::Advance();
                    prepare();
                    const auto start = std::chrono::steady_clock::now();
                    cost.allocations = CountAllocations(body);
                    cost.ns = std::min(cost.ns, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count());
                    restore();
                }
                return cost;
            }

            static void Print(const char* operation, int batch, double ns, uint64_t allocations, uint64_t bytes) {
                std::cout << Format("ScriptSpawnBench op={} batch={} alive={} ns={:.0f} allocs={:.2f} bytes={:.0f}", operation, batch, kAlive, ns / batch, static_cast<double>(allocations) / batch,
                                    static_cast<double>(bytes) / batch)
                                 .c_str()
                          << std::endl;
            }

            static void Ask(const char* action, int count) {
                InputEvents::ActionEvent::Emit(PoolString::Intern(StringView(action)), PoolString::Intern(StringView(Format("{}", count))));
            }

        private:
            Vector<Path> _engineLayers;
        };

    }  // namespace

    /// Run by hand: `BagiEngineTests --gtest_also_run_disabled_tests --gtest_filter=ScriptSpawnBenchTest.DISABLED_*`, times in macos-release, counts in macos-profile
    TEST_F(ScriptSpawnBenchTest, DISABLED_SpawnCloneAndRemove) {
        WriteFile(_dir / "config" / "nodes" / "BenchBullet.xml",
                  Format(R"(<node contentVersion="{}" name="Bullet"><components><component type="TransformComponent"/><component type="ScriptComponent" script="{}"/></components></node>)",
                         kContentVersion, VirtualPath("still.luau")));
        // An updating component, so that a removal pays for its place in the update list
        WriteScript("still.luau", "function S:update(dt) end");
        WriteScript("bench.luau", R"(
local made = {}
function S:start()
    self:on("ActionEvent", function(_, event)
        local count = tonumber(event.value)
        if event.action == "Spawn" then
            for _ = 1, count do made[#made + 1] = self:spawn("nodes/BenchBullet", "") end
        elseif event.action == "Clone" then
            for _ = 1, count do made[#made + 1] = self:clone("Template", "") end
        elseif event.action == "CloneId" then
            for _ = 1, count do made[#made + 1] = self:clone("Marked", "") end
        else
            for _ = 1, count do table.remove(made):remove() end
        end
    end)
end)");
        // `Marked` has an id, so each copy of it takes a free one
        Load(Format(R"({0}<node name="Template"><components><component type="TransformComponent"/><component type="ScriptComponent" script="{1}"/></components></node>)"
                    R"(<node name="Marked" refId="enemy"><components><component type="TransformComponent"/><component type="ScriptComponent" script="{1}"/></components></node>)",
                    ScriptNode("Actor", "bench.luau"), VirtualPath("still.luau")));
        Frame();
        ScriptRuntime& runtime = Require(Root().TryGetScene()).GetOrMakeSystem<ScriptSystem>().GetRuntime();
        runtime.GetVm().SetLimits(LuauLimits{.callSteps = 0, .callMilliseconds = 0.0, .frameSteps = 0, .frameMilliseconds = 0.0, .memoryBytes = 0, .spawnedNodes = 0, .frameSpawns = 0});
        Ask("Spawn", kAlive);
        Frame();
        ASSERT_EQ(Script("Actor")._error, "");

        for (const int batch : kBatches) {
            const auto nothing = [] {};
            const auto takeBack = [this, batch] {
                Ask("Remove", batch);
                Frame();
            };
            const Cost spawn = Measure(nothing, [batch] { Ask("Spawn", batch); }, takeBack);
            Print("spawn", batch, spawn.ns, spawn.allocations.count, spawn.allocations.bytes);
            const Cost clone = Measure(nothing, [batch] { Ask("Clone", batch); }, takeBack);
            Print("clone", batch, clone.ns, clone.allocations.count, clone.allocations.bytes);
            const Cost cloneId = Measure(nothing, [batch] { Ask("CloneId", batch); }, takeBack);
            Print("cloneId", batch, cloneId.ns, cloneId.allocations.count, cloneId.allocations.bytes);

            const auto makeBatch = [this, batch] {
                Ask("Spawn", batch);
                Frame();
            };
            const Cost still = Measure(nothing, [this] { Frame(); }, nothing);
            const Cost remove = Measure(
                makeBatch,
                [this, batch] {
                    Ask("Remove", batch);
                    Frame();
                },
                nothing);
            Print("remove", batch, remove.ns - still.ns, remove.allocations.count - still.allocations.count, remove.allocations.bytes - still.allocations.bytes);
        }
        EXPECT_EQ(Script("Actor")._error, "");
    }

}  // namespace BECore::Tests
