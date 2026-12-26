#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Scripting/ScriptFields.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/Singleton.h>

namespace BECore {

    /// What the source of a script declares
    struct ScriptDeclarationSet {
        Vector<ScriptFieldDecl> fields;
        Vector<ScriptFieldProblem> problems;
        /// False for a source that does not parse: `fields` says nothing about it then, and `problems` holds the syntax errors
        bool parsed = false;
    };

    /**
     * @brief Reads the literal `fields` table of the class @p source returns (`return { ... }` or `local X = { ... } return X`), running nothing
     *
     * A field is `name = literal` (a number, a string, a boolean, `vector.create(x, y, z)`) or a table of declaration keys: `type`, `default`, `min`, `max`, `options`, `tooltip` and `optional`. One
     * that is not understood or has a taken name is left out with a problem, the others stay; `fields` of another shape is a problem and no field.
     */
    [[nodiscard]] ScriptDeclarationSet ParseScriptDeclarations(StringView source);

    /**
     * @brief The declarations of the script files, one schema per virtual path, shared by all that use the script
     *
     * A schema lives while somebody holds it and watches its file meanwhile. A file that is gone or does not parse leaves it with the fields it had, one that never parsed with none and marked unread.
     * Main thread only.
     */
    class ScriptDeclarations final : public Singleton<ScriptDeclarations> {
    public:
        /// The schema of the script at @p path. The file is read for a new one, and for one that no read has given its text yet
        [[nodiscard]] IntrusivePtr<ScriptFieldSchema> Get(StringView path);

        /// Reads the file of a held schema again; nothing for a path nobody holds
        void Refresh(StringView path);

    private:
        class DeclaredSchema;

        /// The schemas alive, by path
        HashMap<String, DeclaredSchema*> _schemas;
    };

}  // namespace BECore
