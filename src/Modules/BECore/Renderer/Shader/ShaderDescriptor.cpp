#include "ShaderDescriptor.h"

#include <BECore/Reflection/StrictDocument.h>
#include <BECore/Utils/AsciiText.h>
#include <Generated/ShaderDescriptor.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kRootName = "Shader";
        constexpr char kDefineValueSeparator = '=';

        bool IsIdentifier(StringView text) {
            if (text.empty() || AsciiText::IsDigit(text.front())) {
                return false;
            }
            for (const char letter : text) {
                if (!AsciiText::IsAlpha(letter) && !AsciiText::IsDigit(letter) && letter != '_') {
                    return false;
                }
            }
            return true;
        }

        /// A file name in `config/shaders/`: nothing that reaches another folder, and no blank that would split an argument
        bool IsPlainFileName(StringView text) {
            if (text.empty() || text == "." || text == "..") {
                return false;
            }
            for (const char letter : text) {
                if (letter == '/' || letter == '\\' || letter == ':' || static_cast<unsigned char>(letter) <= ' ') {
                    return false;
                }
            }
            return true;
        }

        void CheckDefines(StringView key, const Vector<String>& defines, Vector<String>& findings) {
            for (size_t i = 0; i < defines.size(); ++i) {
                const StringView define = defines[i];
                const size_t separator = define.find(kDefineValueSeparator);
                const StringView name = define.substr(0, separator);
                const StringView value = separator == StringView::npos ? StringView() : define.substr(separator + 1);
                const bool valueBad = separator != StringView::npos && (value.empty() || value.find_first_of(" \t\r\n") != StringView::npos);
                if (!IsIdentifier(name) || valueBad) {
                    findings.push_back(Format("{}[{}]: '{}' is not NAME or NAME=value", key, i, define));
                }
            }
        }

        void CheckParameters(const Vector<ShaderParameterDescriptor>& parameters, Vector<String>& findings) {
            for (size_t i = 0; i < parameters.size(); ++i) {
                const ShaderParameterDescriptor& parameter = parameters[i];
                if (!IsIdentifier(parameter.name)) {
                    findings.push_back(Format("parameters[{}]: '{}' is not a field name", i, parameter.name));
                } else if (std::ranges::find(parameters.begin(), parameters.begin() + i, parameter.name, &ShaderParameterDescriptor::name) != parameters.begin() + i) {
                    findings.push_back(Format("parameters[{}]: '{}' is listed twice", i, parameter.name));
                }
                if (!std::isfinite(parameter.x) || !std::isfinite(parameter.y) || !std::isfinite(parameter.z) || !std::isfinite(parameter.w)) {
                    findings.push_back(Format("parameters[{}]: the default of '{}' is not finite", i, parameter.name));
                }
            }
        }

    }  // namespace

    Vector<String> FindShaderDescriptorFindings(const ShaderDescriptor& descriptor) {
        Vector<String> findings;
        if (descriptor.source.empty()) {
            findings.push_back(String("source: is empty"));
        } else if (!IsPlainFileName(descriptor.source)) {
            findings.push_back(Format("source: '{}' is not a file name of config/shaders", descriptor.source));
        }
        if (descriptor.vertexEntry.empty()) {
            findings.push_back(String("vertexEntry: is empty"));
        } else if (!IsIdentifier(descriptor.vertexEntry)) {
            findings.push_back(Format("vertexEntry: '{}' is not an entry point name", descriptor.vertexEntry));
        }
        if (!descriptor.fragmentEntry.empty() && !IsIdentifier(descriptor.fragmentEntry)) {
            findings.push_back(Format("fragmentEntry: '{}' is not an entry point name", descriptor.fragmentEntry));
        }
        CheckDefines("defines", descriptor.defines, findings);
        CheckDefines("webGlDefines", descriptor.webGlDefines, findings);
        CheckParameters(descriptor.parameters, findings);
        return findings;
    }

    std::expected<ShaderDescriptor, Vector<String>> ReadShaderDescriptor(StringView xmlText) {
        XmlDocument document;
        ShaderDescriptor descriptor;
        Vector<String> findings;
        if (!ReadStrictDocument(document, xmlText, kRootName, descriptor, findings)) {
            return std::unexpected(std::move(findings));
        }
        for (String& finding : FindShaderDescriptorFindings(descriptor)) {
            findings.push_back(std::move(finding));
        }
        if (!findings.empty()) {
            return std::unexpected(std::move(findings));
        }
        return descriptor;
    }

}  // namespace BECore
