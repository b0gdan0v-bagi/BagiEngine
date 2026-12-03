#include "RoomStoreContract.h"

#include <Rooms/RoomLimits.h>
#include <random>

namespace BECore {

    namespace {

        bool SameRecord(const SeatedRecord& left, const SeatedRecord& right) {
            return left.data == right.data && left.number == right.number;
        }

        String Shown(const SeatedRecord& record) {
            const String number = record.number ? Format("{}", *record.number) : String("none");
            return Format("(data of {} bytes '{:.64}', number {})", record.data.size(), record.data, number);
        }

        /// A match of persons: an empty account is a guest
        SeatedMatch MakeMatch(String id, const Vector<String>& accounts) {
            SeatedMatch match;
            match.id = std::move(id);
            match.finished = true;
            for (const String& account : accounts) {
                match.seats.push_back(SeatedMatchSeat{true, account, SeatedSeatEnd::Present});
            }
            return match;
        }

        /// A rule that leaves @p wanted, one per seat, and puts what it was handed into @p seen
        SeatedRecordRule Leaving(Vector<SeatedRecord> wanted, Vector<SeatedRecord>* seen = nullptr) {
            return [wanted = std::move(wanted), seen](const SeatedMatch&, Span<SeatedRecord> records) {
                if (seen) {
                    seen->assign(records.begin(), records.end());
                }
                for (size_t seat = 0; seat < records.size() && seat < wanted.size(); ++seat) {
                    records[seat] = wanted[seat];
                }
                return true;
            };
        }

