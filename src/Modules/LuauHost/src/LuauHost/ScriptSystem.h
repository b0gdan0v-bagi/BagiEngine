#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scene/SceneSystem.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/Types/Types.h>
#include <Events/EventsByName.h>
#include <LuauHost/LuauRef.h>
#include <LuauHost/LuauVm.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class ComponentScriptObject;
    class IComponent;
    class Scene;
    class ScriptComponent;
    class ScriptRuntime;

    /// The source of the script at the virtual @p path, or why there is none
    [[nodiscard]] std::expected<String, String> ReadScriptSource(StringView path);

    /// The class a chunk gave, shared by the instances of one path and dropped with the last of them
    class ScriptClass final : public RefCountedNonAtomic {
    public:
        ScriptClass(ScriptRuntime& runtime, String path, LuauRef table) : _runtime(runtime), _path(std::move(path)), _table(std::move(table)) {}
        ~ScriptClass() override;

        [[nodiscard]] const String& GetPath() const {
            return _path;
        }

        [[nodiscard]] const LuauRef& GetTable() const {
            return _table;
        }

    private:
        ScriptRuntime& _runtime;
        String _path;
        LuauRef _table;
    };

    /// The running script of one component; it keeps the VM it lives in, so a call in progress survives the death of the scene
    class ScriptInstance final : public RefCountedNonAtomic {
    public:
        ScriptInstance(IntrusivePtr<ScriptRuntime> runtime, ScriptComponent& owner, IntrusivePtr<ScriptClass> scriptClass, LuauRef self, uint32_t id);
        ~ScriptInstance() override;

        [[nodiscard]] std::expected<bool, String> HasMethod(StringView name);
        [[nodiscard]] std::expected<void, String> Call(StringView method);
        [[nodiscard]] std::expected<void, String> Call(StringView method, double argument);

        /// Calls a handler of `self:on` with the instance and the fields of the event
        [[nodiscard]] std::expected<void, String> CallWithEvent(const LuauRef& function, const EventView& event);

        /// `self:on`: `stale_handle` once the instance is closed
        [[nodiscard]] std::expected<void, ScriptError> Subscribe(Optional<ScriptHandle> object, StringView event, LuauRef handler);
        /// Ends the subscriptions for good: no event reaches the instance any more. From a handler too
        void Close();

        [[nodiscard]] const String& GetPath() const {
            return _class->GetPath();
        }

        [[nodiscard]] ScriptComponent& GetOwner() const {
            return _owner;
        }

        /// Which of the frame hooks the instance has; asked once, after `start`
        bool hasUpdate = false;
        bool hasFixedUpdate = false;

    private:
        // First, so destroyed last: the references below are released into its VM
        IntrusivePtr<ScriptRuntime> _runtime;
        IntrusivePtr<ScriptClass> _class;
        LuauRef _self;
        ScriptComponent& _owner;
        uint32_t _id = 0;
        bool _closed = false;
        /// Last, so ended first: its handlers call into the members above
        EventSubscriptions _events;
    };

    /// The VM of one scene's scripts with the host they reach objects through, their classes and the components they asked for
    class ScriptRuntime final : public RefCountedNonAtomic, public ILuauInstanceHost {
    public:
        ScriptRuntime();
        ~ScriptRuntime() override;

        /// A new instance of the script at @p path for @p owner, the class loaded when no instance holds it; the chunk may run here
        [[nodiscard]] std::expected<IntrusivePtr<ScriptInstance>, String> CreateInstance(ScriptComponent& owner, StringView path);

        [[nodiscard]] LuauVm& GetVm() {
            return _vm;
        }

        /// Ends the handles of the components: a held component holds its instance, which holds this
        void ReleaseHandles();

        std::expected<Optional<ScriptHandle>, ScriptError> FindComponent(uint32_t instance, Optional<StringView> path, StringView type) override;
        std::expected<void, ScriptError> Subscribe(uint32_t instance, Optional<ScriptHandle> object, StringView event, LuauRef handler) override;

    private:
        friend class ScriptClass;
        friend class ScriptInstance;

        struct Followed {
            ScriptHandle handle;
            IntrusivePtr<ComponentScriptObject> object;
        };

        /// How many handles are kept before the dead ones are first looked for
        static constexpr size_t kMinPruneSize = 64;

        [[nodiscard]] std::expected<IntrusivePtr<ScriptClass>, String> LoadClassAt(StringView path);
        /// The one handle of @p component
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> HandleOf(IComponent& component);
        void PruneHandles();

        ScriptHost _host;
        LuauVm _vm;
        /// The classes that instances hold, by path
        HashMap<String, ScriptClass*> _classes;
        /// The instances alive, by the number their built-in methods give
        HashMap<uint32_t, ScriptInstance*> _instances;
        HashMap<const IComponent*, Followed> _followed;
        size_t _pruneAt = kMinPruneSize;
        uint32_t _lastInstance = 0;
        /// The names of the last node path, kept so that `find` allocates nothing
        String _segment;
    };

    /// The scripts of one scene
    class ScriptSystem final : public SceneSystem {
    public:
        explicit ScriptSystem(Scene& scene);
        ~ScriptSystem() override;

        [[nodiscard]] ScriptRuntime& GetRuntime() {
            return *_runtime;
        }

    private:
        IntrusivePtr<ScriptRuntime> _runtime;
    };

}  // namespace BECore
