// The trims of the resource cache under random operations: resources that keep one another, outside handles that come and go, budgets that change. The
// single cases are in ResourceTrimChainTest.cpp; here the invariants hold after every step of a seeded sequence.

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Common/AssetProbe.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/SeededSequence.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint64_t kSeeds[] = {1, 7, 42, 1234, 99991};
        constexpr size_t kStepsPerSeed = 600;
        constexpr uint64_t kMegabyte = 1024 * 1024;
        constexpr uint64_t kSizes[] = {1, kMegabyte / 2, kMegabyte, 3 * kMegabyte};
        constexpr uint32_t kBudgetsMB[] = {0, 1, 2, 4};
        constexpr size_t kPaths = 6;
        constexpr size_t kMaxHandles = 4;

        /// What the test knows of a resource it stored
        struct Stored {
            PoolString path;
            IResource* resource = nullptr;  // dangles once death has an entry
            int holds = -1;                 // the index of the resource it keeps
            UniquePtr<ProbeDeaths> death;

            [[nodiscard]] bool IsAlive() const {
                return death->at.empty();
            }
        };

        struct Handle {
            size_t index = 0;
            IntrusivePtr<IResource> resource;
        };

        /// What the sequences have to reach
        struct Reached {
            size_t overBudgetHolder = 0;  // a trim with a resource alone over the budget that keeps another
            size_t heldOverBudget = 0;    // a trim that left more than the budget, all of it held
            size_t managerDeaths = 0;
        };

        class Sequence {
        public:
            Sequence(uint64_t seed, const IntrusivePtr<RecordingRenderer>& renderer, Reached& reached) : _random(seed), _renderer(renderer), _reached(reached) {}

            void Step() {
                switch (_random.Below(10)) {
                    case 0:
                    case 1:
                    case 2:
                        Store();
                        break;
                    case 3:
                        Take();
                        break;
                    case 4:
                        GiveBack();
                        break;
                    case 5:
                        Budget();
                        break;
                    case 6:
                    case 7:
                        Update();
                        break;
                    case 8:
                        Trim();
                        break;
                    default:
                        Evict();
                        break;
                }
                Check();
            }

            [[nodiscard]] const String& Steps() const {
                return _steps;
            }

        private:
            static PoolString PathOf(size_t index) {
                return PoolString::Intern(Format("sequence/{}", index));
            }

            void Note(StringView step) {
                _steps.append(step.data(), step.size());
                _steps.push_back('\n');
            }

            /// The index of the resource the cache holds under @p path, -1 for none
            [[nodiscard]] int CachedAt(PoolString path) const {
                for (size_t i = 0; i < _stored.size(); ++i) {
                    if (_stored[i].path == path && _stored[i].IsAlive() && _manager.GetCache().Holds(path, _stored[i].resource)) {
                        return static_cast<int>(i);
                    }
                }
                return -1;
            }

            /// Every resource an outside handle reaches, through what each keeps
            [[nodiscard]] Vector<size_t> ReachedByHandles() const {
                Vector<size_t> reached;
                for (const Handle& handle : _handles) {
                    for (int i = static_cast<int>(handle.index); i >= 0; i = _stored[i].holds) {
                        reached.push_back(static_cast<size_t>(i));
                    }
                }
                return reached;
            }

            /// Runs a call of the manager: what dies in it must have died after a GPU wait of that call, and what a handle reaches stays cached
            template <typename TCall>
            void InManager(TCall&& call, bool mayDropHeld = false) {
                Vector<size_t> alive;
                for (size_t i = 0; i < _stored.size(); ++i) {
                    if (_stored[i].IsAlive()) {
                        alive.push_back(i);
                    }
                }
                Vector<size_t> heldAndCached;
                for (const size_t i : ReachedByHandles()) {
                    if (_manager.GetCache().Holds(_stored[i].path, _stored[i].resource)) {
                        heldAndCached.push_back(i);
                    }
                }
                const uint32_t waits = _renderer->waitIdleCalls;

                call();

                for (const size_t i : alive) {
                    if (!_stored[i].IsAlive()) {
                        ++_reached.managerDeaths;
                        EXPECT_GT(_stored[i].death->at.front(), waits) << "resource " << i << " died with no GPU wait before it";
                    }
                }
                if (!mayDropHeld) {
                    for (const size_t i : heldAndCached) {
                        EXPECT_TRUE(_manager.GetCache().Holds(_stored[i].path, _stored[i].resource)) << "resource " << i << " is held and left the cache";
                    }
                }
            }

            void Store() {
                const PoolString path = PathOf(_random.Below(kPaths));
                const uint64_t bytes = _random.Pick(kSizes);
                const size_t index = _stored.size();
                Stored stored{path, nullptr, -1, MakeUnique<ProbeDeaths>()};
                stored.death->clock = &_renderer->waitIdleCalls;
                IntrusivePtr<ProbeResource> resource = New<ProbeResource>(path, ResourceState::Loaded, bytes, stored.death.get());
                stored.resource = resource.Get();

                // What it keeps is taken from the cache or from a handle: nothing else still has a resource
                if (_random.Chance(1, 2)) {
                    stored.holds = CachedAt(PathOf(_random.Below(kPaths)));
                    if (stored.holds >= 0) {
                        resource->holds = _manager.GetCache().Get(_stored[stored.holds].path);
                    } else if (!_handles.empty()) {
                        const Handle& handle = _random.Pick(_handles);
                        stored.holds = static_cast<int>(handle.index);
                        resource->holds = handle.resource;
                    }
                }
                const bool keep = _random.Chance(1, 4) && _handles.size() < kMaxHandles;
                Note(Format("store {} at {}, {} bytes, keeps {}, {}", index, path.ToStringView(), bytes, stored.holds, keep ? "with a handle" : "no handle"));
                _stored.push_back(std::move(stored));
                if (keep) {
                    _handles.push_back({index, resource});
                }
                // A replaced resource may be held and leaves the cache all the same
                InManager([&] { _manager.Replace(path, std::move(resource)); }, true);
                _trimDue = true;
            }

            void Take() {
                const PoolString path = PathOf(_random.Below(kPaths));
                const int index = CachedAt(path);
                if (index < 0 || _handles.size() >= kMaxHandles) {
                    return;
                }
                Note(Format("take a handle of {}", index));
                _handles.push_back({static_cast<size_t>(index), _manager.GetCache().Get(path)});
            }

            void GiveBack() {
                if (_handles.empty()) {
                    return;
                }
                const size_t at = _random.Below(_handles.size());
                Note(Format("give back a handle of {}", _handles[at].index));
                _handles.erase(_handles.begin() + at);
            }

            void Budget() {
                AssetSettings settings = _manager.GetSettings();
                settings._budgetMB = _random.Pick(kBudgetsMB);
                Note(Format("budget of {} MB", settings._budgetMB));
                _manager.SetSettings(settings);
                _trimDue = true;
            }

            void Update() {
                Note("update");
                const uint64_t budget = _manager.GetBudgetBytes();
                // Without a store or new settings the manager does not walk the cache, and a handle given back frees nothing yet
                const bool trims = _trimDue && budget != 0;
                if (trims) {
                    _manager.GetCache().ForEach([&](PoolString, IResource& resource) {
                        if (resource.GetMemoryUsage() > budget && static_cast<ProbeResource&>(resource).holds) {
                            ++_reached.overBudgetHolder;
                        }
                    });
                }
                InManager([&] { _manager.Update(); });
                _trimDue = false;
                if (!trims || _manager.GetCache().GetTotalMemoryUsage() <= budget) {
                    return;
                }
                ++_reached.heldOverBudget;
                _manager.GetCache().ForEach(
                    [&](PoolString path, IResource& resource) { EXPECT_GT(resource.GetRefCount(), 1u) << path.ToStringView().data() << " is unheld and stays over the budget"; });
            }

            void Trim() {
                Note("trim the cache");
                InManager([&] { _manager.TrimCache(); });
                _manager.GetCache().ForEach(
                    [&](PoolString path, IResource& resource) { EXPECT_GT(resource.GetRefCount(), 1u) << path.ToStringView().data() << " is unheld and stays after TrimCache"; });
            }

            void Evict() {
                const PoolString path = PathOf(_random.Below(kPaths));
                Note(Format("evict {}", path.ToStringView()));
                InManager([&] { _manager.Evict(path.ToStringView()); }, true);
                EXPECT_FALSE(_manager.GetCache().Contains(path));
            }

            void Check() {
                for (const size_t i : ReachedByHandles()) {
                    EXPECT_TRUE(_stored[i].IsAlive()) << "resource " << i << " is held and died";
                }
            }

            SeededSequence _random;
            IntrusivePtr<RecordingRenderer> _renderer;
            Reached& _reached;
            Vector<Stored> _stored;  // before the manager and the handles, whose resources write into it
            ResourceManager _manager;
            Vector<Handle> _handles;
            bool _trimDue = false;  // a store or new settings since the last Update()
            String _steps;
        };

    }  // namespace

    class ResourceTrimSequenceTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            CoreManager::GetRendererManager().SetRenderer({});
        }

        IntrusivePtr<RecordingRenderer> _renderer = New<RecordingRenderer>();
    };

    TEST_F(ResourceTrimSequenceTest, AnyOrderOfStoresHandlesAndTrimsKeepsTheBudgetAndWhatIsHeld) {
        Reached reached;
        for (const uint64_t seed : kSeeds) {
            Sequence sequence(seed, _renderer, reached);
            for (size_t step = 0; step < kStepsPerSeed; ++step) {
                sequence.Step();
                if (HasFailure()) {
                    FAIL() << "seed " << seed << ", step " << step << ", the steps:\n" << sequence.Steps().c_str();
                }
            }
        }
        EXPECT_GT(reached.overBudgetHolder, 0u);
        EXPECT_GT(reached.heldOverBudget, 0u);
        EXPECT_GT(reached.managerDeaths, 0u);
    }

}  // namespace BECore::Tests
