#include "SheetLinkComponent.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Edit/PlayEvents.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <Generated/SheetLinkComponent.gen.hpp>
#include <TaskSystem/Task.h>
#include <TaskSystem/TaskManager.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kLinksField = "links";

        /// @p number as a field of a whole number takes it; empty when it has a fraction or is out of range
        [[nodiscard]] Optional<int64_t> WholeNumber(double number) {
            // The bound is exact in a double, and below it every whole value fits
            constexpr double kBound = 9223372036854775808.0;
            if (number != std::floor(number) || number < -kBound || number >= kBound) {
                return std::nullopt;
            }
            return static_cast<int64_t>(number);
        }

    }  // namespace

    void SheetLinkComponent::OnAttached() {
        Subscribe<SheetEvents::SheetChangedEvent, &SheetLinkComponent::OnSheetChanged>(this);
        Subscribe<ScenesRestoredEvent, &SheetLinkComponent::OnScenesRestored>(this);
        Ask();
    }

    void SheetLinkComponent::OnPropertyWritten(StringView field) {
        if (field.empty() || field.starts_with(kLinksField)) {
            Ask();
        }
    }

    void SheetLinkComponent::OnSheetChanged(const SheetEvents::SheetChangedEvent& /*event*/) {
        Ask();
    }

    void SheetLinkComponent::OnScenesRestored(const ScenesRestoredEvent& /*event*/) {
        // The restore put back what the fields held when Play started, which a sheet may have left behind
        Ask();
    }

    void SheetLinkComponent::OnEnabledChanged() {
        if (IsEnabled()) {
            Ask();
        }
    }

    void SheetLinkComponent::Ask() {
        // Not written here: a load is still attaching the node's other components, and an event handler must not run their write hooks
        if (!_pending) {
            _pending = true;
            TaskManager::GetInstance().RunOnMainThread(ApplyLater(IntrusivePtr<SheetLinkComponent>(this)), TaskPriority::Normal, BE_TASK_LABEL("Sheet links"));
        }
    }

    Task<void> SheetLinkComponent::ApplyLater(IntrusivePtr<SheetLinkComponent> self) {
        self->_pending = false;
        // One removed or asleep meanwhile writes nothing; waking asks again
        if (self->TryGetNode() != nullptr && self->IsEnabled()) {
            self->Apply();
        }
        co_return;
    }

    std::expected<SheetLinkComponent::Target, String> SheetLinkComponent::Resolve(const SceneNode& node, const SheetLink& link) {
        const auto row = CoreManager::GetSheets().FindRow(link.value);
        if (!row.has_value()) {
            return std::unexpected(row.error());
        }
        const IntrusivePtr<IComponent> component = node.GetComponent(link.component.ToStringView());
        if (!component) {
            return std::unexpected(Format("the node has no component '{}'", link.component.ToStringView()));
        }
        const auto current = GetProperty(TypedRef::Of(*component), link.field);
        if (!current.has_value()) {
            return std::unexpected(Format("'{}' has no field '{}' to write: {}", link.component.ToStringView(), link.field, current.error().message));
        }
        Target target{component.Get(), *current, {}};
        if (std::holds_alternative<String>(*current)) {
            target.value = FormatSheetValue(**row);
        } else if (std::holds_alternative<double>(*current)) {
            target.value = (*row)->value;
        } else if (std::holds_alternative<bool>(*current)) {
            return std::unexpected(Format("field '{}' of '{}' takes no number", link.field, link.component.ToStringView()));
        } else if (const Optional<int64_t> whole = WholeNumber((*row)->value)) {
            target.value = *whole;
        } else {
            return std::unexpected(Format("field '{}' of '{}' takes a whole number, and '{}' is {}", link.field, link.component.ToStringView(), link.value, (*row)->value));
        }
        return target;
    }

    void SheetLinkComponent::Apply() {
        _warning.clear();
        for (size_t i = 0; i < _links.size(); ++i) {
            const SheetLink& link = _links[i];
            String refused;
            if (const auto target = Resolve(GetNode(), link); !target.has_value()) {
                refused = target.error();
            } else if (target->value != target->current) {
                // Not authoring: a name field takes only a text the pool holds, which never frees what a sheet gave it
                const auto written = SetClientProperty(TypedRef::Of(*target->component), link.field, target->value, false);
                if (written.has_value()) {
                    const StringView path = link.field;
                    target->component->OnPropertyWritten(path.substr(0, path.find_first_of(".[")));
                } else {
                    refused = written.error().message;
                }
            }
            if (!refused.empty()) {
                _warning += Format("{}links[{}]: {}", _warning.empty() ? "" : "; ", i, refused);
            }
        }
    }

    void SheetLinkComponent::ReportProblems(const SceneNode& node, ComponentProblems& problems) const {
        bool resolved = true;
        for (size_t i = 0; i < _links.size(); ++i) {
            if (const auto target = Resolve(node, _links[i]); !target.has_value()) {
                const String place = Format("{}[{}]", kLinksField, i);
                problems.Add(ContentSeverity::Warning, place, target.error());
                resolved = false;
            }
        }
        // A write that the field refused (its range, a readonly one) is known only from the write itself
        if (resolved && !_warning.empty()) {
            problems.Add(ContentSeverity::Warning, kLinksField, _warning);
        }
    }

}  // namespace BECore
