#include "XmlTextRules.h"

namespace BECore {

    void AppendXmlEscaped(String& out, StringView value, char quote) {
        for (const char c : value) {
            if (c == '&') {
                out.append("&amp;");
            } else if (c == '<') {
                out.append("&lt;");
            } else if (c == quote) {
                out.append(quote == '"' ? "&quot;" : "&apos;");
            } else if (static_cast<uint8_t>(c) < AsciiText::kFirstPrintable) {
                AppendFormat(out, "&#{};", static_cast<int>(c));
            } else {
                out.push_back(c);
            }
        }
    }

}  // namespace BECore
