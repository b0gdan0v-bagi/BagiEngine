#include "AppCardControl.h"

#include <Apps/AppEditorTools.h>
#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectNotes.h>
#include <Generated/AppCardControl.gen.hpp>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppPanel/AppEditorCommands.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/PanelAssets/PanelRootControl.h>

namespace BECore {

    namespace {

        constexpr StringView kCardMethod = "app_card";

        TextView Clipped(StringView text) {
            return TextView(ClipAtCharacter(text, kMaxCardTextBytes));
        }

        /// Whether the asset is a file of a content root above the engine's. The `config` folder is asked for, not the root: an app's root holds the engine's
        bool IsProgramAsset(const ConfigManager& configs, const FileSystem& fileSystem, StringView asset) {
            const Path file = configs.GetConfigFilePath(PoolString::Intern(asset)).LexicallyNormal();
            const Vector<Path>& roots = fileSystem.GetContentRoots();
            for (size_t i = 1; i < roots.size(); ++i) {
                if (file.IsUnder((roots[i] / PoolString(MountPoints::config).ToStringView()).LexicallyNormal())) {
                    return true;
                }
            }
            return false;
        }

        bool IsDocumentAsset(StringView asset) {
            for (const IntrusivePtr<IAppDocument>& document : AppDocuments::GetInstance().GetDocuments()) {
                const Span<const StringView> assets = document->GetPanelAssets();
                if (eastl::find(assets.begin(), assets.end(), asset) != assets.end()) {
                    return true;
                }
            }
            return false;
        }

        /// @p names holds what the answer's views point into and has room for every kind
        void AddDocuments(AppCardAnswer& answer, Vector<Vector<String>>& names, bool& truncated) {
            const AppDocuments& documents = AppDocuments::GetInstance();
            for (const IntrusivePtr<IAppDocument>& document : documents.GetDocuments()) {
                if (answer.documents.size() == kMaxCardKinds) {
                    truncated = true;
                    break;
                }
                const Vector<String>& listed = names.emplace_back(document->ListNames());
                AppCardDocumentAnswer entry;
                entry.kind = Clipped(document->GetKind().ToStringView());
                entry.title = Clipped(document->GetTitle());
                entry.total = listed.size();
                truncated = truncated || listed.size() > kMaxCardNames;
                for (size_t i = 0; i < listed.size() && i < kMaxCardNames; ++i) {
                    entry.names.push_back(Clipped(StringView(listed[i])));
                }
                if (documents.GetActive() == document.Get()) {
                    entry.current = Clipped(document->GetDocumentName());
                }
                for (const StringView asset : document->GetPanelAssets()) {
                    if (entry.panels.size() == kMaxCardPanels) {
                        truncated = true;
                        break;
                    }
                    entry.panels.push_back(Clipped(asset));
                }
                answer.documents.push_back(std::move(entry));
            }
        }

        /// False, and the list says it was cut, when it has no room left
        bool AddPanel(AppCardAnswer& answer, StringView id, StringView title, StringView command, bool& truncated) {
            if (answer.panels.size() == kMaxCardPanels) {
                truncated = true;
                return false;
            }
            AppCardPanelAnswer panel;
            panel.id = Clipped(id);
            panel.title = Clipped(title);
            if (!command.empty()) {
                panel.command = Clipped(command);
            }
            answer.panels.push_back(panel);
            return true;
        }

        void HandleCard(ControlCall& call, const ConfigManager& configs, const FileSystem& fileSystem, const AppEditorTools* tools) {
            AppCardAnswer answer;
            bool truncated = false;
            Vector<Vector<String>> names;
            names.reserve(kMaxCardKinds);
            AddDocuments(answer, names, truncated);

            const PanelCatalog& catalog = PanelCatalog::GetInstance();
            for (const PanelCatalogEntry& entry : catalog.GetEntries()) {
                const StringView asset(entry.asset);
                // Of two panels of one id only the first counts, as in the list of all panels
                if (asset.empty() || catalog.Find(entry.id) != &entry || IsDocumentAsset(asset) || !IsProgramAsset(configs, fileSystem, asset)) {
                    continue;
                }
                if (!AddPanel(answer, entry.id.ToStringView(), StringView(entry.label), StringView(entry.command), truncated)) {
                    break;
                }
            }

            Vector<String> viewCommands;
            if (tools != nullptr) {
                viewCommands.reserve(tools->GetPanels().size());
                for (const IntrusivePtr<AppToolPanelEntry>& entry : tools->GetPanels()) {
                    const AppToolPanel& panel = entry->panel;
                    const String& view = viewCommands.emplace_back(MakeAppPanelViewCommand(StringView(tools->GetPrefix()), StringView(panel.id)));
                    if (!AddPanel(answer, StringView(panel.id), StringView(panel.title.empty() ? panel.id : panel.title), StringView(view), truncated)) {
                        break;
                    }
                }
            }

            if (truncated) {
                answer.truncated = true;
            }
            if (HasProjectNotes(fileSystem)) {
                answer.notes = true;
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterAppCardControl(ControlService& service, const ConfigManager& configs, const FileSystem& fileSystem, AppCardToolsProvider tools) {
        service.RegisterHandler(kCardMethod, [&configs, &fileSystem, tools = std::move(tools)](ControlCall& call) mutable { HandleCard(call, configs, fileSystem, tools()); });
        service.DescribeMethod(kCardMethod, {"What the program adds to the editor: its document kinds, each with names to open and its panels, and its other panels", {}, /*quiet=*/true});
    }

    void UnregisterAppCardControl(ControlService& service) {
        service.UnregisterHandler(kCardMethod);
    }

}  // namespace BECore
