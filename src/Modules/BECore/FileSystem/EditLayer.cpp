#include "EditLayer.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>

#ifdef __EMSCRIPTEN__
#include <cstdlib>
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>
#include <emscripten/threading.h>

// The JavaScript of EM_ASM calls this runtime function; EM_ASM code does not pull it in by itself
EM_JS_DEPS(bagi_edit_layer, "$stringToNewUTF8");
#endif

namespace BECore {

    namespace {

        constexpr StringView kRecordFile = "base.txt";
        constexpr StringView kContentFolders[] = {"config", "assets"};
        // Enough of a build's stamp to tell it from another one in a sentence
        constexpr size_t kShownStampLength = 12;

        struct FolderLayer {
            Path directory;
            String buildStamp;
            String discardError;  // empty while the last discard did not fail
        };

        Optional<FolderLayer>& Folder() {
            static Optional<FolderLayer> layer;
            return layer;
        }

        bool HasEdits(const FolderLayer& layer) {
            bool found = false;
            for (const StringView name : kContentFolders) {
                // A folder that was never made has no edits
                static_cast<void>(WalkDirectory((layer.directory / name).View(), WalkMode::Tree, [&found](StringView /*path*/, FileKind kind) {
                    found = found || kind == FileKind::File;
                    return !found;
                }));
            }
            return found;
        }

        /// The record's two lines: the stamp of the content and the content version the edits were made on
        String RecordText(const FolderLayer& layer) {
            return Format("{}\n{}\n", layer.buildStamp, kContentVersion);
        }

        std::expected<void, String> WriteRecord(const FolderLayer& layer) {
            if (auto made = CreateDirectories(layer.directory.View()); !made) {
                return made;
            }
            return WriteFileAtomically((layer.directory / kRecordFile).View(), RecordText(layer));
        }

        String ShownBuild(StringView stamp, uint32_t contentVersion) {
            return Format("{} (content version {})", stamp.substr(0, kShownStampLength), contentVersion);
        }

        EditLayerBase ReadFolderBase(const FolderLayer& layer) {
            if (!HasEdits(layer)) {
                if (const auto written = WriteRecord(layer); !written) {
                    LOG_WARNING("Edit layer: the build is not recorded: {}", written.error());
                }
                return {};
            }
            const String current = ShownBuild(layer.buildStamp, kContentVersion);
            const auto record = ReadTextFile((layer.directory / kRecordFile).View());
            if (record && *record == RecordText(layer)) {
                return {EditLayerBaseState::Same, Format("Your edits were made on this build, {}.", current)};
            }
            if (record) {
                const StringView text(record->data(), record->size());
                const size_t end = text.find('\n');
                if (end != StringView::npos && end != 0 && text.ends_with('\n') && end + 1 < text.size()) {
                    const StringView stamp = text.substr(0, end);
                    if (const auto version = StringUtils::ParseNumber<uint32_t>(text.substr(end + 1, text.size() - end - 2))) {
                        return {EditLayerBaseState::Changed, Format("Your edits were made on {}; this app has {}.", ShownBuild(stamp, *version), current)};
                    }
                }
            }
            return {EditLayerBaseState::Unknown, Format("This app has {}.", current)};
        }

        void DiscardFolderEdits(FolderLayer& layer) {
            layer.discardError.clear();
            for (const StringView name : kContentFolders) {
                const Path folder = layer.directory / name;
                if (!GetFileInfo(folder.View())) {
                    continue;
                }
                if (auto removed = RemoveTree(folder.View()); !removed) {
                    layer.discardError = std::move(removed.error());
                    return;
                }
            }
            if (auto written = WriteRecord(layer); !written) {
                layer.discardError = std::move(written.error());
            }
        }

        MoveOnlyFunction<void()>& Handler() {
            static MoveOnlyFunction<void()> handler;
            return handler;
        }

        MoveOnlyFunction<Path()>& EditorFilesHandler() {
            static MoveOnlyFunction<Path()> handler;
            return handler;
        }

