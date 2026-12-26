#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline PanelCatalogEntry Listed(PoolString id, PanelPlace place, uint32_t pin = 0) {
        PanelCatalogEntry entry;
        entry.id = id;
        entry.place = place;
        entry.pin = pin;
        return entry;
    }

    inline Span<const PanelCatalogEntry> AsSpan(const Vector<PanelCatalogEntry>& entries) {
        return {entries.data(), entries.size()};
    }

    /// What the dock shell does with a model: tells it the windows and carries out its orders
    class Screen {
    public:
        struct Window {
            PoolString id;
            bool open = false;
            PanelPlace place = PanelPlace::Bottom;
            bool covered = false;
            bool kept = true;
        };

        explicit Screen(const Vector<PanelCatalogEntry>& panels) {
            for (const PanelCatalogEntry& entry : panels) {
                _windows.push_back(Window{entry.id, false, entry.place});
            }
        }

        [[nodiscard]] Window& At(PoolString id) {
            for (Window& window : _windows) {
                if (window.id == id) {
                    return window;
                }
            }
            ADD_FAILURE() << "no window " << id.CStr();
            return _windows.front();
        }

        [[nodiscard]] bool IsOpen(PoolString id) {
            return At(id).open;
        }

        /// Puts every window where the model has its panel, as a rebuild of the dock after a preset does
        void Dock(const PanelShellModel& model) {
            for (Window& window : _windows) {
                window.place = model.GetPlace(window.id);
            }
        }

        PanelOrders Step(PanelShellModel& model) {
            Vector<PanelSighting> sightings;
            for (const Window& window : _windows) {
                PanelSighting& sighting = sightings.emplace_back();
                sighting.id = window.id;
                sighting.open = window.open;
                if (window.open) {
                    sighting.place = window.place;
                }
                sighting.front = window.open && !window.covered;
                sighting.kept = window.kept;
            }
            const PanelOrders orders = model.Note({sightings.data(), sightings.size()});
            for (const PoolString id : orders.open) {
                At(id).open = true;
                At(id).place = model.GetPlace(id);
            }
            for (const PoolString id : orders.close) {
                At(id).open = false;
            }
            for (const PoolString id : orders.front) {
                At(id).covered = false;
            }
            return orders;
        }

        /// The person, a command or a script opens the panel, at the place the model has for it
        void Open(PanelShellModel& model, PoolString id) {
            At(id).open = true;
            At(id).place = model.GetPlace(id);
            (void)Step(model);
        }

    private:
        Vector<Window> _windows;
    };

    inline Vector<PoolString> Rail(const PanelShellModel& model) {
        return {model.GetRail().begin(), model.GetRail().end()};
    }

}  // namespace BECore::Tests
