#include "WorldPiecesSection.h"

#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <EASTL/algorithm.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/SceneEditor/WorldPieceEdit.h>
#include <imgui.h>

namespace BECore {

    namespace {

        // A world may have thousands of pieces: the list scrolls, so that the fields below it stay near
        constexpr size_t kVisibleRows = 8;

    }  // namespace

    Optional<WorldPieceRequest> DrawWorldPieces(const WorldStreamingComponent& world) {
        Optional<WorldPieceRequest> asked;
        if (!ImGui::TreeNode("Pieces in the scene")) {
            return asked;
        }
        if (IconTextButton(ICON_LC_LOCATE, "Open nearest to the view", "Add the closed piece nearest to what the viewport shows")) {
            if (const Optional<size_t> nearest = FindNearestClosedPiece(world)) {
                asked = WorldPieceRequest{*nearest, true};
            }
        }
        const Span<const WorldPiece> pieces = world.GetPieces();
        const float rowHeight = ImGui::GetFrameHeightWithSpacing();
        const float height = rowHeight * static_cast<float>(eastl::min(pieces.size(), kVisibleRows)) + ImGui::GetStyle().WindowPadding.y * 2.0f;
        if (!pieces.empty()) {
            if (ImGui::BeginChild("##world_pieces", ImVec2{0.0f, height}, ImGuiChildFlags_Borders)) {
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(pieces.size()), rowHeight);
                while (clipper.Step()) {
                    for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                        const auto piece = static_cast<size_t>(row);
                        ImGui::PushID(row);
                        const bool open = world.FindOpened(piece) != nullptr;
                        if (open ? IconTextButton(ICON_LC_X, "Close", "Remove it from the scene: it streams again") : IconTextButton(ICON_LC_FOLDER_OPEN, "Open", "Add it to the scene, to edit")) {
                            asked = WorldPieceRequest{piece, !open};
                        }
                        ImGui::SameLine();
                        ImGui::AlignTextToFramePadding();
                        ImGui::Text("%d  %s", row, pieces[piece].node.CStr());
                        ImGui::PopID();
                    }
                }
            }
            ImGui::EndChild();
        }
        ImGui::TreePop();
        return asked;
    }

}  // namespace BECore
