#pragma once

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/Path.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <expected>
#include <functional>
#include <type_traits>

namespace BECore::ArtGenControl {

    // The error codes of the art generation methods (.claude/rules/control-artgen-api.md)
    inline constexpr StringView kBusyCode = "artgen_busy";
    inline constexpr StringView kNoRunCode = "artgen_no_run";
    inline constexpr StringView kNoVariantCode = "artgen_no_variant";
    inline constexpr StringView kAcceptFailedCode = "artgen_accept_failed";
    inline constexpr StringView kNoSetupCode = "artgen_no_setup";
    inline constexpr StringView kNoSetCode = "artgen_no_set";
    inline constexpr StringView kSetIncompleteCode = "artgen_set_incomplete";

    /// The error of a setup action that a cancel ends at once, one still queued or running with no service connected: the job of the setup reads it
    /// as cancelled, not failed
    inline constexpr StringView kSetupCancelledText = "cancelled";
    /// The errors of an action whose service no longer has it
    inline constexpr StringView kRunLostText = "the service lost the run";
    inline constexpr StringView kSetupLostText = "the service lost the setup action";

    inline ControlError InvalidParams(StringView message) {
        return ControlError{String(ControlErrors::kInvalidParams), String(message)};
    }

    inline ControlError MakeError(StringView code, String message) {
        return ControlError{String(code), std::move(message)};
    }

    inline String StringOr(JsonView object, StringView key, StringView fallback = {}) {
        auto value = GetParamString(object, key);
        return value ? std::move(*value) : String(fallback);
    }

    /// True when @p object has the member and it is not null (a client may send an optional param as null)
    inline bool IsGiven(JsonView object, StringView key) {
        return FindGivenParam(object, key).has_value();
    }

    /// The text of a JSON string value that is not a member of an object (an item of a list); nullopt for any other type
    inline Optional<String> AsString(JsonView value) {
        String text;
        if (!value.ReadText(text)) {
            return std::nullopt;
        }
        return text;
    }

    /// The `provider` of a request: where a comfyui preset runs. None when it is absent
    inline std::expected<Optional<ArtGenTarget>, String> ReadTargetParam(JsonView params) {
        if (!IsGiven(params, "provider")) {
            return Optional<ArtGenTarget>();
        }
        const Optional<String> name = GetParamString(params, "provider");
        if (name && StringView(*name) == kArtGenGpuProvider) {
            return Optional<ArtGenTarget>(ArtGenTarget::Gpu);
        }
        if (name && StringView(*name) == kArtGenDefaultProvider) {
            return Optional<ArtGenTarget>(ArtGenTarget::Service);
        }
        return std::unexpected(String("'provider' must be \"gpu\" or \"comfyui\""));
    }

    /// Reports to @p service that its call running now wrote @p field of the node's TComponent; nothing without a service or the component
    template <typename TComponent>
    void ReportUsedOn(ControlService* service, const SceneNode& node, StringView field) {
        if (service == nullptr) {
            return;
        }
        if (const auto component = node.GetComponent<TComponent>()) {
            ReportNodeTouched(*service, node, component->GetTypeMeta().typeName, field);
        }
    }

    inline Path RootPath(const String& root) {
        return Path(StringView(root));
    }

    /// "label: a, b"; nothing when @p names is empty. The parts are joined with "; "
    inline void AppendNames(String& text, StringView label, const Vector<String>& names) {
        if (names.empty()) {
            return;
        }
        String joined;
        for (const String& name : names) {
            joined += joined.empty() ? name : Format(", {}", name);
        }
        text += text.empty() ? Format("{}: {}", label, joined) : Format("; {}: {}", label, joined);
    }

    /// Wraps a handler of the session, a member or a free function over it, as a control method: a value is the reply, an error the failure.
    /// A handler answers the compact text of a document written by hand (a `String`, src/Widgets/ArtGen/CLAUDE.md, "The contract") or a reflected
    /// struct of ArtGenAnswers.h, which writes itself
    template <auto Method>
    void Register(ControlService& service, ArtGenSession& session, StringView name) {
        service.RegisterHandler(name, [&session](ControlCall& call) {
            auto result = std::invoke(Method, session, call.Params());
            if (result) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(*result)>, String>) {
                    call.Reply([&text = *result](JsonWriter& writer) { writer.Raw(text); });
                } else {
                    call.ReplyObject(*result);
                }
            } else {
                call.Fail(result.error());
            }
        });
    }

}  // namespace BECore::ArtGenControl
