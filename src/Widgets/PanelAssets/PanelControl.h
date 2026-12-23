#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>
#include <BECore/Widgets/PanelAssets/PanelAsset.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <cstdint>

namespace BECore {

    /// A panel asset as the control API reads it: what it is called, whether it shows now, which commands its asset names and the asset with the sources it binds
    /// to, so a caller can read the fields it names (`PanelControlSurface`). Running a command is not here
    class IPanelControl {
    public:
        virtual ~IPanelControl() = default;

        /// The config name of the asset (`PoolStringsPanel`), the same text the panel's window is found by
        [[nodiscard]] virtual const String& GetPanelId() const = 0;
        [[nodiscard]] virtual const String& GetPanelTitle() const = 0;
        [[nodiscard]] virtual PanelWindowKind GetWindowKind() const = 0;

        /// True while the panel answers commands: a `Bar` and a `Dialogs` host always do, a window that is fading out does not
        [[nodiscard]] virtual bool IsPanelOpen() const = 0;

        /// The command that shows and hides the panel; empty for a host with no `command`
        [[nodiscard]] virtual const String& GetOpenCommand() const = 0;

        /// Every command id the asset names, its open command among them (`CollectPanelCommands`)
        [[nodiscard]] virtual Span<const String> GetPanelCommands() const = 0;

        /// The last asset that read with no issue; null before the panel has one. Valid until the next reload, so a caller does not keep it past the call
        [[nodiscard]] virtual const PanelAsset* GetPanelAsset() const = 0;

        /// The sources the asset's bindings are read from: the widget's own registry, behind which the global one stands
        [[nodiscard]] virtual const PanelDataSources& GetPanelSources() const = 0;

        /// A control call wrote @p bind of the sources: a panel that draws a field of it takes the value it now reads
        virtual void OnOutsideWrite(StringView /*bind*/) {}
    };

    class PanelControlRegistry;

    /// The registration of a panel; the panel is unregistered when the handle ends. Move-only
    class PanelControlHandle {
    public:
        PanelControlHandle() = default;
        ~PanelControlHandle();

        PanelControlHandle(const PanelControlHandle&) = delete;
        PanelControlHandle& operator=(const PanelControlHandle&) = delete;
        PanelControlHandle(PanelControlHandle&& other) noexcept;
        PanelControlHandle& operator=(PanelControlHandle&& other) noexcept;

        /// Unregisters now (a no-op for an empty handle)
        void Reset();

        [[nodiscard]] explicit operator bool() const {
            return _token != 0;
        }

    private:
        friend class PanelControlRegistry;
        explicit PanelControlHandle(uint64_t token) : _token(token) {}

        uint64_t _token = 0;
    };

    /**
     * @brief The panel assets that are alive and offered by this host, found by the control API
     *
     * Not `EditorPanelRegistry`: that one holds the docked panels a workspace switches; this one holds every kind of window, bars and dialog hosts included, and
     * says what each names. A panel the host does not offer never joins. Main thread only, so it takes no lock.
     */
    class PanelControlRegistry : public Singleton<PanelControlRegistry> {
    public:
        struct Entry {
            IPanelControl* panel = nullptr;
            uint64_t token = 0;
        };

        PanelControlRegistry() = default;

        /// Lists @p panel; it must outlive the handle
        [[nodiscard]] PanelControlHandle Register(IPanelControl& panel);

        /// The panel registered first under @p id (its config name), or null
        [[nodiscard]] IPanelControl* Find(StringView id) const;

        /// Every registration, in the order they were made; valid until one is added or removed
        [[nodiscard]] Span<const Entry> GetEntries() const {
            return {_entries.data(), _entries.size()};
        }

        /// The panels whose asset names @p commandId, in registration order. A panel's own open command is not counted: it is the one that works while the panel is closed
        [[nodiscard]] Vector<IPanelControl*> FindOwners(StringView commandId) const;

    private:
        friend class PanelControlHandle;

        void Unregister(uint64_t token);

        Vector<Entry> _entries;
        uint64_t _nextToken = 1;
    };

}  // namespace BECore
