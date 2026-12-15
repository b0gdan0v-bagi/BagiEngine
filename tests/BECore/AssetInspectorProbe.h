#pragma once

#include <BECore/Format/Format.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <EASTL/algorithm.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/AssetInspector/AssetInspectorRegistry.h>

namespace BECore::Tests {

    class ProbeInspector;

    /// The requests to open an asset sent while it lives
    class OpenRequestProbe : public SubscriptionHolder {
    public:
        OpenRequestProbe() {
            Subscribe<AssetOpenRequestEvent, &OpenRequestProbe::OnRequest>(this);
        }

        Vector<PoolString> paths;

    private:
        void OnRequest(const AssetOpenRequestEvent& event) {
            paths.push_back(event.path);
        }
    };

    /// The selections the Asset Browser told of while it lives (an empty text is "nothing selected")
    class AssetSelectedProbe : public SubscriptionHolder {
    public:
        AssetSelectedProbe() {
            Subscribe<AssetSelectedEvent, &AssetSelectedProbe::OnSelected>(this);
        }

        Vector<String> paths;

    private:
        void OnSelected(const AssetSelectedEvent& event) {
            paths.push_back(String(event.path.ToStringView()));
        }
    };

    /// The deletes and renames the Asset Browser told of while it lives, each as `old -> new`
    class AssetMovedProbe : public SubscriptionHolder {
    public:
        AssetMovedProbe() {
            Subscribe<AssetMovedEvent, &AssetMovedProbe::OnMoved>(this);
        }

        Vector<String> moves;

    private:
        void OnMoved(const AssetMovedEvent& event) {
            moves.push_back(Format("{} -> {}", event.oldPath.ToStringView(), event.newPath.ToStringView()));
        }
    };

    /// The probe inspectors of one case. It must outlive them
    struct InspectorProbes {
        Vector<ProbeInspector*> alive;  ///< in the order they were made
        int made = 0;
        int destroyed = 0;

        /// The inspector alive for @p path, or null
        [[nodiscard]] ProbeInspector* Find(StringView path) const;
        /// A factory of inspectors that report here
        [[nodiscard]] AssetInspectorFactory Factory();
    };

    /// An inspector that only counts what the host and the widget ask of it
    class ProbeInspector : public IAssetInspector {
    public:
        ProbeInspector(InspectorProbes& probes, const AssetInspectorContext& context) : path(context.path), kind(context.kind), _probes(probes) {
            ++_probes.made;
            _probes.alive.push_back(this);
        }

        ~ProbeInspector() override {
            ++_probes.destroyed;
            _probes.alive.erase(eastl::remove(_probes.alive.begin(), _probes.alive.end(), this), _probes.alive.end());
        }

        void Draw() override {
            ++draws;
        }
        void OnFileChanged() override {
            ++changes;
        }
        [[nodiscard]] bool HasUnsavedEdits() const override {
            return unsaved;
        }
        void OnFocusGained() override {
            ++focuses;
        }
        void OnHidden() override {
            ++hides;
        }
        bool RunCommand(StringView id) override {
            commands.push_back(String(id));
            return takesCommands;
        }
        [[nodiscard]] bool TakeFileWritten() override {
            return eastl::exchange(written, false);
        }

        const PoolString path;
        const AssetKind kind;
        int draws = 0;
        int changes = 0;
        int focuses = 0;
        int hides = 0;
        Vector<String> commands;
        bool takesCommands = false;
        bool unsaved = false;
        bool written = false;

    private:
        InspectorProbes& _probes;
    };

    inline ProbeInspector* InspectorProbes::Find(StringView path) const {
        for (ProbeInspector* const probe : alive) {
            if (probe->path.ToStringView() == path) {
                return probe;
            }
        }
        return nullptr;
    }

    inline AssetInspectorFactory InspectorProbes::Factory() {
        return [this](const AssetInspectorContext& context) -> UniquePtr<IAssetInspector> { return MakeUnique<ProbeInspector>(*this, context); };
    }

}  // namespace BECore::Tests
