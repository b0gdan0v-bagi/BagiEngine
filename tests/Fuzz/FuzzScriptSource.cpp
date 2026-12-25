#include <BECore/Control/ControlRoots.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/UI/UIVars.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <Fuzz/FuzzTargets.h>
#include <LuauHost/LuauVm.h>
#include <LuauHost/ScriptDeclarations.h>

namespace BECore::Fuzz {

    namespace {

        /// Small, so that a runaway input ends soon: a step may hide native work that the memory cap alone bounds. The time limits are off, for a verdict that does
        /// not depend on the machine
        constexpr LuauLimits kLimits{.callSteps = 2000, .callMilliseconds = 0.0, .frameSteps = 0, .frameMilliseconds = 0.0, .memoryBytes = size_t{2} * 1024 * 1024};
        /// What a VM may hold over its cap after a collection: the compiled chunk and what the binding made while the cap was off
        constexpr size_t kHeldOverCap = size_t{4} * 1024 * 1024;
        constexpr size_t kMaxHandlers = 8;
        constexpr uint32_t kInstance = 1;
        constexpr double kFrameSeconds = 1.0 / 60.0;

        /// A failure of the VM has a message
        template <typename T>
        bool Succeeded(const std::expected<T, String>& result) {
            if (result.has_value()) {
                return true;
            }
            FUZZ_CHECK(!result.error().empty());
            return false;
        }

        /// What `self:component`, `self:find`, `self:on`, `self:listen` and `self:emit` reach: the roots by name, a `TransformComponent` as the object with a `y`,
        /// handlers of events that are only kept, listeners that are called
        class ProbeInstances final : public ILuauInstanceHost {
        public:
            explicit ProbeInstances(IScriptHost& host) : _host(host) {}

            std::expected<Optional<ScriptHandle>, ScriptError> FindComponent(uint32_t /*instance*/, Optional<StringView> /*path*/, StringView type, Optional<StringView> /*script*/) override {
                const auto root = _host.Root(type == "TransformComponent" ? StringView("math") : type);
                return root ? Optional<ScriptHandle>(*root) : Optional<ScriptHandle>();
            }

            std::expected<void, ScriptError> Subscribe(uint32_t /*instance*/, Optional<ScriptHandle> /*object*/, StringView /*event*/, LuauRef handler) override {
                return Keep(_handlers, std::move(handler));
            }

            std::expected<void, ScriptError> Listen(uint32_t /*instance*/, StringView /*name*/, LuauRef handler) override {
                return Keep(_listeners, std::move(handler));
            }

            /// Every listener is called with what was sent, whatever the name: one that emits again ends at the depth of the VM
            std::expected<void, ScriptError> Emit(uint32_t /*instance*/, StringView /*name*/, LuauArguments arguments) override {
                for (size_t i = 0; _self && i < _listeners.size() && _vm->GetTrippedLimit() == LuauLimit::None; ++i) {
                    Succeeded(_vm->CallWithArguments(_listeners[i], _self, arguments));
                }
                return {};
            }

            /// Keeps the instance the listeners are called on
            const LuauRef& Adopt(LuauVm& vm, LuauRef self) {
                _vm = &vm;
                _self = std::move(self);
                return _self;
            }

            /// Before the VM dies: a handler is a reference into it
            void Release() {
                _self.Reset();
                _handlers.clear();
                _listeners.clear();
            }

        private:
            static std::expected<void, ScriptError> Keep(Vector<LuauRef>& kept, LuauRef handler) {
                if (kept.size() >= kMaxHandlers) {
                    return std::unexpected(ScriptError{ScriptStatus::limit_exceeded, "too many subscriptions"});
                }
                // The room is all there at once: a listener may add one while another is called by reference
                kept.reserve(kMaxHandlers);
                kept.push_back(std::move(handler));
                return {};
            }

            IScriptHost& _host;
            LuauVm* _vm = nullptr;
            LuauRef _self;
            Vector<LuauRef> _handlers;
            Vector<LuauRef> _listeners;
        };

        bool Has(LuauVm& vm, const LuauRef& instance, StringView method) {
            const auto has = vm.HasMethod(instance, method);
            return Succeeded(has) && *has;
        }

        /// What a `ScriptComponent` does with a script file: the class, an instance, its hooks and a reload's `save` and `restore`
        void RunScript(LuauVm& vm, ProbeInstances& instances, StringView source) {
            const auto scriptClass = vm.LoadClass("fuzz", source);
            if (!Succeeded(scriptClass)) {
                return;
            }
            auto made = vm.NewInstance(*scriptClass, kInstance);
            if (!Succeeded(made)) {
                return;
            }
            const LuauRef& instance = instances.Adopt(vm, std::move(*made));
            if (Has(vm, instance, "start")) {
                Succeeded(vm.CallMethod(instance, "start"));
            }
            if (Has(vm, instance, "update")) {
                Succeeded(vm.CallMethod(instance, "update", kFrameSeconds));
            }
            if (!Has(vm, instance, "save")) {
                return;
            }
            const auto state = vm.CallForValue(instance, "save");
            if (Succeeded(state) && *state && Has(vm, instance, "restore")) {
                Succeeded(vm.CallMethod(instance, "restore", *state));
            }
        }

        /// What the editor does with a script file that does not run: its declarations are read, and what is read holds its bounds
        void ReadDeclarations(StringView source) {
            const ScriptDeclarationSet declared = ParseScriptDeclarations(source);
            FUZZ_CHECK(declared.fields.size() <= kMaxScriptFields);
            FUZZ_CHECK(declared.parsed || declared.fields.empty());
            for (const ScriptFieldDecl& field : declared.fields) {
                FUZZ_CHECK(field.defaultValue.index() == static_cast<size_t>(field.type));
                FUZZ_CHECK(field.name != kScriptUnusedName.data());
            }
            for (const ScriptFieldProblem& problem : declared.problems) {
                FUZZ_CHECK(problem.line >= 1 && !problem.message.empty());
            }
        }

    }  // namespace

    void FuzzScriptSource(const uint8_t* data, size_t size) {
        ProbeState state = MakeFilledProbe();
        ProbeCalls calls;
        ProbeScript script;
        ControlRoots roots;
        roots.Register("probe", ControlRoot{[&state] { return MakeProbeRef(state); }, false});
        roots.Register("calls", ControlRoot{[&calls] { return MakeProbeRef(calls); }, false});
        roots.Register("math", ControlRoot{[&script] { return MakeProbeRef(script); }, false});
        ScriptHost host(roots);
        ProbeInstances instances(host);

        LuauVm vm(host, &instances, kLimits);
        // Luau seeds it from the clock and an address: the same input has to do the same twice
        FUZZ_CHECK(vm.Run("seed", "math.randomseed(1)").has_value());

        const StringView source = size == 0 ? StringView() : StringView(reinterpret_cast<const char*>(data), size);
        ReadDeclarations(source);
        RunScript(vm, instances, source);

        // Whatever the input did, the VM serves the next chunk (one that allocates nothing: the input may hold the cap) and holds about its cap at most
        FUZZ_CHECK(vm.Run("after", "local total = 0 for i = 1, 8 do total += i end").has_value());
        vm.CollectGarbage();
        FUZZ_CHECK(vm.GetMemoryStats().liveBytes <= kLimits.memoryBytes + kHeldOverCap);
        instances.Release();
        CoreManager::GetUIVars().Clear();
        CoreManager::GetScriptStore().Clear();  // it is the process's: the next input starts with an empty one
    }

}  // namespace BECore::Fuzz
