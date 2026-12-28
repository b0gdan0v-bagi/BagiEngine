#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/Terminal/TerminalKeyMap.h>
#include <cstdint>

namespace BECore {

    /// How many characters, spaces aside, make an input a message: a key that answers a menu of the program is one
    inline constexpr uint32_t kAttachmentMinTyped = 2;

    /// Sets @p out to @p text with a space for every control character and line separator: a text from data pasted so cannot press Enter or end the paste
    void CleanPastedText(String& out, StringView text);

    /**
     * @brief What goes with the next message of one agent chat: the selected node's path or the file chosen last, and whether there is a message to go with
     *
     * The program's input box cannot be read, so the message is what the keys and pastes of the person made of it since it was last sent (Enter) or
     * dropped (Esc, Ctrl+C). A chord that takes out more than one character (Ctrl+U, Ctrl+W, Ctrl+K, Backspace with Ctrl or Alt) leaves an unknown
     * rest, so the count starts again while a command stays one. Whatever is in doubt sends nothing: fewer than `kAttachmentMinTyped` characters; a
     * line that starts as a command of the program (`/`, `!`, `#`: the path would be its argument, and after `!` a shell's); an Enter after `\` (a new
     * line) or in a word that starts with `@` (it takes a completion), after which counting goes on.
     *
     * A path comes from data: what is held, shown and pasted has a space for every control character and line separator.
     */
    class AgentAttachment {
    public:
        /// The person chose the node at @p path, which attaches it, also after a detach; the path already held is no new choice. An empty path (nothing is
        /// selected) drops the node and leaves a chosen file
        void ChooseNode(StringView path);
        /// The chosen node is at @p path now (renamed or moved): no new choice
        void MoveNode(StringView path);
        /// The same as `ChooseNode` for a file
        void ChooseFile(StringView path);
        /// Nothing goes until another is chosen
        void Detach() {
            _current = nullptr;
        }

        /// What would go with a message, empty for nothing
        [[nodiscard]] StringView GetPath() const {
            return _current != nullptr ? StringView(*_current) : StringView();
        }

        /// Characters the person typed or pasted into the program
        void NoteTyped(StringView utf8);

        /**
         * @brief A key press about to go to the program
         *
         * @return what to paste right before it, empty for nothing; only an Enter with no modifier gets one. The view lives until the next call
         */
        [[nodiscard]] StringView NoteStroke(const TerminalKeyStroke& stroke);

        /// The program's input is empty: a new program, or the person dropped what was typed
        void Forget();

    private:
        [[nodiscard]] StringView TakeMention();
        /// An unknown part of the input is gone
        void NoteLineEdit();

        String _nodePath;
        String _filePath;
        String _scratch;  // a path being cleaned before it is compared
        String _mention;  // what the last `NoteStroke` answered
        const String* _current = nullptr;
        uint32_t _typed = 0;  // characters of the input, spaces aside
        char32_t _last = 0;
        bool _command = false;
        bool _lineStart = true;
        bool _wordStart = true;
        bool _completing = false;  // the last word starts with `@`
        bool _partial = false;     // a chord took out an unknown part: the input may hold more than was counted
    };

}  // namespace BECore
