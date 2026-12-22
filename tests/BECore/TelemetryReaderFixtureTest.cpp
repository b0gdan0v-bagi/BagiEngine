#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Telemetry/TelemetryEvents.h>
#include <BECore/TelemetryTestSupport.h>
#include <gtest/gtest.h>

/// `tools/telemetry` reads the engine's records by the names of their members and is tested over fixtures: these hold the same names
/// as what the engine writes

namespace BECore::Tests {
    namespace {

        /// The names of the members of @p value and of the objects below it, `list[].name` for those in an array
        void AddMemberNames(const JsonView& value, const String& prefix, Set<String>& names) {
            for (const JsonMember member : value.Members()) {
                String name = prefix;
                String key;
                EXPECT_TRUE(member.key.ReadText(key));
                name += key;
                names.insert(name);
                for (const JsonView item : member.value.Items()) {
                    AddMemberNames(item, Format("{}[].", name), names);
                }
            }
        }

        String Joined(const Set<String>& names) {
            String joined;
            for (const String& name : names) {
                AppendFormat(joined, "{} ", name);
            }
            return joined;
        }

        /// Calls @p visit with the name of each line that is whole JSON, `start` included, and the object that holds its members
        void ForEachLine(StringView piece, FunctionRef<void(const String&, const JsonView&)> visit) {
            JsonTape tape;
            while (!piece.empty()) {
                const size_t end = piece.find('\n');
                const StringView line = piece.substr(0, end);
                piece.remove_prefix(end == StringView::npos ? piece.size() : end + 1);
                if (!tape.Parse(line).has_value()) {
                    continue;
                }
                const JsonView root(tape, 0);
                String name;
                const Optional<JsonView> event = root.Find("event");
                if (!event || !event->ReadText(name)) {
                    continue;
                }
                const Optional<JsonView> data = root.Find("data");
                visit(name, data ? *data : root);
            }
        }

        /// What the channel writes for one record of each kind, by the record's name; `start` is the first line of the piece
        HashMap<String, String> EngineNames() {
            TelemetryTestClock clock;
            Telemetry telemetry;
            telemetry.Open(MakeTelemetryOptions(clock));
            telemetry.SetConsent(TelemetryConsent::Granted);
            telemetry.Send(TelemetrySessionStarted{});
            telemetry.Send(TelemetrySessionLoaded{});
            telemetry.Send(TelemetrySessionSummary{.worst = {TelemetryWorstFrame{}}});
            telemetry.Send(TelemetryCrash{});
            telemetry.Send(TelemetryFeedback{.attachments = {TelemetryAttachment{}}});
            telemetry.Flush();

            HashMap<String, String> names;
            for (const TelemetryPiece& piece : telemetry.GetSealedPieces()) {
                ForEachLine(piece.bytes, [&names](const String& event, const JsonView& members) {
                    Set<String> found;
                    AddMemberNames(members, {}, found);
                    names[event] = Joined(found);
                });
            }
            return names;
        }

    }  // namespace

    TEST(TelemetryReaderFixtureTest, FixturesNameTheMembersTheEngineWrites) {
        const HashMap<String, String> engine = EngineNames();
        ASSERT_EQ(engine.size(), 6u);

        const Path folder = Path(__FILE__).Parent().Parent().Parent() / "tools" / "telemetry" / "tests" / "fixtures";
        Set<String> covered;
        const auto walked = WalkDirectory(folder.View(), WalkMode::Folder, [&](StringView file, FileKind) {
            const auto piece = ReadTextFile((folder / file).View());
            EXPECT_TRUE(piece.has_value()) << String(file).c_str();
            if (piece) {
                ForEachLine(*piece, [&](const String& event, const JsonView& members) {
                    const auto expected = engine.find(event);
                    if (expected == engine.end()) {
                        return;  // an app's own event
                    }
                    Set<String> found;
                    AddMemberNames(members, {}, found);
                    EXPECT_STREQ(Joined(found).c_str(), expected->second.c_str()) << String(file).c_str() << ": " << event.c_str();
                    covered.insert(event);
                });
            }
            return true;
        });
        ASSERT_TRUE(walked.has_value()) << walked.error().c_str();
        EXPECT_EQ(covered.size(), engine.size()) << "a record of the engine that no fixture holds";
    }

}  // namespace BECore::Tests
