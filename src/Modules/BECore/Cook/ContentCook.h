#pragma once

#include <BECore/Cook/ContentCooker.h>
#include <BECore/Cook/ContentRoot.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>

namespace BECore {

    /// What the cook did to one file
    CORE_ENUM(CookOutcome, uint8_t, Cooked, Copied, Skipped, Failed)

    /// One file of a source layer and what became of it
    struct CookRow {
        size_t layer = 0;         ///< Position in `FileSystem::GetMountLayers(mount)`, 0 the lowest
        String mount = "config";  ///< The mount point of the layer: `config` for a config, the root's mount for a document of a content root
        String path;              ///< Relative to the layer of `mount`, with `/` (for a content root it starts with the root's folder)
        CookOutcome outcome = CookOutcome::Copied;
        Vector<String> messages;  ///< Why a file failed, one finding per entry (`<path in the document>: <message>`); empty otherwise
    };

    /**
     * @brief The result of `CookContent`: one row per file, in the order the cook walked them (layers lowest first, paths sorted)
     *
     * A failure that belongs to no file (an unusable output folder) is a `Failed` row with an empty path.
     */
    struct CookReport {
        Vector<CookRow> rows;

        /// Adds a failed row of the `config` mount
        void Fail(size_t layer, StringView path, String message);

        /// Adds a failed row of the mount of @p root
        void FailRoot(size_t layer, const ContentRoot& root, StringView path, String message);

        /// True when no row failed: a green cook is a readable one
        [[nodiscard]] bool Ok() const;

        [[nodiscard]] size_t Count(CookOutcome outcome) const;

        /// The report for the console: one line per file that did not fail, one per finding of a failed file, and a summary line
        [[nodiscard]] String ToText() const;
    };

    /// The files of @p layer relative to it, sorted by the bytes of their generic text (not by `Path` order: the report order is part of the output); dot files (`.DS_Store`) and the editor's
    /// `imgui.ini` are not content. The reason goes to @p error when the folder cannot be listed. What the cook and its check (`VerifyCooked`) both walk, so they cannot disagree on which files exist;
    /// the files `IsSkippedByCook` names are listed too, so that both can report them
    Vector<Path> ListContentFiles(const Path& layer, String& error);

    /// True for a file of a layer that a release never reads (Markdown, the notes a developer keeps beside the configs, a shader's `.slang` source and `.slangh` include, which its `.shaderbin`
    /// replaces): the cook writes nothing for it and `VerifyCooked` refuses it in a cooked layer
    bool IsSkippedByCook(const Path& file);

    /// Finds the shader tools, called once per cook and only when a layer holds a `.shader`; the engine's own is `FindShaderToolPaths`, a test gives its own to cook with none
    using ShaderToolLocator = Optional<ShaderToolPaths> (*)();

    /// One file below the folder of a content root in one layer, as the cook, its verify and the loader see it
    struct ContentRootFile {
        Path relative;           ///< Relative to the root's folder, with `/`
        ContentPathClass kind;   ///< `ClassifyContentPath` of `relative`
        Path cookedForm;         ///< For an `Xml` document: `relative` with the binary suffix, where the cook writes it; empty otherwise
        bool bothForms = false;  ///< The layer holds both the source and the cooked form of this document: the cook and the loader refuse both
    };

    /**
     * @brief The files of @p folder (the root's folder inside one layer) in the order of `ListContentFiles`, classified by @p root
     *
     * The files of a hidden folder are left out: they are no content. The reason goes to @p error when the folder cannot be listed.
     */
    Vector<ContentRootFile> ListContentRootFiles(const ContentRoot& root, const Path& folder, String& error);

