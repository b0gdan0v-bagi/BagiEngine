#pragma once

#include <BECore/Renderer/Shader/ShaderCompile.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /// The names of the `.slang` and `.slangh` files directly in @p folder, sorted
    [[nodiscard]] std::expected<Vector<String>, String> ListShaderTexts(StringView folder);

    /**
     * @brief The files a compile of a request reads, so that the top layer's file of a name wins for every `#include`
     *
     * `slangc` looks for a quoted include beside the including file before any `-I` folder, so in place an upper layer's `.slangh` loses to the
     * one that lies beside an engine source or include. When an include name is in more than one of the request's folders, every `.slang` and
     * `.slangh` is copied into a folder of its own inside the work folder, the top layer winning, and `Request()` reads that folder. Else
     * `Request()` is the request as it is. The copies go with the object, and the request outlives it.
     */
    class ShaderSourceView {
    public:
        explicit ShaderSourceView(const ShaderCompileRequest& request) : _original(request) {}
        ~ShaderSourceView();
        ShaderSourceView(const ShaderSourceView&) = delete;
        ShaderSourceView& operator=(const ShaderSourceView&) = delete;

        /// Makes the copies when they are needed. A request that names no source, work folder or tool is left to the compile, which says so
        [[nodiscard]] std::expected<void, String> Open();

        [[nodiscard]] const ShaderCompileRequest& Request() const {
            return _merged ? *_merged : _original;
        }

        /// @p message of a compile of `Request()`, with each copy it names replaced by the file it is a copy of, which is what a person opens
        [[nodiscard]] String NameRealFiles(String message) const;

    private:
        struct Copy {
            String path;
            String realPath;
        };

        const ShaderCompileRequest& _original;
        Optional<ShaderCompileRequest> _merged;
        String _folder;
        Vector<Copy> _copies;
    };

}  // namespace BECore