        MoveOnlyFunction<EditLayerBase()>& BaseHandler() {
            static MoveOnlyFunction<EditLayerBase()> handler;
            return handler;
        }

        MoveOnlyFunction<EditLayerExportResult(uint32_t)>& ExportHandler() {
            static MoveOnlyFunction<EditLayerExportResult(uint32_t)> handler;
            return handler;
        }

#ifdef __EMSCRIPTEN__
        // The page's script and its mount live on the main thread (a Worker has no window)
        void CheckOwner() {
            ASSERT(emscripten_is_main_browser_thread(), "The edit layer is used off the main thread");
        }

        String TakeText(char* text) {
            String copy(text != nullptr ? text : "");
            std::free(text);  // the JavaScript made the copy with malloc
            return copy;
        }

        // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it (it splits === into == =)
        // clang-format off
        String PageDirectory() {
            return TakeText(static_cast<char*>(EM_ASM_PTR({
                var edits = Module.bagiEdits;
                return stringToNewUTF8(edits && typeof edits.directory === 'string' ? edits.directory : '');
            })));
        }

        String PageEditorFilesDirectory() {
            return TakeText(static_cast<char*>(EM_ASM_PTR({
                var edits = Module.bagiEdits;
                return stringToNewUTF8(edits && typeof edits.editorDirectory === 'string' ? edits.editorDirectory : '');
            })));
        }

        bool PageEditsArePersistent() {
            return EM_ASM_INT({
                var edits = Module.bagiEdits;
                return edits && edits.state === 'persistent' ? 1 : 0;
            }) != 0;
        }

        void AskPageToDiscard() {
            EM_ASM({
                var edits = Module.bagiEdits;
                if (edits && typeof edits.discard === 'function') {
                    edits.discard();
                }
            });
        }

        // 0 idle, 1 running, 2 failed (also a page that has no edit layer, so a request that nobody took is not a silent nothing)
        int PageDiscardState() {
            return EM_ASM_INT({
                var edits = Module.bagiEdits;
                if (!edits || typeof edits.discard !== 'function') {
                    return 2;
                }
                return edits.discardState === 'running' ? 1 : (edits.discardState === 'failed' ? 2 : 0);
            });
        }

        String PageDiscardError() {
            return TakeText(static_cast<char*>(EM_ASM_PTR({
                var edits = Module.bagiEdits;
                var text = edits && typeof edits.discard === 'function' ? edits.discardError : 'this page has no edit layer';
                return stringToNewUTF8(typeof text === 'string' ? text : '');
            })));
        }

        // The page's export is synchronous: exportState and exportMessage are final when exportChanges returns
        bool AskPageToExport(int contentVersion) {
            return EM_ASM_INT({
                var edits = Module.bagiEdits;
                if (!edits || typeof edits.exportChanges !== 'function') {
                    return 0;
                }
                edits.exportChanges($0);
                return edits.exportState === 'done' ? 1 : 0;
            }, contentVersion) != 0;
        }

        String PageExportMessage() {
            return TakeText(static_cast<char*>(EM_ASM_PTR({
                var edits = Module.bagiEdits;
                var text = edits && typeof edits.exportChanges === 'function' ? edits.exportMessage : 'this page has no edit layer';
                return stringToNewUTF8(typeof text === 'string' ? text : '');
            })));
        }

        void TellPageContentVersion(int contentVersion) {
            EM_ASM({
                var edits = Module.bagiEdits;
                if (edits && typeof edits.noteContentVersion === 'function') {
                    edits.noteContentVersion($0);
                }
            }, contentVersion);
        }

        // The index of the page's baseState in EditLayerBaseState; a page without the script, or a word this build does not know, is None
        int PageBaseState() {
            return EM_ASM_INT({
                var edits = Module.bagiEdits;
                var state = edits ? edits.baseState : '';
                return state === 'same' ? 1 : (state === 'changed' ? 2 : (state === 'unknown' ? 3 : 0));
            });
        }

