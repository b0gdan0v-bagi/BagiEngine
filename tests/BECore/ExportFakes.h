#pragma once

#include <BECore/Application/CommandLine.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Utils/EngineVersion.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/Device/ExportDeviceRun.h>
#include <Widgets/Export/ExportApp.h>
#include <Widgets/Export/ExportPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// What a fake process was told, and what it answers
    struct FakeExportRun {
        Optional<int> exitCode;
        bool cancelled = false;
        bool alive = false;
        /// What a send answers
        String report;
    };

    class FakeExportProcess final : public IExportProcess {
    public:
        explicit FakeExportProcess(FakeExportRun& run) : _run(run) {
            _run.alive = true;
        }

        ~FakeExportProcess() override {
            // The contract of the interface: a running process is cancelled by its destruction
            _run.cancelled = _run.cancelled || !_run.exitCode;
            _run.alive = false;
        }

        Optional<int> Poll() override {
            return _run.exitCode;
        }

        void Cancel() override {
            _run.cancelled = true;
        }

        StringView GetReport() const override {
            return _run.report;
        }

    private:
        FakeExportRun& _run;
    };

    /// Starts nothing: keeps what it was asked to start, and one export and one server at a time
    class FakeExportLauncher final : public IExportLauncher {
    public:
        /// The address its page server says it listens on
        static constexpr StringView kServedUrl = "http://127.0.0.1:8123/";

        std::expected<UniquePtr<IExportProcess>, String> Start(Span<const String> arguments, StringView log) override {
            if (!refusal.empty()) {
                return std::unexpected(refusal);
            }
            if (arguments.size() > 2 && arguments[2] == "serve") {
                ++serverStarts;
                served.assign(arguments.begin(), arguments.end());
                serveLogPath.assign(log.data(), log.size());
                server = {};
                return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(server));
            }
            ++starts;
            started.assign(arguments.begin(), arguments.end());
            logPath.assign(log.data(), log.size());
            run = {};
            return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(run));
        }

        std::expected<UniquePtr<IExportProcess>, String> StartPackageExport(const ExportAppRequest& request, StringView log) override {
            if (!refusal.empty()) {
                return std::unexpected(refusal);
            }
            ++packageStarts;
            packageRequest = request;
            logPath.assign(log.data(), log.size());
            run = {};
            return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(run));
        }

        std::expected<UniquePtr<IExportProcess>, String> StartDeviceList(StringView adb, StringView log) override {
            if (!refusal.empty()) {
                return std::unexpected(refusal);
            }
            ++listStarts;
            listAdb.assign(adb.data(), adb.size());
            listLogPath.assign(log.data(), log.size());
            deviceList = {};
            return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(deviceList));
        }

        std::expected<UniquePtr<IExportProcess>, String> StartDeviceRun(const ExportDeviceRunRequest& request, StringView log) override {
            if (!refusal.empty()) {
                return std::unexpected(refusal);
            }
            ++deviceStarts;
            deviceRequest = request;
            deviceLogPath.assign(log.data(), log.size());
            deviceRun = {};
            return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(deviceRun));
        }

        /// The list ended, its report being @p report
        void EndList(int exitCode, StringView report) {
            deviceList.report.assign(report.data(), report.size());
            deviceList.exitCode = exitCode;
        }

        /// The run wrote @p text and ended with @p exitCode, its report being @p report
        void EndDeviceRun(int exitCode, StringView report, StringView text = {}) {
            Append(deviceLogPath, text);
            deviceRun.report.assign(report.data(), report.size());
            deviceRun.exitCode = exitCode;
        }

        /// Writes the address at once, as the real server does
        std::expected<UniquePtr<IExportProcess>, String> StartPageServer(StringView folder, StringView log) override {
            if (!refusal.empty()) {
                return std::unexpected(refusal);
            }
            ++serverStarts;
            servedFolder.assign(folder.data(), folder.size());
            serveLogPath.assign(log.data(), log.size());
            server = {};
            WriteServer(Format("== serve: {}\n", kServedUrl));
            return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(server));
        }

        std::expected<UniquePtr<IExportProcess>, String> StartUpload(Span<const String> arguments, StringView log) override {
            if (!uploadRefusal.empty()) {
                return std::unexpected(uploadRefusal);
            }
            ++uploadStarts;
            uploaded.assign(arguments.begin(), arguments.end());
            uploadLogPath.assign(log.data(), log.size());
            upload = {};
            return UniquePtr<IExportProcess>(MakeUnique<FakeExportProcess>(upload));
        }

        /// The send wrote @p text and ended with @p exitCode, its report being @p report
        void EndUpload(int exitCode, StringView report, StringView text = {}) {
            Append(uploadLogPath, text);
            upload.report.assign(report.data(), report.size());
            upload.exitCode = exitCode;
        }

        std::expected<void, String> StartDetached(Span<const String> arguments) override {
            if (!refusal.empty()) {
                return std::unexpected(refusal);
            }
            ++detachedStarts;
            detached.assign(arguments.begin(), arguments.end());
            return {};
        }

        /// Appends @p text to the export's log, as the running process would
        void Write(StringView text) const {
            Append(logPath, text);
        }

        /// The same for the server and its log
        void WriteServer(StringView text) const {
            Append(serveLogPath, text);
        }

        /// The process wrote @p text and ended with @p exitCode
        void End(int exitCode, StringView text = {}) {
            Write(text);
            run.exitCode = exitCode;
        }

        String refusal;
        String uploadRefusal;
        ExportAppRequest packageRequest;
        Vector<String> started;
        Vector<String> detached;
        Vector<String> served;
        String logPath;
        String serveLogPath;
        Vector<String> uploaded;
        String uploadLogPath;
        FakeExportRun upload;
        int uploadStarts = 0;
        FakeExportRun deviceList;
        FakeExportRun deviceRun;
        ExportDeviceRunRequest deviceRequest;
        String listAdb;
        String listLogPath;
        String deviceLogPath;
        int listStarts = 0;
        int deviceStarts = 0;
        /// The folder of the last `StartPageServer`
        String servedFolder;
        FakeExportRun run;
        FakeExportRun server;
        int starts = 0;
        int packageStarts = 0;
        int detachedStarts = 0;
        int serverStarts = 0;

    private:
        static void Append(StringView path, StringView text) {
            auto file = File::Open(path, FileMode::Append);
            ASSERT_TRUE(file.has_value()) << file.error().c_str();
            ASSERT_TRUE(file->Write(text).has_value());
        }
    };

    /// Everything the Export window's model takes from outside: a program, a content root that holds the script, a log of its own, fakes and the scenes
    /// its games ask for
    class ExportFixture {
    public:
        explicit ExportFixture(const String& prefix) : folder(prefix) {
            program = folder.Write("Game", "x");
            commandLine.SetProgramPath(program);
            root = Path(folder.PathOf("engine"));
            script = String((root / kExportScript).View());
            WriteFile(root / kExportScript, "");
            MakeDirectory(root / "config");
            MakeDirectory(root / "assets");
            files.AddContentRoot(root);
            files.Initialize();
            logPath = folder.PathOf("user/export.log");
            documentsHandle = documents.Add([this](Vector<EditorDocumentState>& states) {
                EditorDocumentState state;
                state.id = "scene:probe";
                state.dirty = dirty;
                states.push_back(std::move(state));
            });
        }

        /// Everything but the scenes: the model then reads them from AppManager
        void ApplyWithoutGameScenes(ExportPanelModel& model) {
            model.SetLauncher(launcher);
            model.SetUploadTool(uploadTool);
            model.SetLogPath(logPath);
            model.SetCommandLine(commandLine);
            model.SetFileSystem(files);
            model.SetDocuments(documents);
            model.SetFolderOpener([this](StringView url) -> std::expected<void, String> {
                openedUrl.assign(url.data(), url.size());
                ++openedUrls;
                if (!openerRefusal.empty()) {
                    return std::unexpected(openerRefusal);
                }
                return {};
            });
        }

        void Apply(ExportPanelModel& model) {
            ApplyWithoutGameScenes(model);
            model.SetGameScenes([this](Vector<PoolString>& names) { names.insert(names.end(), askedScenes.begin(), askedScenes.end()); });
        }

        /// Opens a project of the test's own in the model's file system; its folder as the file system holds it
        Path OpenProject() {
            const Path project(folder.PathOf("project"));
            MakeDirectory(project);
            const auto opened = files.SetProjectFolder(project);
            EXPECT_TRUE(opened.has_value()) << opened.error().c_str();
            return files.GetProjectFolder();
        }

        /// The resources of an editor package that carries the web player, as far as the window looks
        Path WritePackageWithWebPlayer() const {
            const Path package(folder.PathOf("editor.app/Contents/Resources"));
            MakeDirectory(package / "web-player" / "page");
            WriteFile(package / "web-player" / "ApplicationConfig.xml", "<ApplicationConfig/>\n");
            WriteFile(package / "web-player" / "page" / "manifest.json", "{}\n");
            WriteFile(package / "web-player" / "page" / "index.html", "<title>Player</title>\n");
            return package;
        }

        /// The resources of an editor package that carries the Android player, as far as the window looks
        Path WritePackageWithAndroidPlayer() const {
            const Path package(folder.PathOf("editor.app/Contents/Resources"));
            const Path player = package / "android-player";
            WriteFile(player / "player.json", Format("{{\"format\": 1, \"version\": \"{}\", \"target\": \"BagiPlayer\", \"abi\": \"arm64-v8a\"}}", kEngineVersion));
            for (const StringView name :
                 {"AndroidManifest.xml", "resources.arsc", "classes.dex", "assets/THIRD_PARTY_NOTICES.txt", "lib/arm64-v8a/libBagiPlayer.so", "res/mipmap-mdpi-v4/ic_launcher.png"}) {
                WriteFile(player / "apk" / name, "part");
            }
            MakeDirectory(player / "engine" / "config");
            MakeDirectory(player / "shaders");
            return package;
        }

        /// The scene file of the content root, with an empty scene of each of @p names
        void WriteScenes(Span<const StringView> names) const {
            String text = "<SceneManager>\n  <scenes>\n";
            for (const StringView name : names) {
                text += Format("    <scene type=\"Scene\" name=\"{}\"/>\n", name);
            }
            text += "  </scenes>\n</SceneManager>\n";
            WriteFile(root / "config" / "SceneConfig.xml", text);
        }

        TestTempFolder folder;
        Path root;
        Vector<PoolString> askedScenes;
        /// The program that sends; none unless a case names one, and never this computer's
        String uploadTool;
        String program;
        String script;
        String logPath;
        String openedUrl;
        String openerRefusal;
        bool dirty = false;
        int openedUrls = 0;
        CommandLine commandLine;
        FileSystem files;
        EditorDocuments documents;
        EditorDocumentsHandle documentsHandle;
        FakeExportLauncher launcher;
    };

}  // namespace BECore::Tests
