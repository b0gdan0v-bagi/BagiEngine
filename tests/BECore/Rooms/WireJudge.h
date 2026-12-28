#pragma once

#include <BECore/Control/ControlParams.h>
#include <BECore/Format/Format.h>
#include <Common/JsonDoc.h>
#include <Rooms/RoomProtocol.h>
#include <algorithm>

namespace BECore::Tests {

    /**
     * @brief The judge of the socket scenarios: what a client may know of the demo card game, decided from the text it received.
     *
     * The test cannot look at the game inside the hub (it runs in the server's thread, behind the sockets), so the judge works from the
     * wire alone. A card id is `c<digit>_<digit>`, matched as a whole token. A message to the client of seat S may name the ids
     * `c<S>_*` (its own hand) and the ids in its own `view.table` (played, so public); any other id is a leak. It runs on every text
     * frame a client received, whatever its type.
     *
     * A player chooses its name and may make it look like a card, so an id inside `lobby.seats[].name` or `rooms.rooms[].host` is not
     * judged. Only that occurrence: the same id anywhere else in the message is still a leak.
     *
     * `tools/rooms/smoke.py` holds the same rule in Python: change both together.
     */

    namespace WireJudgeDetail {

        inline bool IsWordCharacter(char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        }

        inline bool IsDigit(char c) {
            return c >= '0' && c <= '9';
        }

    }  // namespace WireJudgeDetail

    /// Every card id (`c<digit>_<digit>`, a whole token: "c1_20" and "xc1_2" are not ids) that @p text mentions, in order
    inline Vector<String> FindCardIds(StringView text) {
        using namespace WireJudgeDetail;
        constexpr size_t kIdLength = 4;
        Vector<String> ids;
        for (size_t at = 0; at + kIdLength <= text.size(); ++at) {
            if (text[at] != 'c' || !IsDigit(text[at + 1]) || text[at + 2] != '_' || !IsDigit(text[at + 3])) {
                continue;
            }
            const bool startsToken = at == 0 || !IsWordCharacter(text[at - 1]);
            const bool endsToken = at + kIdLength == text.size() || !IsWordCharacter(text[at + kIdLength]);
            if (startsToken && endsToken) {
                ids.emplace_back(text.substr(at, kIdLength));
            }
        }
        return ids;
    }

    namespace WireJudgeDetail {

        /// The card ids inside the players' names of a message, each as often as the names hold it
        inline Vector<String> FindCardIdsInNames(JsonView message) {
            Vector<String> ids;
            const Optional<String> type = GetParamString(message, "type");
            if (!type) {
                return ids;
            }
            StringView list;
            StringView member;
            if (*type == RoomMessageTypes::kLobby) {
                list = "seats";
                member = "name";
            } else if (*type == RoomMessageTypes::kRooms) {
                list = "rooms";
                member = "host";
            } else {
                return ids;
            }
            const Optional<JsonView> entries = FindParam(message, list);
            if (!entries) {
                return ids;
            }
            for (const JsonView entry : entries->Items()) {
                const Optional<JsonView> name = FindParam(entry, member);
                if (name && name->IsString()) {
                    for (String& id : FindCardIds(name->Raw())) {
                        ids.push_back(std::move(id));
                    }
                }
            }
            return ids;
        }

    }  // namespace WireJudgeDetail

    /// The card ids @p text names that the client of @p seat (-1: a client that has no seat yet) may not know, in order
    inline Vector<String> FindLeakedCardIds(StringView text, int seat) {
        Vector<String> allowedTable;
        Vector<String> inNames;
        const JsonDoc document(text);
        if (document.Root().IsObject()) {
            inNames = WireJudgeDetail::FindCardIdsInNames(document.Root());
            const Optional<JsonView> view = FindParam(document.Root(), "view");
            const Optional<JsonView> table = view && view->IsObject() ? FindParam(*view, "table") : std::nullopt;
            if (table) {
                allowedTable = FindCardIds(table->Raw());
            }
        }
        const String ownPrefix = seat >= 0 ? Format("c{}_", seat) : String();
        Vector<String> leaked;
        for (const String& id : FindCardIds(text)) {
            const auto named = std::find(inNames.begin(), inNames.end(), id);
            if (named != inNames.end()) {
                inNames.erase(named);
                continue;
            }
            const bool own = !ownPrefix.empty() && StringView(id).starts_with(ownPrefix);
            const bool played = std::find(allowedTable.begin(), allowedTable.end(), id) != allowedTable.end();
            if (!own && !played) {
                leaked.push_back(id);
            }
        }
        return leaked;
    }

}  // namespace BECore::Tests
