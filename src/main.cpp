#include <Application/Application.h>
#include <BECore/Application/CommandLine.h>
#include <BECore/Application/RunMode.h>
#include <BECore/Cook/CookCommand.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/PackagedContent.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Model/ModelCheckCommand.h>
#include <BECore/Model/ModelLodCommand.h>
#include <cstdio>

#ifdef PLATFORM_ANDROID
#include <BECore/FileSystem/BundledContent.h>
#include <SDL3/SDL_log.h>
// Renames main() below to SDL_main, which SDL's Java activity calls once the libraries are loaded
#include <SDL3/SDL_main.h>
#include <unistd.h>
#if BE_WITH_EDITOR
#include <BECore/Application/RunMode.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#endif
#endif

#if !defined(__EMSCRIPTEN__) && !defined(PLATFORM_ANDROID)
#include <BECore/File/File.h>
#include <BECore/FileSystem/EditLayer.h>
#endif

#ifdef __EMSCRIPTEN__
#include <BECore/File/File.h>
#include <emscripten/emscripten.h>
#if BE_WITH_EDITOR
#include <BECore/FileSystem/EditLayer.h>
#endif
#endif

// Defined by a generated source of the target (be_link_telemetry_receiver): empty in a build that was configured without a receiver
namespace BagiTelemetry {
    extern const char* const kUrl;
    extern const char* const kKey;
}  // namespace BagiTelemetry

#if !defined(BAGI_WEB_ROOT) && !defined(PLATFORM_ANDROID)
// Defined by the generated source of the target (be_link_content_roots): the only source that names this checkout's paths
namespace BagiContentRoots {
    extern const char* const kEngine;
    extern const char* const kApp;
}  // namespace BagiContentRoots

// Defined by the same generated source: what the app declared in CMake (be_add_app_executable)
namespace BagiAppTraits {
    extern const bool kControlServer;
}  // namespace BagiAppTraits
#endif

#if !defined(__EMSCRIPTEN__) && !defined(PLATFORM_ANDROID)
namespace {

    /// A package of the editor and a release package of an app take no writes: a bundle is sealed by its signature, and an update replaces
    /// the whole package. A failure is logged and the program goes on
    void KeepWritesOutOfThePackage(const BECore::PackagedContentRoots& package, BECore::FileSystem& fileSystem, const BECore::CommandLine& commandLine) {
        // An app's folder is its own, so that two apps share no files
        const BECore::String application = package.editor ? BECore::EditorApplicationName(package.program) : BECore::PackageApplicationName(package.program);
        const BECore::Path userFolder = BECore::PackageUserDirectory(application.c_str());
        if (userFolder.Empty()) {
            LOG_ERROR("Package: the system gives no per-user folder");
            return;
        }
        // A start from a terminal elsewhere keeps the folder its relative paths were written for
        if (const auto current = BECore::CurrentDirectory(); current && BECore::MustLeaveWorkingFolder(BECore::Path(*current), BECore::ExecutableDirectory())) {
            if (const auto made = BECore::CreateDirectories(userFolder.View()); !made) {
                LOG_ERROR("Package: {}", made.error());
            } else if (const auto changed = BECore::ChangeCurrentDirectory(userFolder.View()); !changed) {
                LOG_ERROR("Package: {}", changed.error());
            }
        }
        // A project takes the writes itself, and so does the overlay of the flag
        if (fileSystem.GetProjectFolder().Empty() && !commandLine.Find(BECore::kContentOverlayFlag)) {
            if (const auto set = fileSystem.SetContentOverlay(BECore::PackageNoProjectOverlay(userFolder)); !set) {
                LOG_ERROR("Package: {}", set.error());
            } else {
                LOG_INFO("Package: no project, content writes go to {}", fileSystem.GetContentOverlay().View());
            }
        }
    }

}  // namespace
#endif

