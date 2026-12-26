#include "AssetInspectorControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <EASTL/sort.h>
#include <Widgets/AssetInspector/AssetFilesControl.h>
#include <Widgets/AssetInspector/AssetInspectorAnswers.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/TerrainFilesControl.h>

namespace BECore {

    namespace {

        constexpr StringView kOpenMethod = "asset_open";
        constexpr StringView kListMethod = "asset_inspectors";

        void HandleOpen(ControlCall& call, AssetInspectorWidget& widget) {
            const std::expected<String, ControlError> path = RequireParamString(call.Params(), "path");
            if (!path) {
                call.Fail(path.error());
                return;
            }
            const AssetOpenResult result = widget.Open(StringView(*path));
            if (result.outcome == AssetOpenOutcome::Refused) {
                call.Fail(AssetInspectorControlErrors::kAssetNotFound, result.refusal);
                return;
            }
            AssetOpenAnswer answer;
            // An accepted path is a listed one, byte for byte
            answer.path = TextView(*path);
            if (const AssetInspectorWindow* const window = result.window) {
                answer.inspector = window->inspectorId;
                answer.kind = window->kind;
                answer.window = TextView(window->title);
            } else {
                answer.kind = AssetKind::Scene;
                answer.window = TextView(StringView(AssetInspectorWidget::kSceneEditorWindow));
            }
            call.ReplyObject(answer);
        }

        void HandleList(ControlCall& call, AssetInspectorWidget& widget) {
            AssetInspectorsAnswer answer;
            for (const UniquePtr<AssetInspectorWindow>& window : widget.GetHost().GetWindows()) {
                if (window->closing) {
                    continue;
                }
                AssetInspectorItem item;
                item.dirty = window->inspector && window->inspector->HasUnsavedEdits();
                item.inspector = window->inspectorId;
                item.kind = window->kind;
                item.path = TextView(window->path.ToStringView());
                item.window = TextView(window->title);
                answer.inspectors.push_back(item);
            }
            eastl::sort(answer.inspectors.begin(), answer.inspectors.end(), [](const AssetInspectorItem& left, const AssetInspectorItem& right) { return left.path.View() < right.path.View(); });
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterAssetInspectorControl(ControlService& service, AssetInspectorWidget& widget) {
        service.RegisterHandler(kOpenMethod, [&widget](ControlCall& call) { HandleOpen(call, widget); });
        service.RegisterHandler(kListMethod, [&widget](ControlCall& call) { HandleList(call, widget); });
        service.DescribeMethod(kOpenMethod, {"Opens or raises the inspector window of a content file, as a double click in the Asset Browser; a scene file shows the Scene Editor",
                                             {{"path", "string", true, "The virtual path of an asset the Asset Browser lists, such as assets/board.png"}}});
        service.DescribeMethod(kListMethod, {"The open asset inspector windows with their unsaved flags", {}, /*quiet=*/true});
        RegisterAssetFilesControl(service, widget);
        RegisterTerrainFilesControl(service, widget);
    }

    void UnregisterAssetInspectorControl(ControlService& service) {
        service.UnregisterHandler(kOpenMethod);
        service.UnregisterHandler(kListMethod);
        UnregisterAssetFilesControl(service);
        UnregisterTerrainFilesControl(service);
    }

}  // namespace BECore
