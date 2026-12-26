#include "ScriptMessages.h"

namespace BECore {

    IntrusivePtr<ScriptListener> ScriptMessages::Listen(ScriptInstance& instance, StringView name, LuauRef function) {
        IntrusivePtr<ScriptListener> listener = New<ScriptListener>(instance, name, std::move(function));
        auto found = _listeners.find(name);
        if (found == _listeners.end()) {
            found = _listeners.emplace(String(name), Vector<IntrusivePtr<ScriptListener>>()).first;
        }
        found->second.push_back(listener);
        return listener;
    }

    void ScriptMessages::Drop(ScriptListener& listener) {
        listener.instance = nullptr;
        const auto found = _listeners.find(listener.name);
        if (found == _listeners.end()) {
            return;
        }
        Vector<IntrusivePtr<ScriptListener>>& named = found->second;
        named.erase(eastl::remove_if(named.begin(), named.end(), [&listener](const IntrusivePtr<ScriptListener>& held) { return held.Get() == &listener; }), named.end());
        if (named.empty()) {
            _listeners.erase(found);
        }
    }

    void ScriptMessages::Deliver(StringView name, FunctionRef<bool(const ScriptListener&)> deliver) {
        const auto found = _listeners.find(name);
        if (found == _listeners.end()) {
            return;
        }
        const size_t base = _delivering.size();
        for (const IntrusivePtr<ScriptListener>& listener : found->second) {
            _delivering.push_back(listener);
        }
        const size_t end = _delivering.size();
        for (size_t i = base; i < end; ++i) {
            // A copy: a nested delivery may move the array
            const IntrusivePtr<ScriptListener> listener = _delivering[i];
            if (listener->instance != nullptr && !deliver(*listener)) {
                break;
            }
        }
        _delivering.resize(base);
    }

}  // namespace BECore