int RunApplication(int argc, const char* const* argv) {
    // Content roots, lowest priority first: the engine's config/ and assets/, then the app's on top of them.
    // The web build's roots are virtual paths (-D defines of cmake/BagiWeb.cmake). Over the app's come two config overlays of the
    // page: the engine's (BAGI_WEB_ROOT), then the app's own web/config/ (BAGI_APP_WEB_ROOT).
#ifdef BAGI_WEB_ROOT
    BECore::CoreManager::GetFileSystem().AddContentRoot(BAGI_ENGINE_ROOT);
    BECore::CoreManager::GetFileSystem().AddContentRoot(BAGI_APP_ROOT);
    BECore::CoreManager::GetFileSystem().AddContentRoot(BAGI_WEB_ROOT);
    // Only the page of an app with web/config/ holds this folder, and a root without one would still become GetRootPath()
    if (const auto appWeb = BECore::GetFileInfo(BAGI_APP_WEB_ROOT); appWeb && appWeb->kind == BECore::FileKind::Directory) {
        BECore::CoreManager::GetFileSystem().AddContentRoot(BAGI_APP_WEB_ROOT);
    }
#elif defined(PLATFORM_ANDROID)
    // The APK's content can be opened but not listed, so it is unpacked into the app's storage (once per build) and read from there:
    // from a folder of its own, since a relative read of the APK's folder would find a copy of that name first (BundleLayout).
    // The storage is also the working directory: what the engine writes by a relative name (the log, imgui.ini) lands in the app's
    // own folder, the only one it may write to. The loggers are not up yet, so a failure goes to logcat through SDL
    const BECore::Path storage = BECore::MobileAppStorage();
    if (storage.Empty() || chdir(storage.CStr()) != 0) {
        SDL_Log("The app's storage folder is not available: '%s'", storage.CStr());
        return -1;
    }
    const auto unpacked = BECore::UnpackBundleIntoStorage(BECore::Path(BECore::BundleLayout::kFolder), storage);
    if (!unpacked) {
        SDL_Log("The app's content cannot be unpacked: %s", unpacked.error().c_str());
        return -1;
    }
    const auto packaged = BECore::FindPackagedContentRoots(*unpacked);
    if (!packaged) {
        SDL_Log("The app's content has no package marker: '%s'", unpacked->CStr());
        return -1;
    }
    BECore::CoreManager::GetFileSystem().AddContentRoot(packaged->engine);
    BECore::CoreManager::GetFileSystem().AddContentRoot(packaged->app);
    if (!packaged->platform.Empty()) {
        BECore::CoreManager::GetFileSystem().AddContentRoot(packaged->platform);
    }
#else
    // An exported package runs without the checkouts: its own content replaces the compiled-in paths, never adds to them
    const auto packaged = BECore::FindPackagedContentRoots(BECore::ExecutableDirectory());
    if (packaged) {
        BECore::CoreManager::GetFileSystem().AddContentRoot(packaged->engine);
        BECore::CoreManager::GetFileSystem().AddContentRoot(packaged->app);
        if (!packaged->platform.Empty()) {
            BECore::CoreManager::GetFileSystem().AddContentRoot(packaged->platform);
        }
    } else {
        BECore::CoreManager::GetFileSystem().AddContentRoot(BagiContentRoots::kEngine);
        BECore::CoreManager::GetFileSystem().AddContentRoot(BagiContentRoots::kApp);
    }
#endif

#if defined(__EMSCRIPTEN__) && BE_WITH_EDITOR
    // A page passes no arguments, and the web overlay's mode="Play" (the release page's) wins over the game's config
    BECore::Vector<const char*> arguments(argv, argv + argc);
    arguments.push_back(BECore::RunModeArguments::kEditor.data());
    // The page's edit layer is the content overlay, so every editor write lands in the folder the page keeps. The text must outlive SetArguments, which copies it
    const BECore::Path editLayer = BECore::WebEditLayerDirectory();
    BECore::ReportEditLayerContentVersion();
    const BECore::String overlayArgument = editLayer.Empty() ? BECore::String() : BECore::MakeContentOverlayArgument(editLayer);
    if (!editLayer.Empty()) {
        arguments.push_back(overlayArgument.c_str());
    }
    BECore::Application::GetInstance().SetArguments(static_cast<int>(arguments.size()), arguments.data());
#elif defined(PLATFORM_ANDROID) && BE_WITH_EDITOR
    // The launcher passes no arguments, and the mobile overlay's mode="Play" (the player APK's) wins over the app's config. A start
    // that names a mode itself (BagiActivity, a debuggable APK) keeps it
    BECore::Vector<const char*> arguments(argv, argv + argc);
    bool modeNamed = false;
    for (const BECore::StringView argument : arguments) {
        modeNamed = modeNamed || argument == BECore::RunModeArguments::kEditor || argument == BECore::RunModeArguments::kPlay;
    }
    if (!modeNamed) {
        arguments.push_back(BECore::RunModeArguments::kEditor.data());
    }
    // An update unpacks the content anew, so the editor's saves go into a layer of its own in the storage, which outlives it
    const auto indexText = BECore::ReadTextFile((*unpacked / BECore::BundleLayout::kIndexFile).View());
    const auto index = indexText ? BECore::ParseBundleIndex(*indexText) : std::unexpected(indexText.error());
    if (!index) {
        SDL_Log("The index of the app's content cannot be read: %s", index.error().c_str());
        return -1;
    }
    const BECore::Path editLayer = storage / BECore::BundleLayout::kEditLayerFolder;
    BECore::SetFolderEditLayer(editLayer, index->stamp);
    const BECore::String overlayArgument = BECore::MakeContentOverlayArgument(editLayer);
    arguments.push_back(overlayArgument.c_str());
    BECore::Application::GetInstance().SetArguments(static_cast<int>(arguments.size()), arguments.data());
#else
    BECore::Application::GetInstance().SetArguments(argc, argv);
#endif

#ifdef BAGI_WEB_ROOT
    // A page passes no flag: it opens the project it was packed with, when it has one
    const BECore::Path packedProject(BAGI_WEB_PROJECT_ROOT);
#else
    const BECore::Path packedProject;
#endif
    // Over every content root and before the cook and the application, so both see the project's folder as the top layer
    const auto project = BECore::OpenProjectFromCommandLine(BECore::CoreManager::GetFileSystem(), BECore::CoreManager::GetCommandLine(), packedProject);
    if (!project) {
        std::fprintf(stderr, "%s\n", project.error().c_str());  //-NoStd: the loggers are not up, the message is the program's output
        return BECore::kProjectExitUsage;
    }

#if !defined(__EMSCRIPTEN__) && !defined(PLATFORM_ANDROID)
    // The cook is a mode of this executable (its types decide the layout hash): it runs before anything of the window or the GPU exists
    const auto cook = BECore::ParseCookArguments(BECore::CoreManager::GetCommandLine().GetArguments());
    if (!cook) {
        std::fprintf(stderr, "%s\n", cook.error().c_str());  //-NoStd: the loggers are not up, the message is the program's output
        return BECore::kCookExitUsage;
    }
    if (cook->has_value()) {
        return BECore::Application::GetInstance().RunCook(**cook);
    }

    // The engine's verdict on a model file needs no content, window or GPU, so it answers before any of them exists
    const auto modelCheck = BECore::ParseModelCheckArguments(BECore::CoreManager::GetCommandLine().GetArguments());
    if (!modelCheck) {
        std::fprintf(stderr, "%s\n", modelCheck.error().c_str());  //-NoStd: the loggers are not up, the message is the program's output
        return BECore::kModelCheckExitUsage;
    }
    if (modelCheck->has_value()) {
        return BECore::RunModelCheckCommand(**modelCheck);
    }

    // As the check, and for art generation: it reads one file and writes one, with no content, window or GPU
    const auto modelLods = BECore::ParseModelLodArguments(BECore::CoreManager::GetCommandLine().GetArguments());
    if (!modelLods) {
        std::fprintf(stderr, "%s\n", modelLods.error().c_str());  //-NoStd: the loggers are not up, the message is the program's output
        return BECore::kModelLodExitUsage;
    }
    if (modelLods->has_value()) {
        return BECore::RunModelLodCommand(**modelLods);
    }

    // After the cook, which must not read an extra layer, and before the loggers open their files
    if (packaged && (packaged->editor || packaged->perAppWrites)) {
        KeepWritesOutOfThePackage(*packaged, BECore::CoreManager::GetFileSystem(), BECore::CoreManager::GetCommandLine());
    }
#endif

#if !defined(__EMSCRIPTEN__) && !defined(PLATFORM_ANDROID)
    // A release build of an app that did not declare the control server refuses it; an editor build always serves it
    BECore::Application::GetInstance().SetControlServerAllowed(BECore::kEditorBuilt || BagiAppTraits::kControlServer);
    BECore::Application::GetInstance().SetEditorSwitchAllowed(!(packaged && packaged->noEditorSwitch));
#endif

    BECore::Application::GetInstance().SetTelemetryReceiver(BagiTelemetry::kUrl, BagiTelemetry::kKey);

    if (!BECore::Application::GetInstance().Initialize()) {
        return -1;
    }

#ifdef __EMSCRIPTEN__
    // The browser owns the loop: one RunFrame() per animation frame. Never returns (simulate_infinite_loop), so the stack of
    // main stays alive for the callback; at the end of the application the loop is cancelled and the shutdown runs
    emscripten_set_main_loop_arg(
        [](void*) {
            if (!BECore::Application::GetInstance().RunFrame()) {
                emscripten_cancel_main_loop();
                BECore::Application::GetInstance().Finish();
            }
        },
        nullptr, 0, true);  // fps 0: requestAnimationFrame
#else
    BECore::Application::GetInstance().Run();
#endif

    return BECore::Application::GetInstance().GetExitCode();
}

#ifdef PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <cstdlib>
#include <cwchar>
#include <windows.h>

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPWSTR lpCmdLine, int nCmdShow) {
    // The wide entry: the narrow arguments of the C runtime are in the ANSI code page, and the engine's paths are UTF-8.
    // A WIN32 executable has no argc / argv of its own; the C runtime parses the command line into __argc / __wargv
    BECore::Vector<BECore::String> texts;
    texts.reserve(__argc);
    for (int i = 0; i < __argc; ++i) {
        texts.push_back(BECore::WideToUtf8(__wargv[i], std::wcslen(__wargv[i])));
    }
    BECore::Vector<const char*> arguments;
    arguments.reserve(texts.size());
    for (const BECore::String& text : texts) {
        arguments.push_back(text.c_str());
    }
    return RunApplication(static_cast<int>(arguments.size()), arguments.data());
}
#else
int main(int argc, char* argv[]) {
    return RunApplication(argc, argv);
}
#endif