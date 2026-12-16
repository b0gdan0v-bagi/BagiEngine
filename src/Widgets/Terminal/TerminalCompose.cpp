#include "TerminalCompose.h"

namespace BECore {

    namespace {

        constexpr StringView kBlanks = " \t\r\n";
        constexpr char kSeparator = ' ';

    }  // namespace

    StringView TrimComposeText(StringView text) {
        const size_t end = text.find_last_not_of(kBlanks);
        return end == StringView::npos ? StringView() : text.substr(0, end + 1);
    }

    ComposeInsert InsertIntoCompose(String& text, StringView piece, size_t maxBytes) {
        if (piece.empty()) {
            return ComposeInsert::Inserted;
        }
        const bool needsSeparator = !text.empty() && kBlanks.find(text.back()) == StringView::npos;
        const size_t added = piece.size() + (needsSeparator ? 1 : 0);
        if (text.size() + added > maxBytes) {
            return ComposeInsert::TooLong;
        }
        if (needsSeparator) {
            text.push_back(kSeparator);
        }
        text.append(piece.data(), piece.size());
        return ComposeInsert::Inserted;
    }

    String BuildComposeContext(TodoContextInput input, size_t maxBytes) {
        input.log.clear();
        return BuildTodoContext(input, maxBytes);
    }

}  // namespace BECore
