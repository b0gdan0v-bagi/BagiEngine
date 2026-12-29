#include "ArtInboxControl.h"

#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneNode.h>
#include <Generated/ArtInboxControl.gen.hpp>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        ControlError NoOrder(StringView order) {
            return MakeError(kArtInboxNoOrderCode, Format("no order '{}' (artgen_inbox lists them)", order));
        }

        const ArtInboxVariant* VariantOf(const ArtInboxOrder& order, int64_t seed) {
            const auto it = std::find_if(order.variants.begin(), order.variants.end(), [seed](const ArtInboxVariant& variant) { return variant.seed == seed; });
            return it != order.variants.end() ? &*it : nullptr;
        }

        ControlError NoVariant(StringView order, int64_t seed) {
            return MakeError(kNoVariantCode, Format("the order '{}' has no variant of seed {}", order, seed));
        }

        ArtInboxRowAnswer RowOf(const ArtInbox& inbox, const ArtInboxOrder& order) {
            ArtInboxRowAnswer row;
            const ArtInboxMark* mark = inbox.State().Find(StringView(order.id));
            if (mark != nullptr && !mark->accepted.empty()) {
                row.accepted = mark->accepted;
            }
            row.chosen = inbox.ChosenOf(order);
            row.count = order.variants.size();
            row.date = order.date;
            row.id = order.id;
            row.kind = order.kind;
            if (!order.madeFor.empty()) {
                row.madeFor = order.madeFor;
            }
            row.preset = order.preset;
            row.seen = mark != nullptr && mark->seen;
            if (!order.set.empty()) {
                row.set = order.set;
                row.job = order.job;
            }
            row.source = order.sourceTitle;
            row.subject = order.subject;
            return row;
        }

    }  // namespace

    ArtInbox& ArtGenSession::GetInbox() {
        const bool ended = _run.state == ArtGenRunState::Done || _run.state == ArtGenRunState::Failed || _run.state == ArtGenRunState::Cancelled;
        // A new id with no end yet rescans too: the run before it may have ended unseen (the next job of a set starts at once)
        if (_run.id != _inboxRunId || ended != _inboxRunEnded) {
            _inboxRunId = _run.id;
            _inboxRunEnded = ended;
            _inbox.Rescan();
        }
        return _inbox;
    }

    void ArtGenSession::EnableArtInboxServer(UniquePtr<IArtGenGpuTransport> transport, const Path& userDirectory) {
        if (!_inboxServer) {
            _inboxServer = MakeUnique<ArtInboxServer>(_inbox, std::move(transport), userDirectory);
        }
    }

    void ArtGenSession::TickArtInbox(std::chrono::steady_clock::time_point now) {
        _inbox.Update(now);
        if (_inboxServer) {
            // The client's version moves with every sign-in, which the address alone does not show
            const ArtGenGpuClient* client = GetGpuClient();
            _inboxServer->Tick(now, GetGpuAddress(), client != nullptr ? client->GetVersion() : 0);
        }
    }

    std::expected<void, ControlError> ArtGenSession::SetInboxChoice(StringView orderId, Optional<int64_t> seed, ArtInboxChoice choice) {
        ArtInbox& inbox = GetInbox();
        const ArtInboxOrder* order = inbox.Find(orderId);
        if (order == nullptr) {
            return std::unexpected(NoOrder(orderId));
        }
        if (seed && VariantOf(*order, *seed) == nullptr) {
            return std::unexpected(NoVariant(orderId, *seed));
        }
        if (!seed && choice == ArtInboxChoice::Chosen) {
            return std::unexpected(InvalidParams("'seed' is required to choose"));
        }
        bool picked = false;
        if (choice == ArtInboxChoice::Chosen && !order->set.empty()) {
            ArtGenSwitch write;
            switch (PickVariant(StringView(order->set), StringView(order->job), *seed, &write)) {
                case ArtGenSetEdit::Ok:
                    picked = true;
                    break;
                case ArtGenSetEdit::NoVariant:
                    return std::unexpected(MakeError(kNoVariantCode, Format("the job '{}' takes no pick of seed {} (a kept row is final)", order->job, *seed)));
                case ArtGenSetEdit::WriteFailed:
                    return std::unexpected(MakeError(kAcceptFailedCode, std::move(write.error)));
                case ArtGenSetEdit::NoSet:
                    // A set that appeared after the app was opened: the choice is kept here only
                    break;
            }
        }
        // A pick is noted by PickVariant itself
        if (picked) {
            return {};
        }
        if (const auto done = inbox.SetChoice(orderId, seed, choice); !done) {
            return std::unexpected(MakeError(kAcceptFailedCode, done.error()));
        }
        AskGpuFrame();  // the server's reader sends it
        return {};
    }

    std::expected<ArtInboxFound, ControlError> ArtGenSession::FindInboxVariant(StringView orderId, int64_t seed) {
        const ArtInboxOrder* order = GetInbox().Find(orderId);
        if (order == nullptr) {
            return std::unexpected(NoOrder(orderId));
        }
        const ArtInboxVariant* variant = VariantOf(*order, seed);
        if (variant == nullptr) {
            return std::unexpected(NoVariant(orderId, seed));
        }
        ArtInboxFound found;
        found.variant = ArtGenVariant{variant->seed, variant->path, variant->recordPath, variant->kind};
        found.presetData = variant->recordPath.empty() ? String() : ArtInboxPresetDataOf(StringView(variant->recordPath));
        found.ofSet = !order->set.empty() && FindSet(StringView(order->set)) != nullptr;
        return found;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptInboxVariant(StringView orderId, int64_t seed, const ArtInboxAcceptRequest& request) {
        const auto found = FindInboxVariant(orderId, seed);
        if (!found) {
            return std::unexpected(found.error());
        }
        const ArtInboxOrder& order = *_inbox.Find(orderId);
        const ArtGenVariant& variant = found->variant;
        const auto accept = [&]() -> std::expected<ArtGenAcceptAnswer, ControlError> {
            if (variant.IsModel()) {
                return AcceptModelVariant(variant, StringView(request.name), request.useOnSelected);
            }
            if (variant.IsAudio()) {
                return AcceptSoundVariant(variant, ArtGenSoundTarget{request.name, request.clip}, request.sound.value_or(ArtGenSoundSettings{}), request.useOnSelected);
            }
            if (found->ofSet) {
                const auto node = NodeToUse(request.useOnSelected);
                if (!node) {
                    return std::unexpected(node.error());
                }
                auto accepted = WriteSetVariant(StringView(order.set), StringView(order.job), seed, StringView(request.name), *node);
                if (accepted && *node != nullptr && _registeredOn != nullptr) {
                    if (const auto sprite = (*node)->GetComponent<SpriteRendererComponent>()) {
                        ReportNodeTouched(*_registeredOn, **node, sprite->GetTypeMeta().typeName, "spriteId");
                    }
                }
                return accepted;
            }
            return AcceptImageVariant(variant, StringView(request.name), request.useOnSelected, request.image ? *request.image : ImageSettingsOf(StringView(found->presetData), {}),
                                      request.atlas ? *request.atlas : AtlasOf(StringView(found->presetData), {}));
        };
        auto accepted = accept();
        if (!accepted) {
            return accepted;
        }
        if (!order.madeFor.empty()) {
            accepted->madeFor = order.madeFor;
        }
        const String& name = request.clip.empty() ? request.name : request.clip;
        // The app has the file already, so a state that cannot be written only loses the mark
        if (const auto noted = _inbox.NoteAccepted(orderId, seed, StringView(name)); !noted) {
            LOG_WARNING("Art inbox: the accept of '{}' is not noted: {}", name, noted.error());
        }
        AskGpuFrame();  // the accept is a choice, which the server's reader sends
        return accepted;
    }

    std::expected<ArtInboxAnswer, ControlError> ArtGenSession::HandleInbox(JsonView params) {
        const bool hasOrder = IsGiven(params, "order");
        if (!hasOrder && (IsGiven(params, "seed") || IsGiven(params, "choice"))) {
            return std::unexpected(InvalidParams("'seed' and 'choice' go with 'order'"));
        }
        ArtInbox& inbox = GetInbox();
        if (GetParamBool(params, "refresh").value_or(false)) {
            inbox.Rescan();
            if (_inboxServer) {
                _inboxServer->Refresh();
                AskGpuFrame();
            }
        }
        if (IsGiven(params, "get")) {
            const auto remote = GetParamString(params, "get");
            if (!remote || hasOrder) {
                return std::unexpected(InvalidParams("'get' is the id of a remote order, without 'order'"));
            }
            if (!_inboxServer || !_inboxServer->Get(StringView(*remote))) {
                return std::unexpected(MakeError(kArtInboxNoOrderCode, Format("no remote order '{}' (artgen_inbox lists them)", *remote)));
            }
            AskGpuFrame();
        }
        ArtInboxAnswer answer;
        if (!inbox.GetNotice().empty()) {
            answer.notice = inbox.GetNotice();
        } else if (_inboxServer && !_inboxServer->GetNotice().empty()) {
            answer.notice = _inboxServer->GetNotice();
        }
        if (!hasOrder) {
            if (_inboxServer && !_inboxServer->Remote().empty()) {
                Vector<ArtInboxRemoteAnswer>& remote = answer.remote.emplace();
                for (const ArtInboxRemoteOrder& order : _inboxServer->Remote()) {
                    ArtInboxRemoteAnswer& row = remote.emplace_back();
                    row.fetching = order.IsTaken();
                    row.id = order.id;
                    if (!order.ofThisApp && !order.app.empty()) {
                        row.madeFor = order.app;
                    }
                }
            }
            Vector<ArtInboxRowAnswer>& rows = answer.orders.emplace();
            const size_t count = std::min(inbox.Orders().size(), kArtInboxMaxRows);
            for (size_t index = 0; index < count; ++index) {
                rows.push_back(RowOf(inbox, inbox.Orders()[index]));
            }
            answer.total = inbox.Orders().size();
            return answer;
        }

        const auto id = GetParamString(params, "order");
        if (!id) {
            return std::unexpected(InvalidParams("'order' must be a string"));
        }
        if (IsGiven(params, "choice")) {
            const Optional<ArtInboxChoice> choice = ParseArtGenGpuChoice(StringView(StringOr(params, "choice")));
            if (!choice) {
                return std::unexpected(InvalidParams("'choice' must be \"chosen\", \"rejected\" or \"none\""));
            }
            const Optional<int64_t> seed = GetParamInt(params, "seed");
            if (IsGiven(params, "seed") && !seed) {
                return std::unexpected(InvalidParams("'seed' must be an integer"));
            }
            if (const auto done = SetInboxChoice(StringView(*id), seed, *choice); !done) {
                return std::unexpected(done.error());
            }
            if (const ArtInboxOrder* chosen = inbox.Find(StringView(*id)); chosen != nullptr) {
                answer.unsaved = UnsavedOf(StringView(chosen->set));
            }
        }
        const ArtInboxOrder* order = inbox.Find(StringView(*id));
        if (order == nullptr) {
            return std::unexpected(NoOrder(StringView(*id)));
        }
        // The answer is the state now; what the server holds arrives later
        if (_inboxServer) {
            _inboxServer->Look(StringView(order->id));
            AskGpuFrame();
        }
        answer.order = RowOf(inbox, *order);
        Vector<ArtInboxVariantAnswer>& variants = answer.variants.emplace();
        for (const ArtInboxVariant& variant : order->variants) {
            ArtInboxVariantAnswer& row = variants.emplace_back();
            row.chosen = inbox.IsChosen(*order, variant.seed);
            row.kind = variant.kind;
            row.path = variant.path;
            if (!variant.recordPath.empty()) {
                row.provenance = variant.recordPath;
            }
            row.rejected = inbox.IsRejected(StringView(order->id), variant.seed);
            row.seed = variant.seed;
        }
        return answer;
    }

    void ArtGenSession::RegisterInboxControl(ControlService& service) {
        Register<&ArtGenSession::HandleInbox>(service, *this, "artgen_inbox");
        service.DescribeMethod(
            "artgen_inbox",
            ControlMethodInfo{"The art that has arrived in the app, from every source (artgen/out): without order the orders newest first, and as remote the done ones of the GPU "
                              "server that are not here; with order its variants; with choice also chooses, rejects or takes that back. artgen_accept with order writes a variant "
                              "into the app",
                              {ControlParamInfo{"order", "string", false, "the id of an order of the list"},
                               ControlParamInfo{"seed", "integer", false, "a variant of the order; missing with choice rejected or none: the whole order"},
                               ControlParamInfo{"choice", "string", false, "chosen, rejected or none"}, ControlParamInfo{"refresh", "boolean", false, "read artgen/out again and ask the server"},
                               ControlParamInfo{"get", "string", false, "the id of a remote order whose files are to be taken"}}});
    }

}  // namespace BECore
