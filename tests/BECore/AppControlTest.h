#pragma once

#include <Apps/IApp.h>
#include <Apps/IControllableApp.h>
#include <BECore/Random/Rng.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <cstdint>

namespace BECore {
    class SceneNode;
}

namespace BECore::Tests {

    /// What FakeControllableGame::Report returns: an object whose fields are not in key order, so the order a result is shown in is visible
    struct CounterReport {
        BE_CLASS(CounterReport)

        BE_REFLECT_FIELD int32_t total = 0;
        BE_REFLECT_FIELD String label;
    };

    /**
     * @brief A game that a controller can drive: a counter with one action, "inc".
     *
     * State {"counter"}, actions [{"type": "inc"}], the outcome of "inc" {"counter"}, Reset takes {"start"}, SetState takes {"counter"}. It derives
     * from IApp first and from IControllableApp second, which the reflection generator allows (it reads the first base).
     * Reflected so AppManager::Initialize() creates it through AbstractFactory<IApp> (see AppControlTest.cpp).
     */
    class FakeControllableGame : public IApp, public IControllableApp {
        BE_CLASS(FakeControllableGame)
    public:
        FakeControllableGame() = default;
        ~FakeControllableGame() override = default;

        PoolString GetName() const override;
        PoolString GetSceneName() const override;
        void Start() override;
        void Stop() override;
        void Reset() override;
        IControllableApp* AsControllable() override;
#if BE_WITH_EDITOR
        void RegisterEditorTools(AppEditorTools& tools) override;
#endif

        std::expected<void, ControlError> WriteState(JsonWriter& writer) const override;
        std::expected<void, ControlError> WriteActions(JsonWriter& writer) const override;
        std::expected<void, ControlError> PerformAction(JsonView action, JsonWriter& outcome) override;
        std::expected<void, ControlError> Reset(JsonView options) override;
        std::expected<void, ControlError> SetState(JsonView state) override;
        bool IsReplayable() const override;
        uint64_t GetStateVersion() const override;
        bool SaveRunState(ISerializer& serializer) override;
        bool LoadRunState(IDeserializer& deserializer) override;

        /// Adds @p amount to the counter and moves the version: the reflected method the editor's App panel calls in its test
        BE_FUNCTION void AddToCounter(int32_t amount);

        /// A method that answers an object
        BE_FUNCTION CounterReport Report(int32_t scale) const;

        int counter = 0;
        uint64_t version = 0;
        int plainResetCalls = 0;  // IApp::Reset() calls
        int startCalls = 0;
        int stopCalls = 0;
        PoolString sceneName;  // what GetSceneName() answers; empty for a test without a scene manager
        bool replayable = false;

        bool keepsRunState = false;  // has the state dump hook: `counter` and `rng` are then what a dump holds of the app
        Rng rng;

        /// With `failWrites` the writing forms write half a value and fail (AppControlWriterTest.cpp); with `rawState` not empty `WriteState` writes
        /// that text as the state (one JSON value), for a state with numbers and escapes the counter cannot make
        bool failWrites = false;
        bool silentAction = false;  // `PerformAction` accepts and writes no outcome: a game that breaks the contract
        String rawState;
        mutable int writeStateCalls = 0;
        mutable int writeActionsCalls = 0;
#if BE_WITH_EDITOR
        /// What RegisterEditorTools() does; a test sets it before the game becomes active
        MoveOnlyFunction<void(AppEditorTools&)> editorTools;
#endif
    };

    /// A game that cannot be controlled from outside: it counts the IApp::Reset() calls
    class FakePlainGame : public IApp {
        BE_CLASS(FakePlainGame)
    public:
        FakePlainGame() = default;
        ~FakePlainGame() override = default;

        PoolString GetName() const override;
        PoolString GetSceneName() const override;
        void Start() override;
        void Stop() override;
        void Reset() override;

        /// What the game does as it stops, for a test of what it finds then
        MoveOnlyFunction<void()> onStop;
        int resetCalls = 0;
        int startCalls = 0;
        PoolString sceneName;  // as FakeControllableGame::sceneName
    };

    /// The reflected method with a link to a node, for the editor's App panel. Abstract, so no factory of apps lists it: a test derives the game
    class FakeLinkGame : public IApp {
        BE_CLASS(FakeLinkGame)
    public:
        PoolString GetName() const override = 0;

        BE_FUNCTION SceneNode* Echo(SceneNode* node) {
            return node;
        }
    };

}  // namespace BECore::Tests
