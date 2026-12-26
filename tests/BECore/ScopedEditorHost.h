#pragma once

#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/Export/Device/ExportAdb.h>
#include <Widgets/Export/Upload/ExportUpload.h>

namespace BECore::Tests {

    /// Says for the life of the object whether the program ships project templates, then lets the content roots say again
    class ScopedProjectTemplates {
    public:
        explicit ScopedProjectTemplates(bool shipped) {
            SetEditorProjectTemplates(shipped);
        }

        ~ScopedProjectTemplates() {
            SetEditorProjectTemplates({});
        }

        ScopedProjectTemplates(const ScopedProjectTemplates&) = delete;
        ScopedProjectTemplates& operator=(const ScopedProjectTemplates&) = delete;
    };

    /// Says for the life of the object whether the engine's Python tools are there, then lets the content roots say again
    class ScopedEngineTools {
    public:
        explicit ScopedEngineTools(bool shipped) {
            SetEditorEngineTools(shipped);
        }

        ~ScopedEngineTools() {
            SetEditorEngineTools({});
        }

        ScopedEngineTools(const ScopedEngineTools&) = delete;
        ScopedEngineTools& operator=(const ScopedEngineTools&) = delete;
    };

    /// Says for the life of the object whether this computer has the program that sends packages, then goes back to none: the test program
    /// never asks the computer (`ExportUploadTest.cpp`)
    class ScopedExportUploadTool {
    public:
        explicit ScopedExportUploadTool(bool present) {
            SetExportUploadTool(String(present ? "/tools/bagi-ci" : ""));
        }

        ~ScopedExportUploadTool() {
            SetExportUploadTool(String());
        }

        ScopedExportUploadTool(const ScopedExportUploadTool&) = delete;
        ScopedExportUploadTool& operator=(const ScopedExportUploadTool&) = delete;
    };

    /// Gives the computer the `adb` at @p path (empty: none) for the life of the object; after it the program has none, as `BagiEngineTests` sets
    class ScopedExportAdb {
    public:
        explicit ScopedExportAdb(StringView path) {
            SetExportAdb(String(path));
        }

        ~ScopedExportAdb() {
            SetExportAdb(String());
        }

        ScopedExportAdb(const ScopedExportAdb&) = delete;
        ScopedExportAdb& operator=(const ScopedExportAdb&) = delete;
    };

    /// Says for the life of the object whether the program runs from a package that exports by itself, then lets the package say again
    class ScopedExportPackage {
    public:
        explicit ScopedExportPackage(bool present) {
            SetEditorExportPackage(present);
        }

        ~ScopedExportPackage() {
            SetEditorExportPackage({});
        }

        ScopedExportPackage(const ScopedExportPackage&) = delete;
        ScopedExportPackage& operator=(const ScopedExportPackage&) = delete;
    };

    /// Says for the life of the object whether the program is a sealed package, then lets the marker beside the executable say again
    class ScopedSealedPackage {
    public:
        explicit ScopedSealedPackage(bool sealed) {
            SetEditorSealedPackage(sealed);
        }

        ~ScopedSealedPackage() {
            SetEditorSealedPackage({});
        }

        ScopedSealedPackage(const ScopedSealedPackage&) = delete;
        ScopedSealedPackage& operator=(const ScopedSealedPackage&) = delete;
    };

    /// Gives the editor another host for the life of the object and the previous one back after it
    class ScopedEditorHost {
    public:
        explicit ScopedEditorHost(EditorHostKind host) : _previous(GetEditorHost()) {
            SetEditorHost(host);
        }

        ~ScopedEditorHost() {
            SetEditorHost(_previous);
        }

        ScopedEditorHost(const ScopedEditorHost&) = delete;
        ScopedEditorHost& operator=(const ScopedEditorHost&) = delete;

    private:
        EditorHostKind _previous;
    };

}  // namespace BECore::Tests
