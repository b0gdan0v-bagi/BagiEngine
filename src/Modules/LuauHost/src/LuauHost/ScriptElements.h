#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Scripting/ScriptHost.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class SceneNode;
    class ScriptElementObject;
    class UICanvasComponent;
    class UIComponent;
    class UIElement;

    /**
     * @brief The UI elements of canvases, and their components, as the scripts of a scene hold them (CLAUDE.md, "UI elements by name")
     *
     * One handle per object for as long as it is followed, so that the script values compare equal. What has left its canvas is
     * detached by a later hand out, or by Clear().
     */
    class ScriptElements {
    public:
        explicit ScriptElements(ScriptHost& host);
        ~ScriptElements();

        ScriptElements(const ScriptElements&) = delete;
        ScriptElements& operator=(const ScriptElements&) = delete;

        /// The first element named @p name of the canvas of @p node, which is in its scene; empty for no canvas and for no such element. The name is not interned
        [[nodiscard]] std::expected<Optional<ScriptHandle>, ScriptError> Find(SceneNode& node, StringView name);

        /// The component @p type of the element behind @p element, a handle Find() gave; empty for none
        [[nodiscard]] std::expected<Optional<ScriptHandle>, ScriptError> ComponentOf(ScriptHandle element, StringView type);

        /// Detaches every handle
        void Clear();

    private:
        struct Followed {
            ScriptHandle handle;
            IntrusivePtr<ScriptElementObject> object;
        };

        /// How many handles are kept before the dead ones are first looked for
        static constexpr size_t kMinPruneSize = 64;

        /// The one handle of @p key: @p element of @p canvas, or its @p component when one is given
        [[nodiscard]] std::expected<ScriptHandle, ScriptError> HandleOf(const RefCounted& key, UICanvasComponent& canvas, UIElement& element, UIComponent* component);
        void Prune();

        ScriptHost& _host;
        /// By the element or the component, which its entry holds
        HashMap<const RefCounted*, Followed> _followed;
        /// The entries of elements by the slot of their handle, for `component`
        HashMap<uint32_t, ScriptElementObject*> _elementsBySlot;
        size_t _pruneAt = kMinPruneSize;
    };

}  // namespace BECore
