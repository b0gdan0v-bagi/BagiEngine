#include "ThemeEditorSlot.h"

#include <BECore/Reflection/FieldAttributes.h>
#include <BECore/Reflection/FieldTypeId.h>
#include <EASTL/algorithm.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/ThemeEditor/ThemeEditorPanelModel.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "themeTokens";

        constexpr size_t kTextBytes = 16;
        constexpr size_t kMinRows = 6;
        /// The rows the contrast table below shows before it scrolls (`scrollRows` of the asset)
        constexpr size_t kPairRows = 6;
        /// The separator, the headline, the warning of a failing pair and the table's header
        constexpr size_t kPairTableLines = 4;
        constexpr size_t kNoPairsLines = 1;
        constexpr unsigned char kOpaque = 255;

        /// `#rrggbb`, with the alpha when it is not opaque
        void WriteHex(Span<char> out, const Color& color) {
            if (color.a == kOpaque) {
                ImFormatString(out.data(), out.size(), "#%02x%02x%02x", color.r, color.g, color.b);
            } else {
                ImFormatString(out.data(), out.size(), "#%02x%02x%02x%02x", color.r, color.g, color.b, color.a);
            }
        }

    }  // namespace

    void ThemeEditorSlot::Register() {
        _slot = PanelSlots::GetInstance().Register(kSlotName, [this] { Draw(); });
    }

    void ThemeEditorSlot::RebuildRowsIfStale() {
        const PoolString shown = _model.GetShownTheme();
        if (_rowsRevision == _model.GetRevision() && _rowsTheme == shown) {
            return;
        }
        _rowsRevision = _model.GetRevision();
        _rowsTheme = shown;
        _rows.clear();
        const ThemeDocument& document = _model.GetDocument();
        for (const PoolString token : document.GetAllTokens()) {
            Row& row = _rows.emplace_back();
            row.token = token;
            row.own = document.GetOwnColor(shown, token.ToStringView()).has_value();
            if (const Optional<Color> color = document.GetColor(shown, token.ToStringView())) {
                row.color = *color;
                row.defined = true;
            }
        }
    }

    void ThemeEditorSlot::Draw() {
        RebuildRowsIfStale();
        if (_rows.empty()) {
            ImGui::TextDisabled("This file has no colour token");
            return;
        }
        const float rowHeight = ImGui::GetFrameHeightWithSpacing();
        const float wanted = rowHeight * static_cast<float>(_rows.size() + 1);
        const float room = eastl::max(ImGui::GetContentRegionAvail().y - GetFooterHeight(), rowHeight * static_cast<float>(kMinRows));
        constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY;
        if (!ImGui::BeginTable("##tokens", 2, flags, ImVec2(0.0f, eastl::min(wanted, room)))) {
            return;
        }
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Token", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("#00000000 (default)").x);
        ImGui::TableHeadersRow();
        int id = 0;
        for (const Row& row : _rows) {
            DrawRow(row, id++);
        }
        ImGui::EndTable();
    }

    void ThemeEditorSlot::DrawRow(const Row& row, int id) {
        const StringView token = row.token.ToStringView();
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        Color color = row.color;
        // The editor's own drawer of a `Color`: the swatch, its picker, the channels and the name
        static const FieldAttributes attributes;
        ErasedFieldDrawer* const drawer = FindFieldDrawer(FieldTypeId::Of<Color>(), {});
        if (drawer != nullptr && (*drawer)(FieldDrawerContext{token, id, attributes}, &color)) {
            _model.SetColor(token, color);
        }
        ImGui::TableNextColumn();
        char text[kTextBytes];
        WriteHex(text, row.color);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(row.defined ? text : "none");
        if (!row.own) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", row.defined ? "(default)" : "(no colour)");
            ImGui::SetItemTooltip("The theme does not define this token: editing it defines it here");
        }
    }

    float ThemeEditorSlot::GetFooterHeight() const {
        const ThemeEditorPanelView& view = _model.GetView();
        const size_t lines = !view.pairs.empty() ? kPairTableLines + eastl::min(view.pairs.size(), kPairRows) : kNoPairsLines;
        return static_cast<float>(lines) * ImGui::GetFrameHeightWithSpacing();
    }

}  // namespace BECore