        /// An object of exactly @p bytes bytes
        String ObjectOfSize(size_t bytes) {
            const StringView head = R"({"p":")";
            const StringView tail = R"("})";
            String data(head);
            data.append(bytes - head.size() - tail.size(), 'a');
            data.append(tail.data(), tail.size());
            return data;
        }

        /// @p depth objects, one inside the other
        String ObjectOfDepth(size_t depth) {
            String data;
            for (size_t level = 1; level < depth; ++level) {
                data += R"({"d":)";
            }
            data += "{}";
            data.append(depth - 1, '}');
            return data;
        }

        class ContractRun {
        public:
            explicit ContractRun(IRoomStore& store) : _store(&store) {
                std::random_device random;
                _tag = Format("{:08x}{:08x}", random(), random());
            }

            void Use(IRoomStore& store) {
                _store = &store;
            }

            void Case(StringView name) {
                _case = String(name);
            }

            /// A game, an account or a match id that no other run has
            [[nodiscard]] String Name(StringView stem) const {
                return Format("{}-{}", stem, _tag);
            }

            bool Check(bool holds, StringView what) {
                if (!holds) {
                    _failures.push_back(Format("{}: {}", _case, what));
                }
                return holds;
            }

            /// Applies and expects the records of the accounts of the match, in seat order, to be @p expected
            void Applies(StringView what, StringView game, const SeatedMatch& match, const SeatedRecordRule& rule, const Vector<SeatedRecord>& expected) {
                const auto applied = _store->ApplyMatch(game, match, rule);
                if (!applied) {
                    Check(false, Format("{}: the match is refused: {} ({})", what, applied.error().code, applied.error().message));
                    return;
                }
                size_t index = 0;
                for (const SeatedMatchSeat& seat : match.seats) {
                    if (seat.account.empty()) {
                        continue;
                    }
                    if (!Check(index < applied->size() && (*applied)[index].account == seat.account, Format("{}: no record in the place of '{}'", what, seat.account)) ||
                        !Check(index < expected.size(), Format("{}: more accounts than expected", what))) {
                        return;
                    }
                    Check(SameRecord((*applied)[index].record, expected[index]),
                          Format("{}: '{}' is answered {}, not {}", what, seat.account, Shown((*applied)[index].record), Shown(expected[index])));
                    ++index;
                }
                Check(index == applied->size(), Format("{}: {} records for {} accounts", what, applied->size(), index));
            }

            void Refuses(StringView what, StringView game, const SeatedMatch& match, const SeatedRecordRule& rule) {
                const auto applied = _store->ApplyMatch(game, match, rule);
                Check(!applied && applied.error().code == RoomStoreErrors::kRecordRuleFailed, Format("{}: not refused with record_rule_failed", what));
            }

            void Holds(StringView what, StringView game, StringView account, const SeatedRecord& expected) {
                const auto read = _store->ReadRecord(game, account);
                if (!read) {
                    Check(false, Format("{}: the read fails: {} ({})", what, read.error().code, read.error().message));
                    return;
                }
                Check(SameRecord(*read, expected), Format("{}: '{}' holds {}, not {}", what, account, Shown(*read), Shown(expected)));
            }

            void Deletes(StringView what, StringView account) {
                const auto deleted = _store->DeleteAccount(account);
                Check(deleted.has_value(), Format("{}: the deletion fails", what));
            }

            [[nodiscard]] Vector<String> TakeFailures() {
                return std::move(_failures);
            }

        private:
            IRoomStore* _store;
            String _tag;
            String _case;
            Vector<String> _failures;
        };

        const SeatedRecord kNone;

        /// How many matches each of two stores applies on its own, and how many more both apply
        constexpr int kSharedRounds = 20;

        /// Adds one to the number of every account
        bool CountMatch(const SeatedMatch&, Span<SeatedRecord> records) {
            for (SeatedRecord& record : records) {
                record.number = record.number.value_or(0) + 1;
            }
            return true;
        }

        /// The matches of one of the two stores: in each round one that both have and one of its own, all of the same accounts
        void ApplyRounds(IRoomStore& store, StringView side, const ContractRun& run, StringView game, const Vector<String>& accounts, Vector<String>& failures) {
            const SeatedRecordRule rule = &CountMatch;
            for (int round = 0; round < kSharedRounds; ++round) {
                for (const String& id : {run.Name(Format("both-{}", round)), run.Name(Format("{}-{}", side, round))}) {
                    if (const auto applied = store.ApplyMatch(game, MakeMatch(id, accounts), rule); !applied) {
                        failures.push_back(Format("two stores at once: the {} store is refused: {} ({})", side, applied.error().code, applied.error().message));
                        return;
                    }
                }
            }
        }

        void CheckMatches(ContractRun& run) {
            const String game = run.Name("game");
            const String other = run.Name("other-game");
            // a quote in a value: a backend that pastes values into its statements breaks on it
            const String alice = run.Name("al'ice");
            const String bob = run.Name("bob");

            run.Case("a first match");
            SeatedMatch first = MakeMatch(run.Name("first"), {alice, bob, ""});
            first.seats.push_back(SeatedMatchSeat{});
            const SeatedRecord aliceFirst{R"({"wins":1})", 5};
            const SeatedRecord bobFirst{"{}", std::nullopt};
            // what is left for a guest and a computer is not stored, so it is not checked either
            const SeatedRecord unstored{"no object", 1};
            Vector<SeatedRecord> seen;
            run.Applies("apply", game, first, Leaving({aliceFirst, bobFirst, unstored, unstored}, &seen), {aliceFirst, bobFirst});
            run.Check(seen.size() == 4 && SameRecord(seen[0], kNone) && SameRecord(seen[1], kNone), "the rule gets an empty record for a new account");
            run.Holds("read", game, alice, aliceFirst);
            run.Holds("read", game, bob, bobFirst);

            run.Case("a second match");
            const SeatedMatch second = MakeMatch(run.Name("second"), {bob, alice});
            const SeatedRecord bobSecond{"", 7};
            const SeatedRecord aliceSecond{R"({"wins":2})", std::nullopt};
            run.Applies("apply", game, second, Leaving({bobSecond, aliceSecond}, &seen), {bobSecond, aliceSecond});
            run.Check(seen.size() == 2 && SameRecord(seen[0], bobFirst) && SameRecord(seen[1], aliceFirst), "the rule gets the old records in the order of the seats");
            run.Holds("a number without data", game, bob, bobSecond);
            run.Holds("data whose number was dropped", game, alice, aliceSecond);

            run.Case("a match applied again");
            const SeatedRecord again{R"({"again":true})", 100};
            run.Applies("the second", game, second, Leaving({again, again}), {bobSecond, aliceSecond});
            run.Applies("the first", game, first, Leaving({again, again}), {aliceSecond, bobSecond});
            run.Holds("read", game, alice, aliceSecond);

            run.Case("two games");
            run.Holds("before a match of the other", other, alice, kNone);
            const SeatedRecord elsewhere{R"({"elsewhere":1})", -3};
            run.Applies("apply", other, MakeMatch(run.Name("elsewhere"), {alice}), Leaving({elsewhere}, &seen), {elsewhere});
            run.Check(seen.size() == 1 && SameRecord(seen[0], kNone), "the rule of one game gets no record of another");
            run.Holds("the first game", game, alice, aliceSecond);

            run.Case("unknown names");
            run.Holds("an unknown account", game, run.Name("nobody"), kNone);
            run.Holds("an unknown game", run.Name("no-game"), alice, kNone);

            run.Case("a deleted account");
            run.Deletes("delete", alice);
            run.Holds("the first game", game, alice, kNone);
            run.Holds("the other game", other, alice, kNone);
            run.Holds("another account", game, bob, bobSecond);
            run.Applies("an old match does not bring it back", game, first, Leaving({again, again}), {kNone, bobSecond});
            run.Deletes("delete again", alice);
            run.Deletes("delete an unknown account", run.Name("nobody"));
        }

        void CheckRefusals(ContractRun& run) {
            const String game = run.Name("refusing-game");
            const SeatedRecord good{R"({"good":1})", 1};

            run.Case("a rule that refuses");
            const String carol = run.Name("carol");
            const SeatedMatch match = MakeMatch(run.Name("refused"), {carol});
            run.Refuses("false", game, match, [&good](const SeatedMatch&, Span<SeatedRecord> records) {
                records[0] = good;
                return false;
            });
            run.Holds("nothing is stored", game, carol, kNone);
            run.Applies("the id is not marked", game, match, Leaving({good}), {good});

            run.Case("data that may not be stored");
            // a NUL byte after the object: a database that ends a text there would keep another text than the rule left
            const Vector<String> refused = {
                "[1]", "1", R"("text")", "{", "{} {}", String("{}\0x", 4), ObjectOfSize(RoomLimits::kMaxRecordDataBytes + 1), ObjectOfDepth(RoomLimits::kMaxRecordJsonDepth + 1)};
            for (size_t index = 0; index < refused.size(); ++index) {
                const String first = run.Name(Format("first-{}", index));
                const String second = run.Name(Format("second-{}", index));
                const SeatedMatch bad = MakeMatch(run.Name(Format("bad-{}", index)), {first, second});
                const String what = Format("data {}", index);
                run.Refuses(what, game, bad, Leaving({good, SeatedRecord{refused[index], std::nullopt}}));
                run.Holds(what, game, first, kNone);
                run.Holds(what, game, second, kNone);
                run.Applies(what, game, bad, Leaving({good, good}), {good, good});
            }

            run.Case("data at the limits");
            const String dave = run.Name("dave");
            const String erin = run.Name("erin");
            const SeatedRecord largest{ObjectOfSize(RoomLimits::kMaxRecordDataBytes), std::nullopt};
            const SeatedRecord deepest{ObjectOfDepth(RoomLimits::kMaxRecordJsonDepth), std::nullopt};
            run.Applies("apply", game, MakeMatch(run.Name("limits"), {dave, erin}), Leaving({largest, deepest}), {largest, deepest});
            run.Holds("the largest", game, dave, largest);
            run.Holds("the deepest", game, erin, deepest);
        }

        void CheckValues(ContractRun& run) {
            const String game = run.Name("value-game");
            const String low = run.Name("low");
            const String high = run.Name("high");
            const String zero = run.Name("zero");

            run.Case("an empty record");
            run.Applies("a new account left empty", game, MakeMatch(run.Name("empty"), {low}), Leaving({kNone}), {kNone});
            run.Holds("read", game, low, kNone);
            const SeatedRecord some{"{}", 1};
            run.Applies("a record", game, MakeMatch(run.Name("some"), {low}), Leaving({some}), {some});
            run.Applies("emptied", game, MakeMatch(run.Name("emptied"), {low}), Leaving({kNone}), {kNone});
            run.Holds("read after it", game, low, kNone);

            run.Case("the numbers");
            const SeatedRecord lowest{"", std::numeric_limits<int64_t>::min()};
            const SeatedRecord highest{"", std::numeric_limits<int64_t>::max()};
            const SeatedRecord nought{"", 0};
            run.Applies("apply", game, MakeMatch(run.Name("numbers"), {low, high, zero}), Leaving({lowest, highest, nought}), {lowest, highest, nought});
            run.Holds("the lowest", game, low, lowest);
            run.Holds("the highest", game, high, highest);
            run.Holds("a zero is a number", game, zero, nought);

            run.Case("text");
            const SeatedRecord text{"{\"name\":\"\xC3\xA9 \xF0\x9F\x80\x84 '); --\",\"escaped\":\"\\u0000\\n\"}", std::nullopt};
            run.Applies("apply", game, MakeMatch(run.Name("text"), {low}), Leaving({text}), {text});
            run.Holds("byte for byte", game, low, text);
        }

    }  // namespace

    Vector<String> CheckRoomStoreContract(IRoomStore& store) {
        ContractRun run(store);
        run.Case("open");
        if (run.Check(store.Open().has_value() && store.Open().has_value(), "the store does not open")) {
            CheckMatches(run);
            CheckRefusals(run);
            CheckValues(run);
        }
        return run.TakeFailures();
    }

    Vector<String> CheckRoomStoreKeepsData(RoomStoreOpener open) {
        UniquePtr<IRoomStore> store = open();
        if (!store) {
            return {String("open: there is no store")};
        }
        ContractRun run(*store);
        const String game = run.Name("kept-game");
        const String account = run.Name("kept");
        const SeatedMatch match = MakeMatch(run.Name("kept-match"), {account});
        const SeatedRecord kept{R"({"kept":true})", 12};

        run.Case("a store written to");
        run.Applies("apply", game, match, Leaving({kept}), {kept});

        run.Case("the next store");
        // the first one is closed before the next is opened, as a server that restarts
        store.reset();
        store = open();
        if (!run.Check(store != nullptr, "there is no store")) {
            return run.TakeFailures();
        }
        run.Use(*store);
        run.Holds("read", game, account, kept);
        run.Applies("the match is known", game, match, Leaving({SeatedRecord{"{}", 13}}), {kept});
        run.Deletes("delete", account);

        run.Case("after a deletion");
        store.reset();
        store = open();
        if (!run.Check(store != nullptr, "there is no store")) {
            return run.TakeFailures();
        }
        run.Use(*store);
        run.Holds("read", game, account, kNone);
        return run.TakeFailures();
    }

    Vector<String> CheckRoomStoreSharedByTwo(RoomStoreOpener open) {
        const UniquePtr<IRoomStore> first = open();
        const UniquePtr<IRoomStore> second = open();
        // one after the other: what is checked is the writing, not the making of a database by two at once
        if (!first || !second || !first->Open() || !second->Open()) {
            return {String("two stores at once: they do not open")};
        }
        ContractRun run(*first);
        const String game = run.Name("shared-game");
        const Vector<String> accounts = {run.Name("shared-a"), run.Name("shared-b")};
        Vector<String> firstFailures;
        Vector<String> secondFailures;
        Thread other("Second store", [&] { ApplyRounds(*second, "second", run, game, accounts, secondFailures); });
        ApplyRounds(*first, "first", run, game, accounts, firstFailures);
        other.join();

        run.Case("two stores at once");
        const SeatedRecord counted{"", 3 * kSharedRounds};
        for (const String& account : accounts) {
            run.Holds("each match once", game, account, counted);
        }
        Vector<String> failures = run.TakeFailures();
        failures.insert(failures.end(), firstFailures.begin(), firstFailures.end());
        failures.insert(failures.end(), secondFailures.begin(), secondFailures.end());
        return failures;
    }

}  // namespace BECore