    /// `<cookedDir>/layer<layer>/<mount>/<folder>`: where the cook writes the documents of @p root that the layer @p layer of its mount holds
    Path CookedContentRootFolder(const Path& cookedDir, size_t layer, const ContentRoot& root);
    /**
     * @brief Cooks the `config` folders of @p fs into `<outDir>/layer<k>/config/`, one output folder per source layer (k = 0 for the lowest), and the content roots into `<outDir>/layer<k>/<mount>/`
     *
     * Each layer is walked recursively in sorted order, so the report and the bytes are the same for the same inputs. The output keeps
     * the relative paths, and a cooked layer replaces its source layer in the same place: the upper layer still wins, and the rule of
     * one stem per layer is the one of `ConfigManager`, with no merge step.
     *
     * - A `.xml` whose root element is `SceneManager` (a scene config) or `node` (a node file) is cooked by what the root says, before the
     *   registry is asked: the scene with its node references expanded as `LoadSceneManager` expands them (the node loader sees every layer of
     *   @p fs, `sourceRef` is kept), the node as the `SceneNode` it deserializes to. A content version that is not `kContentVersion`, an
     *   expansion error, an error or a warning of the read fails the file. A relative path is kept, so `<node ref="nodes/X"/>` finds
     *   `nodes/X.bin`.
     * - A `.xml` whose stem has a cooker in @p registry is parsed, read under `DiagnosticsMode::Error` (and strict values when the
     *   cooker asks) and written as `<stem>.bin` with a content stamp. Any finding, a file that does not parse or a cooker that wrote
     *   nothing makes the file `Failed` and no `.bin` is left for it; its `.xml` is never copied (a `.xml` beside a `.bin` of one stem
     *   is an error of `ConfigManager`).
     * - A `shaders/<Name>.shader` is compiled into every form (`Renderer/Shader/CLAUDE.md`) and written as `shaders/<Name>.shaderbin`, listed `Cooked`. Its source and its
     *   includes are looked up in every layer of @p fs, top first. A descriptor that fails in any form is `Failed` with the form, the stage and the tool's message, and writes
     *   nothing; a layer that holds a descriptor when @p locateShaderTools finds no `slangc` has one `Failed` row for all of them. A `.shader` and a `.shaderbin` of one stem
     *   in one layer is `Failed`.
     * - A file `IsSkippedByCook` names is not written and is listed as `Skipped`.
     * - Every other file is copied byte for byte and listed as `Copied`: a config no cooker claims (a by-hand reader, a game's own),
     *   other file types. A `.xml` that does not parse is `Failed` instead. Files whose name starts with a dot are left out.
     * - A `.xml` and a `.bin` of one stem in one source layer is `Failed`, as `ConfigManager` refuses it.
     * - Every root of @p roots is cooked the same way per layer of its mount into `<outDir>/layer<k>/<mount>/<folder>/` (`k` counts the
     *   layers of that mount): a document is read by `OpenContentXml` (strict), cooked by its type folder's cooker and written as
     *   `<name>.asset.bin`; only the part the root names is written. A `.asset.xml` outside a type folder, both forms of one document in one
     *   layer and any finding of the read make the file `Failed`; a `*.md` is `Skipped` and any other file is `Copied`. A row's `mount` and
     *   `path` (starting with the root's folder) say where it is.
     *
     * The cook owns `<outDir>/layer*`: it removes them first, so a file of an earlier cook that is gone from the source is gone from
     * the output. An @p outDir inside a `config` or `assets` layer (it would be scanned as content) or a layer inside @p outDir (the
     * removal would delete the source) is refused before anything is touched.
     *
     * The tools write into `<outDir>/.shader-work`, which the cook removes at its end. With @p shaderCache the compiles go through it (the same bytes as without; a
     * second cook of the same inputs runs no tool); none, the default, is hermetic.
     *
     * @param registry The cookers; the engine's own is `ContentCookRegistry::GetInstance()`
     * @param roots The content roots of the program (those of a game are in the process registry)
     */
    CookReport CookContent(const FileSystem& fs, const Path& outDir, const ContentCookRegistry& registry, ShaderToolLocator locateShaderTools = &FindShaderToolPaths,
                           ShaderCache* shaderCache = nullptr, const ContentRootRegistry& roots = ContentRootRegistry::GetInstance());

}  // namespace BECore
