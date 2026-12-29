#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <Widgets/Todo/TodoLogin.h>
#include <expected>

namespace BECore {

    /**
     * The code of a sign-in file of the person: a private JSON object with the `url` of a service and the `token` that speaks for them. No
     * sentence here quotes the text of a file.
     */

    /// A rule for the address of a service; the result is the form that is stored and requested, the error a sentence for the person
    using SignInAddressRule = std::expected<String, String> (*)(StringView url);

    struct SignInKeys {
        String url;
        TodoSecret token;
    };

    /// The text of @p fileName in @p userDirectory: none when there is no folder or no file (`ReadUserFile`), an error sentence for a file that
    /// cannot be read, is over @p maxBytes or that others can read (`IsPrivateFile`)
    [[nodiscard]] std::expected<Optional<String>, String> ReadSignInFile(const Path& userDirectory, StringView fileName, size_t maxBytes);

    /// IsTodoHeaderToken with a sentence that names @p fileName
    [[nodiscard]] std::expected<void, String> CheckSignInToken(StringView token, StringView fileName);

    /// `url` by @p rule and `token` that a header can hold (IsTodoHeaderToken) of @p root; the errors name @p fileName
    [[nodiscard]] std::expected<SignInKeys, String> ReadSignInKeys(JsonView root, StringView fileName, SignInAddressRule rule);

    /// Writes @p members with `url` and `token` as @p fileName of @p userDirectory, readable by the user alone. The caller has checked both
    [[nodiscard]] std::expected<void, String> WriteSignInFile(const Path& userDirectory, StringView fileName, JsonMemberMap members, StringView url, const TodoSecret& token);

}  // namespace BECore