        String PageBaseText() {
            return TakeText(static_cast<char*>(EM_ASM_PTR({
                var edits = Module.bagiEdits;
                var text = edits ? edits.baseText : '';
                return stringToNewUTF8(typeof text === 'string' ? text : '');
            })));
        }
        // clang-format on
#endif

    }  // namespace

    String MakeContentOverlayArgument(const Path& directory) {
        return Format("{}={}", kContentOverlayFlag, directory.View());
    }

    Path WebEditLayerDirectory() {
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return Path(PageDirectory());
#else
        return {};
#endif
    }

    Path WebEditorFilesDirectory() {
        if (const auto& handler = EditorFilesHandler()) {
            return handler();
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return Path(PageEditorFilesDirectory());
#else
        return {};
#endif
    }

    void SetWebEditorFilesDirectoryHandler(MoveOnlyFunction<Path()> handler) {
        EditorFilesHandler() = std::move(handler);
    }

    void SetFolderEditLayer(const Path& directory, StringView buildStamp) {
        Folder().reset();
        if (!directory.Empty()) {
            Folder().emplace(FolderLayer{directory, String(buildStamp.data(), buildStamp.size()), String()});
        }
    }

    EditLayerState GetEditLayerState() {
        if (Folder()) {
            return EditLayerState::Persistent;
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return PageEditsArePersistent() ? EditLayerState::Persistent : EditLayerState::NotRemembered;
#else
        return EditLayerState::NotApplicable;
#endif
    }

    void RequestEditLayerDiscard() {
        if (const auto& handler = Handler()) {
            handler();
            return;
        }
        if (auto& layer = Folder()) {
            DiscardFolderEdits(*layer);
            return;
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        AskPageToDiscard();
#endif
    }

    EditLayerDiscardState ReadEditLayerDiscardState() {
        if (const auto& layer = Folder()) {
            return layer->discardError.empty() ? EditLayerDiscardState::Idle : EditLayerDiscardState::Failed;
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        switch (PageDiscardState()) {
            case 1:
                return EditLayerDiscardState::Running;
            case 2:
                return EditLayerDiscardState::Failed;
            default:
                return EditLayerDiscardState::Idle;
        }
#else
        return EditLayerDiscardState::Idle;
#endif
    }

    String ReadEditLayerDiscardError() {
        if (const auto& layer = Folder()) {
            return layer->discardError;
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        return PageDiscardError();
#else
        return {};
#endif
    }

    void SetEditLayerDiscardHandler(MoveOnlyFunction<void()> handler) {
        Handler() = std::move(handler);
    }

    void ReportEditLayerContentVersion() {
#ifdef __EMSCRIPTEN__
        CheckOwner();
        TellPageContentVersion(static_cast<int>(kContentVersion));
#endif
    }

    EditLayerBase ReadEditLayerBase() {
        if (const auto& handler = BaseHandler()) {
            return handler();
        }
        if (const auto& layer = Folder()) {
            return ReadFolderBase(*layer);
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        switch (PageBaseState()) {
            case 1:
                return {EditLayerBaseState::Same, PageBaseText()};
            case 2:
                return {EditLayerBaseState::Changed, PageBaseText()};
            case 3:
                return {EditLayerBaseState::Unknown, PageBaseText()};
            default:
                break;
        }
#endif
        return {};
    }

    void SetEditLayerBaseHandler(MoveOnlyFunction<EditLayerBase()> handler) {
        BaseHandler() = std::move(handler);
    }

    EditLayerExportResult ExportEditLayer() {
        if (const auto& handler = ExportHandler()) {
            return handler(kContentVersion);
        }
#ifdef __EMSCRIPTEN__
        CheckOwner();
        const bool ok = AskPageToExport(static_cast<int>(kContentVersion));
        return {ok, PageExportMessage()};
#else
        return {false, "Export Changes works in a browser page only"};
#endif
    }

    void SetEditLayerExportHandler(MoveOnlyFunction<EditLayerExportResult(uint32_t)> handler) {
        ExportHandler() = std::move(handler);
    }

}  // namespace BECore
