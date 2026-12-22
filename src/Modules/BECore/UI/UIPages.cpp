#include "UIPages.h"

#include <BECore/UI/UIChoice.h>
#include <Generated/UIPages.gen.hpp>

namespace BECore {

    UIElement* UIPages::FindNamedPage() const {
        const StringView chosen = UIChoice::GetBoundValue(bind);
        if (chosen.empty()) {
            return nullptr;
        }
        for (const auto& child : children) {
            if (child->name.ToStringView() == chosen) {
                return child.Get();
            }
        }
        return nullptr;
    }

    UIElement* UIPages::HideOtherPages() {
        UIElement* const named = FindNamedPage();
        UIElement* shown = named;
        if (!shown) {
            const auto first = std::find_if(children.begin(), children.end(), [](const auto& child) { return child->active.visible; });
            shown = first != children.end() ? first->Get() : nullptr;
        }
        for (const auto& child : children) {
            if (child.Get() != shown) {
                child->active.visible = false;
            }
        }
        return named;
    }

}  // namespace BECore
