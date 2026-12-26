#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UITextPainter.h>
#include <cstdint>

namespace BECore {

    /// What a badge shows: a plain dot, or a pill with the count
    CORE_ENUM(UIBadgeKind, uint8_t, Dot, Count)

    /**
     * @brief A badge over its element: `<component type="UIBadgeComponent" bind="badge.heroes"/>` on a button.
     *
     * The count is `UIVars::CountUnder(bind)`: the variable `bind` and every `bind.*` added up, so a badge set deep shows on each element bound to a prefix of its name,
     * whatever the trees look like. At 0 nothing is drawn. It is drawn over the element and its subtree, centred on the top right corner of the element plus the offset,
     * and fades and moves with the element; a scroll view above the element cuts it like the element itself. It takes no input and no room.
     */
    class UIBadgeComponent : public UIComponent {
        BE_CLASS(UIBadgeComponent)
    public:
        static constexpr float kDotSize = 14.0f;    ///< the diameter of a dot when `size` is 0
        static constexpr float kCountSize = 24.0f;  ///< the height of a count pill when `size` is 0
        static constexpr float kMaxSize = 512.0f;   ///< a larger `size` is cut to this
        static constexpr uint32_t kMaxShown = 99;   ///< a larger count reads `99+`

        UIBadgeComponent() = default;
        ~UIBadgeComponent() override = default;

        BE_REFLECT_FIELD PoolString bind;  ///< the variables counted; empty: no badge
        BE_REFLECT_FIELD UIBadgeKind kind = UIBadgeKind::Dot;
        BE_REFLECT_FIELD UIColor color{220, 50, 50, 255};  ///< the dot or the pill
        BE_REFLECT_FIELD UIColor textColor{255, 255, 255, 255};
        BE_REFLECT_FIELD float size = 0.0f;  ///< UI units: the diameter of a dot, the height of a pill; 0: the default of the kind
        BE_REFLECT_FIELD float offsetX = 0.0f;
        BE_REFLECT_FIELD float offsetY = 0.0f;

        /// The count of `bind` now. The variables are walked again only when one of them changed
        [[nodiscard]] uint32_t GetCount();

        [[nodiscard]] bool DrawsOverSubtree() const override {
            return true;
        }
        void DrawOverSubtree(IRenderer& renderer, UIElement& owner) override;
        void ApplyTheme(UIThemes& themes) override;
        void BindItemTokens(const UIComponent& from, const UIListItemScope& scope) override;

    private:
        UITextPainter _painter;
        String _text;                  ///< what the pill reads for `_textCount`
        PoolString _countedBind;       ///< `bind` when `_count` was taken
        uint64_t _countedVersion = 0;  ///< `UIVars::GetVersion()` when `_count` was taken
        uint32_t _count = 0;
        uint32_t _textCount = 0;  ///< the count `_text` was made for; 0: none
    };

}  // namespace BECore
