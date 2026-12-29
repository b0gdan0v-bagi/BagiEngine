#include "ArtGenSet.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/Provider/ArtGenProvider.h>
#include <cstdio>

namespace BECore {

    namespace {

        constexpr StringView kDefaultSetPrefix = "set";
        // "-yyyymmdd-hhmmss"
        constexpr size_t kSetNameSuffixLength = 16;
        constexpr char kCommentMark = '#';
        constexpr char kNameSeparator = ':';

        bool IsBlank(char c) {
            return c == ' ' || c == '\t' || c == '\r';
        }

        StringView Trim(StringView text) {
            while (!text.empty() && IsBlank(text.front())) {
                text.remove_prefix(1);
            }
            while (!text.empty() && IsBlank(text.back())) {
                text.remove_suffix(1);
            }
            return text;
        }

        bool IsNameChar(char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        }

        bool IsKind(StringView kind) {
            return kind == kKindImage || kind == kKindAudio || kind == kKindModel;
        }

        struct Civil {
            int year = 0;
            int month = 0;
            int day = 0;
            int hour = 0;
            int minute = 0;
            int second = 0;
        };

        /// UTC, so a name does not depend on the machine's zone
        Civil ToCivil(std::chrono::system_clock::time_point time) {
            const auto day = std::chrono::floor<std::chrono::days>(time);
            const std::chrono::year_month_day date{day};
            const std::chrono::hh_mm_ss clock{std::chrono::floor<std::chrono::seconds>(time - day)};
            return Civil{static_cast<int>(date.year()),
                         static_cast<int>(static_cast<unsigned>(date.month())),
                         static_cast<int>(static_cast<unsigned>(date.day())),
                         static_cast<int>(clock.hours().count()),
                         static_cast<int>(clock.minutes().count()),
                         static_cast<int>(clock.seconds().count())};
        }

        // ---- manifest reading: every member is checked, the error says where ----

        using Where = String;

        std::expected<String, String> RequireString(JsonView object, StringView key, const Where& where) {
            if (auto value = GetParamString(object, key)) {
                return *value;
            }
            return std::unexpected(Format("{}: '{}' must be a string", where, key));
        }

        std::expected<int64_t, String> RequireInt(JsonView object, StringView key, const Where& where) {
            if (auto value = GetParamInt(object, key)) {
                return *value;
            }
            return std::unexpected(Format("{}: '{}' must be an integer", where, key));
        }

        /// The member @p key, unless it is absent or null
        Optional<JsonView> FindGiven(JsonView object, StringView key) {
            const Optional<JsonView> member = FindParam(object, key);
            return member && !member->IsNull() ? member : Optional<JsonView>();
        }

        /// A member that may be absent or null, but when present must be a string
        std::expected<String, String> OptionalString(JsonView object, StringView key, const Where& where) {
            if (!FindGiven(object, key)) {
                return String();
            }
            return RequireString(object, key, where);
        }

        std::expected<ArtGenSetVariant, String> ReadVariant(JsonView item, const Where& where) {
            if (!item.IsObject()) {
                return std::unexpected(Format("{}: must be an object", where));
            }
            ArtGenSetVariant variant;
            auto seed = RequireInt(item, "seed", where);
            auto file = RequireString(item, "file", where);
            auto provenance = OptionalString(item, "provenance", where);
            auto kind = OptionalString(item, "kind", where);
            if (!seed) {
                return std::unexpected(seed.error());
            }
            if (!file) {
                return std::unexpected(file.error());
            }
            if (!provenance) {
                return std::unexpected(provenance.error());
            }
            if (!kind) {
                return std::unexpected(kind.error());
            }
            variant.seed = *seed;
            variant.file = std::move(*file);
            variant.provenance = std::move(*provenance);
            if (!kind->empty()) {
                if (!IsKind(*kind)) {
                    return std::unexpected(Format("{}: 'kind' must be image, audio or model", where));
                }
                variant.kind = std::move(*kind);
            }
            if (variant.file.empty()) {
                return std::unexpected(Format("{}: 'file' is empty", where));
            }
            return variant;
        }

        /// The `more` of a job: absent or null is none
        std::expected<Optional<ArtGenSetMore>, String> ReadMore(JsonView item, const Where& where) {
            const Optional<JsonView> member = FindGiven(item, "more");
            if (!member) {
                return Optional<ArtGenSetMore>();
            }
            const Where moreWhere = Format("{}.more", where);
            if (!member->IsObject()) {
                return std::unexpected(Format("{}: must be an object or null", moreWhere));
            }
            auto seed = RequireInt(*member, "seed", moreWhere);
            auto count = RequireInt(*member, "count", moreWhere);
            if (!seed) {
                return std::unexpected(seed.error());
            }
            if (!count) {
                return std::unexpected(count.error());
            }
            if (*seed < 0) {
                return std::unexpected(Format("{}: 'seed' must not be negative", moreWhere));
            }
            if (*count < 1 || *count > kArtGenSetMaxCount) {
                return std::unexpected(Format("{}: 'count' must be 1 to {}", moreWhere, kArtGenSetMaxCount));
            }
            return Optional<ArtGenSetMore>(ArtGenSetMore{*seed, static_cast<int32_t>(*count)});
        }

        std::expected<ArtGenSetJob, String> ReadJob(JsonView item, const Where& where) {
            if (!item.IsObject()) {
                return std::unexpected(Format("{}: must be an object", where));
            }
            ArtGenSetJob job;
            auto name = RequireString(item, "name", where);
            if (!name) {
                return std::unexpected(name.error());
            }
            if (!IsValidSpriteName(*name)) {
                return std::unexpected(Format("{}: '{}' is not a valid name", where, *name));
            }
            job.name = std::move(*name);
            auto subject = RequireString(item, "subject", where);
            auto state = RequireString(item, "state", where);
            auto error = OptionalString(item, "error", where);
            if (!subject) {
                return std::unexpected(subject.error());
            }
            if (!state) {
                return std::unexpected(state.error());
            }
            if (!error) {
                return std::unexpected(error.error());
            }
            const auto parsedState = EnumUtils<ArtGenSetJobState>::Cast(*state);
            if (!parsedState) {
                return std::unexpected(Format("{}: unknown state '{}'", where, *state));
            }
            job.subject = std::move(*subject);
            job.state = *parsedState;
            job.error = std::move(*error);

            if (const Optional<JsonView> variants = FindGiven(item, "variants")) {
                if (!variants->IsArray()) {
                    return std::unexpected(Format("{}: 'variants' must be an array", where));
                }
                size_t index = 0;
                for (const JsonView entry : variants->Items()) {
                    auto variant = ReadVariant(entry, Format("{}.variants[{}]", where, index++));
                    if (!variant) {
                        return std::unexpected(variant.error());
                    }
                    job.variants.push_back(std::move(*variant));
                }
            }

            if (FindGiven(item, "pick")) {
                const auto seed = GetParamInt(item, "pick");
                if (!seed) {
                    return std::unexpected(Format("{}: 'pick' must be an integer or null", where));
                }
                if (FindVariant(job, *seed) == nullptr) {
                    return std::unexpected(Format("{}: 'pick' {} is not a seed of the variants", where, *seed));
                }
                job.pick = *seed;
            }

            if (const Optional<JsonView> accepted = FindGiven(item, "accepted")) {
                if (!accepted->IsObject()) {
                    return std::unexpected(Format("{}: 'accepted' must be an object or null", where));
                }
                const Where acceptedWhere = Format("{}.accepted", where);
                auto as = RequireString(*accepted, "as", acceptedWhere);
                auto date = OptionalString(*accepted, "date", acceptedWhere);
                if (!as) {
                    return std::unexpected(as.error());
                }
                if (!date) {
                    return std::unexpected(date.error());
                }
                // A manifest of before Keep existed has no key: its rows were accepted with no alternatives in play, so they read as kept
                bool kept = true;
                if (FindParam(*accepted, "kept")) {
                    const auto parsed = GetParamBool(*accepted, "kept");
                    if (!parsed) {
                        return std::unexpected(Format("{}: 'kept' must be a boolean", acceptedWhere));
                    }
                    kept = *parsed;
                }
                job.accepted = ArtGenSetAccepted{std::move(*as), std::move(*date), kept};
            }

            auto more = ReadMore(item, where);
            if (!more) {
                return std::unexpected(more.error());
            }
            job.more = *more;
            return job;
        }

        std::expected<ArtGenSetProcessing, String> ReadProcessing(JsonView item) {
            const Where where = "manifest.processing";
            if (!item.IsObject()) {
                return std::unexpected(Format("{}: must be an object or null", where));
            }
            const Optional<JsonView> settings = FindParam(item, "settings");
            const Optional<JsonView> frame = FindParam(item, "frame");
            if (!settings || !frame) {
                return std::unexpected(Format("{}: needs 'settings' and 'frame'", where));
            }
            auto readSettings = ReadArtGenImageSettings(*settings);
            if (!readSettings) {
                return std::unexpected(Format("{}.settings: {}", where, readSettings.error()));
            }
            auto readFrame = ReadArtGenImageFrame(*frame);
            if (!readFrame) {
                return std::unexpected(Format("{}.frame: {}", where, readFrame.error()));
            }
            return ArtGenSetProcessing{*readSettings, *readFrame};
        }

    }  // namespace

    String ArtGenNameFromSubject(StringView subject) {
        String name;
        bool underscore = false;
        for (const char c : subject) {
            const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
            if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9')) {
                const size_t needed = underscore && !name.empty() ? 2 : 1;
                if (name.size() + needed > kMaxSpriteNameLength) {
                    break;
                }
                if (needed == 2) {
                    name.push_back('_');
                }
                name.push_back(lower);
                underscore = false;
            } else {
                underscore = true;
            }
        }
        return name;
    }

    bool IsSameArtGenName(StringView left, StringView right) {
        return AsciiText::EqualsIgnoreCase(left, right);
    }

    std::expected<void, String> CheckArtGenSubjects(const Vector<ArtGenSubject>& subjects) {
        if (subjects.empty()) {
            return std::unexpected(String("no subjects"));
        }
        if (subjects.size() > static_cast<size_t>(kMaxSetJobs)) {
            return std::unexpected(Format("{} subjects, at most {}", subjects.size(), kMaxSetJobs));
        }
        for (size_t index = 0; index < subjects.size(); ++index) {
            const ArtGenSubject& subject = subjects[index];
            if (!IsValidSpriteName(subject.name)) {
                return std::unexpected(Format("subject {}: '{}' is not a valid name (1 to {} of A-Z a-z 0-9 _ -)", index + 1, subject.name, kMaxSpriteNameLength));
            }
            if (Trim(subject.subject).empty()) {
                return std::unexpected(Format("subject {} ('{}') is empty", index + 1, subject.name));
            }
            for (size_t other = 0; other < index; ++other) {
                if (IsSameArtGenName(subjects[other].name, subject.name)) {
                    return std::unexpected(Format("subject {}: the name '{}' is already used by subject {} ('{}')", index + 1, subject.name, other + 1, subjects[other].name));
                }
            }
        }
        return {};
    }

    std::expected<Vector<ArtGenSubject>, String> ParseArtGenSubjects(StringView text) {
        Vector<ArtGenSubject> subjects;
        Vector<size_t> lineOf;
        size_t lineNumber = 0;
        size_t position = 0;
        while (position <= text.size()) {
            const size_t end = std::min(text.find('\n', position), text.size());
            const StringView line = Trim(text.substr(position, end - position));
            position = end + 1;
            ++lineNumber;
            if (line.empty() || line.front() == kCommentMark) {
                continue;
            }

            ArtGenSubject subject;
            const size_t colon = line.find(kNameSeparator);
            const StringView before = colon == StringView::npos ? StringView() : Trim(line.substr(0, colon));
            if (!before.empty() && IsValidSpriteName(before)) {
                subject.name = String(before);
                subject.subject = String(Trim(line.substr(colon + 1)));
                if (subject.subject.empty()) {
                    return std::unexpected(Format("line {}: '{}:' has no subject after it", lineNumber, before));
                }
            } else {
                subject.subject = String(line);
                subject.name = ArtGenNameFromSubject(line);
                if (subject.name.empty()) {
                    return std::unexpected(Format("line {}: no letter or digit to name the job from; write 'name: subject'", lineNumber));
                }
            }

            if (subjects.size() >= static_cast<size_t>(kMaxSetJobs)) {
                return std::unexpected(Format("line {}: more than {} subjects", lineNumber, kMaxSetJobs));
            }
            for (size_t index = 0; index < subjects.size(); ++index) {
                if (IsSameArtGenName(subjects[index].name, subject.name)) {
                    return std::unexpected(Format("line {}: the name '{}' is already used by line {} ('{}')", lineNumber, subject.name, lineOf[index], subjects[index].name));
                }
            }
            subjects.push_back(std::move(subject));
            lineOf.push_back(lineNumber);
        }
        if (subjects.empty()) {
            return std::unexpected(String("no subjects: write one per line"));
        }
        return subjects;
    }

    static_assert(kArtGenRowNameSize == kMaxSpriteNameLength + 1);

    void ArtGenRowSubjectEdited(ArtGenSubjectRow& row) {
        if (row.nameEdited) {
            return;
        }
        const String suggested = ArtGenNameFromSubject(StringView(row.subject));
        std::snprintf(row.name, sizeof(row.name), "%s", suggested.c_str());
    }

    void ArtGenRowNameEdited(ArtGenSubjectRow& row) {
        row.nameEdited = row.name[0] != '\0';
        if (!row.nameEdited) {
            ArtGenRowSubjectEdited(row);
        }
    }

    std::expected<Vector<ArtGenSubject>, String> ArtGenSubjectsFromRows(const Vector<ArtGenSubjectRow>& rows) {
        Vector<ArtGenSubject> subjects;
        Vector<size_t> rowOf;
        for (size_t index = 0; index < rows.size(); ++index) {
            const StringView text = Trim(StringView(rows[index].subject));
            if (text.empty()) {
                continue;
            }
            ArtGenSubject subject;
            subject.subject = String(text);
            const StringView typed = Trim(StringView(rows[index].name));
            subject.name = typed.empty() ? ArtGenNameFromSubject(text) : String(typed);
            if (subject.name.empty()) {
                return std::unexpected(Format("row {}: no letter or digit to name the job from; type a name", index + 1));
            }
            if (!IsValidSpriteName(subject.name)) {
                return std::unexpected(Format("row {}: '{}' is not a valid name (1 to {} of A-Z a-z 0-9 _ -)", index + 1, subject.name, kMaxSpriteNameLength));
            }
            for (size_t other = 0; other < subjects.size(); ++other) {
                if (IsSameArtGenName(subjects[other].name, subject.name)) {
                    return std::unexpected(Format("row {}: the name '{}' is already used by row {} ('{}')", index + 1, subject.name, rowOf[other] + 1, subjects[other].name));
                }
            }
            if (subjects.size() >= static_cast<size_t>(kMaxSetJobs)) {
                return std::unexpected(Format("row {}: more than {} subjects", index + 1, kMaxSetJobs));
            }
            subjects.push_back(std::move(subject));
            rowOf.push_back(index);
        }
        if (subjects.empty()) {
            return std::unexpected(String("no subjects: fill in a subject"));
        }
        return subjects;
    }

    int32_t ArtGenSubjectCount(const Vector<ArtGenSubjectRow>& rows) {
        return static_cast<int32_t>(std::count_if(rows.begin(), rows.end(), [](const ArtGenSubjectRow& row) { return !Trim(StringView(row.subject)).empty(); }));
    }

    const char* ArtGenQueueBlocker(bool presetLoaded, const Vector<ArtGenSubjectRow>& rows, bool setNameValid) {
        if (!presetLoaded) {
            return "Pick a preset above";
        }
        if (ArtGenSubjectCount(rows) == 0) {
            return "Write a subject in a row above: a queued set clears them";
        }
        if (!setNameValid) {
            return "The set name is 1 to 64 of A-Z a-z 0-9 _ -";
        }
        return nullptr;
    }

    String ArtGenTimestamp(std::chrono::system_clock::time_point time) {
        const Civil civil = ToCivil(time);
        return Format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", civil.year, civil.month, civil.day, civil.hour, civil.minute, civil.second);
    }

    Optional<std::chrono::system_clock::time_point> ParseArtGenTimestamp(StringView text) {
        // "yyyy-mm-ddThh:mm:ssZ": a digit at every place but the separators
        constexpr StringView kShape = "dddd-dd-ddTdd:dd:ddZ";
        if (text.size() != kShape.size()) {
            return {};
        }
        for (size_t i = 0; i < kShape.size(); ++i) {
            const bool digit = text[i] >= '0' && text[i] <= '9';
            if (kShape[i] == 'd' ? !digit : text[i] != kShape[i]) {
                return {};
            }
        }
        const auto number = [&](size_t from, size_t length) {
            int value = 0;
            for (size_t i = from; i < from + length; ++i) {
                value = value * 10 + (text[i] - '0');
            }
            return value;
        };
        const std::chrono::year_month_day date{std::chrono::year{number(0, 4)}, std::chrono::month{static_cast<unsigned>(number(5, 2))}, std::chrono::day{static_cast<unsigned>(number(8, 2))}};
        const int hour = number(11, 2);
        const int minute = number(14, 2);
        const int second = number(17, 2);
        if (!date.ok() || hour > 23 || minute > 59 || second > 59) {
            return {};
        }
        return std::chrono::system_clock::time_point(std::chrono::sys_days{date} + std::chrono::hours{hour} + std::chrono::minutes{minute} + std::chrono::seconds{second});
    }

    String ArtGenAcceptDate(std::chrono::system_clock::time_point now, StringView latestOther) {
        const auto other = ParseArtGenTimestamp(latestOther);
        const auto nowSecond = std::chrono::floor<std::chrono::seconds>(now);
        if (other && *other >= nowSecond) {
            return ArtGenTimestamp(*other + std::chrono::seconds{1});
        }
        return ArtGenTimestamp(now);
    }

    String DefaultArtGenSetName(StringView presetName, std::chrono::system_clock::time_point time, int32_t attempt) {
        const String attemptSuffix = attempt > 1 ? Format("-{}", attempt) : String();
        String prefix;
        for (const char c : presetName) {
            if (prefix.size() + attemptSuffix.size() >= kMaxSpriteNameLength - kSetNameSuffixLength) {
                break;
            }
            prefix.push_back(IsNameChar(c) ? c : '_');
        }
        if (prefix.empty()) {
            prefix = String(kDefaultSetPrefix);
        }
        const Civil civil = ToCivil(time);
        return Format("{}-{:04}{:02}{:02}-{:02}{:02}{:02}{}", prefix, civil.year, civil.month, civil.day, civil.hour, civil.minute, civil.second, attemptSuffix);
    }

    void WriteArtGenSet(JsonWriter& writer, const ArtGenSet& set, Optional<StringView> state, Optional<StringView> unsaved) {
        writer.BeginObject();
        writer.Key("atlas");
        if (set.atlas.empty()) {
            writer.Null();
        } else {
            writer.Value(StringView(set.atlas));
        }
        writer.Member("count", set.count);
        writer.Member("created", StringView(set.created));
        writer.Key("jobs");
        writer.BeginArray();
        for (const ArtGenSetJob& job : set.jobs) {
            writer.BeginObject();
            writer.Key("accepted");
            if (job.accepted) {
                writer.BeginObject();
                writer.Member("as", StringView(job.accepted->as));
                writer.Member("date", StringView(job.accepted->date));
                writer.Member("kept", job.accepted->kept);
                writer.EndObject();
            } else {
                writer.Null();
            }
            writer.Member("error", StringView(job.error));
            writer.Key("more");
            if (job.more) {
                writer.BeginObject();
                writer.Member("count", job.more->count);
                writer.Member("seed", job.more->seed);
                writer.EndObject();
            } else {
                writer.Null();
            }
            writer.Member("name", StringView(job.name));
            writer.Key("pick");
            if (job.pick) {
                writer.Value(*job.pick);
            } else {
                writer.Null();
            }
            writer.Member("state", EnumUtils<ArtGenSetJobState>::ToString(job.state));
            writer.Member("subject", StringView(job.subject));
            writer.Key("variants");
            writer.BeginArray();
            for (const ArtGenSetVariant& variant : job.variants) {
                writer.BeginObject();
                writer.Member("file", StringView(variant.file));
                writer.Member("kind", StringView(variant.kind));
                writer.Member("provenance", StringView(variant.provenance));
                writer.Member("seed", variant.seed);
                writer.EndObject();
            }
            writer.EndArray();
            writer.EndObject();
        }
        writer.EndArray();
        writer.Member("kind", StringView(set.kind));
        writer.Member("manifest", kArtGenManifestFormat);
        writer.Member("preset", StringView(set.preset));
        writer.Key("presetData");
        if (set.presetData.empty()) {
            writer.Null();
        } else {
            writer.Raw(StringView(set.presetData));
        }
        writer.Key("processing");
        if (set.processing) {
            writer.BeginObject();
            writer.Key("frame");
            WriteArtGenImageFrame(writer, set.processing->frame);
            writer.Key("settings");
            WriteArtGenImageSettings(writer, set.processing->settings);
            writer.EndObject();
        } else {
            writer.Null();
        }
        writer.Key("reference");
        if (set.reference) {
            WriteArtGenReference(writer, *set.reference);
        } else {
            writer.Null();
        }
        writer.Member("seed", set.seed);
        writer.Member("set", StringView(set.name));
        if (state) {
            writer.Member("state", *state);
        }
        if (set.target == ArtGenTarget::Gpu) {
            writer.Member("target", kArtGenGpuProvider);
        }
        if (unsaved) {
            writer.Member("unsaved", *unsaved);
        }
        writer.EndObject();
    }

    std::expected<ArtGenSet, String> ReadArtGenSet(JsonView manifest) {
        const Where top = "manifest";
        if (!manifest.IsObject()) {
            return std::unexpected(String("manifest: not a JSON object"));
        }
        const auto format = GetParamInt(manifest, "manifest");
        if (!format) {
            return std::unexpected(String("manifest: 'manifest' (the format number) must be an integer"));
        }
        if (*format != kArtGenManifestFormat) {
            return std::unexpected(Format("manifest: format {} is not known to this editor (it reads {})", *format, kArtGenManifestFormat));
        }

        ArtGenSet set;
        auto name = RequireString(manifest, "set", top);
        auto created = OptionalString(manifest, "created", top);
        auto kind = RequireString(manifest, "kind", top);
        auto preset = OptionalString(manifest, "preset", top);
        auto count = RequireInt(manifest, "count", top);
        auto seed = RequireInt(manifest, "seed", top);
        if (!name) {
            return std::unexpected(name.error());
        }
        if (!created) {
            return std::unexpected(created.error());
        }
        if (!kind) {
            return std::unexpected(kind.error());
        }
        if (!preset) {
            return std::unexpected(preset.error());
        }
        if (!count) {
            return std::unexpected(count.error());
        }
        if (!seed) {
            return std::unexpected(seed.error());
        }
        if (!IsValidSpriteName(*name)) {
            return std::unexpected(Format("manifest: '{}' is not a valid set name", *name));
        }
        if (!IsKind(*kind)) {
            return std::unexpected(String("manifest: 'kind' must be image, audio or model"));
        }
        if (*count < 1 || *count > kArtGenSetMaxCount) {
            return std::unexpected(Format("manifest: 'count' must be 1 to {}", kArtGenSetMaxCount));
        }
        set.name = std::move(*name);
        set.created = std::move(*created);
        set.kind = std::move(*kind);
        set.preset = std::move(*preset);
        set.count = static_cast<int32_t>(*count);
        set.seed = *seed;

        if (const Optional<JsonView> presetData = FindGiven(manifest, "presetData")) {
            if (!presetData->IsObject()) {
                return std::unexpected(String("manifest: 'presetData' must be an object or null"));
            }
            JsonWriter writer(set.presetData);
            WriteJsonSorted(writer, *presetData);
            set.provider = ArtGenProviderOfContent(*presetData);
            set.priceFacts = ArtGenPriceFactsOf(*presetData);
        }

        const Optional<JsonView> jobs = FindParam(manifest, "jobs");
        if (!jobs || !jobs->IsArray()) {
            return std::unexpected(String("manifest: 'jobs' must be an array"));
        }
        if (jobs->Size() == 0 || jobs->Size() > static_cast<size_t>(kMaxSetJobs)) {
            return std::unexpected(Format("manifest: 'jobs' must hold 1 to {} jobs", kMaxSetJobs));
        }
        size_t index = 0;
        for (const JsonView entry : jobs->Items()) {
            auto job = ReadJob(entry, Format("jobs[{}]", index));
            if (!job) {
                return std::unexpected(job.error());
            }
            for (size_t other = 0; other < set.jobs.size(); ++other) {
                if (IsSameArtGenName(set.jobs[other].name, job->name)) {
                    return std::unexpected(Format("jobs[{}]: the name '{}' is used twice (jobs[{}] is '{}')", index, job->name, other, set.jobs[other].name));
                }
            }
            set.jobs.push_back(std::move(*job));
            ++index;
        }

        if (const Optional<JsonView> processing = FindGiven(manifest, "processing")) {
            auto read = ReadProcessing(*processing);
            if (!read) {
                return std::unexpected(read.error());
            }
            set.processing = *read;
        }

        if (const Optional<JsonView> reference = FindGiven(manifest, "reference")) {
            auto read = ReadArtGenReference(*reference);
            if (!read) {
                return std::unexpected(Format("manifest: {}", read.error()));
            }
            set.reference = std::move(*read);
        }

        // Absent in a manifest from before atlases (the format number stays 1: the key is additive)
        if (FindGiven(manifest, "atlas")) {
            auto group = RequireString(manifest, "atlas", top);
            if (!group) {
                return std::unexpected(group.error());
            }
            if (!IsValidSpriteName(*group)) {
                return std::unexpected(Format("manifest: 'atlas' '{}' is not a valid atlas group name", *group));
            }
            set.atlas = std::move(*group);
        }
        // Written only for a set of "My GPU machine", so the key is additive too
        if (FindGiven(manifest, "target")) {
            auto target = RequireString(manifest, "target", top);
            if (!target) {
                return std::unexpected(target.error());
            }
            if (StringView(*target) != kArtGenGpuProvider) {
                return std::unexpected(Format("manifest: 'target' '{}' is not known to this editor", *target));
            }
            set.target = ArtGenTarget::Gpu;
        }
        return set;
    }

    bool IsActive(const ArtGenSet& set) {
        return std::any_of(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.state == ArtGenSetJobState::Pending || job.state == ArtGenSetJobState::Running; });
    }

    int32_t CountJobs(const ArtGenSet& set, ArtGenSetJobState state) {
        return static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [state](const ArtGenSetJob& job) { return job.state == state; }));
    }

    int32_t PickedCount(const ArtGenSet& set) {
        return static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.pick.has_value(); }));
    }

    bool IsLegacyAccepted(const ArtGenSet& set) {
        return !set.processing && std::any_of(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.accepted.has_value(); });
    }

    bool IsLive(const ArtGenSetJob& job) {
        return job.accepted.has_value() && !job.accepted->kept;
    }

    int32_t CountLive(const ArtGenSet& set) {
        return static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return IsLive(job); }));
    }

    int32_t CountKept(const ArtGenSet& set) {
        return static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.accepted && job.accepted->kept; }));
    }

    ArtGenRowStatus StatusOf(const ArtGenSetJob& job, bool replacedByNewer) {
        if (!job.accepted) {
            return ArtGenRowStatus::NotInGame;
        }
        if (replacedByNewer) {
            return ArtGenRowStatus::Replaced;
        }
        return job.accepted->kept ? ArtGenRowStatus::Kept : ArtGenRowStatus::Live;
    }

    int32_t AlternativesBesides(const ArtGenSetJob& job, int64_t seed) {
        return static_cast<int32_t>(std::count_if(job.variants.begin(), job.variants.end(), [seed](const ArtGenSetVariant& variant) { return variant.seed != seed; }));
    }

    int32_t AlternativesOf(const ArtGenSetJob& job) {
        return job.pick ? AlternativesBesides(job, *job.pick) : static_cast<int32_t>(job.variants.size());
    }

    const char* ArtGenMoreBlocker(const ArtGenSet& set, int32_t count) {
        if (IsActive(set)) {
            return "The set is still running";
        }
        const bool anyEligible = std::any_of(set.jobs.begin(), set.jobs.end(), [count](const ArtGenSetJob& job) { return ArtGenMoreSkipReason(job, count) == nullptr; });
        return anyEligible ? nullptr : "No row can get more variants: kept, failed, cancelled and full rows are left out";
    }

    const char* ArtGenKeepBlocker(const ArtGenSet& set) {
        return IsActive(set) ? "The set is still running: a row kept now would get the variants still to come. Wait for it or cancel its jobs" : nullptr;
    }

    const char* ArtGenMoreSkipReason(const ArtGenSetJob& job, int32_t count) {
        switch (job.state) {
            case ArtGenSetJobState::Failed:
                return "failed";
            case ArtGenSetJobState::Cancelled:
                return "cancelled";
            case ArtGenSetJobState::Pending:
            case ArtGenSetJobState::Running:
                return "running";
            case ArtGenSetJobState::Done:
                break;
        }
        if (job.accepted && job.accepted->kept) {
            return "kept";
        }
        return job.variants.size() + static_cast<size_t>(count) > static_cast<size_t>(kArtGenJobMaxVariants) ? "full" : nullptr;
    }

    bool ArtGenSeedRangeFree(const ArtGenSetJob& job, int64_t seed, int32_t count) {
        // The unsigned distance of a seed that is not below `seed` cannot overflow, which `seed + count` could
        return std::none_of(job.variants.begin(), job.variants.end(), [seed, count](const ArtGenSetVariant& variant) {
            return variant.seed >= seed && static_cast<uint64_t>(variant.seed) - static_cast<uint64_t>(seed) < static_cast<uint64_t>(count);
        });
    }

    void EndArtGenJob(ArtGenSetJob& job, ArtGenSetJobState ended, StringView reason) {
        const bool lost = ended == ArtGenSetJobState::Failed || ended == ArtGenSetJobState::Cancelled;
        if (lost && job.more) {
            job.state = ArtGenSetJobState::Done;
            job.error = String(reason);
        } else {
            job.state = ended;
            job.error = ended == ArtGenSetJobState::Done ? String() : String(reason);
        }
        job.more.reset();
    }

    namespace {

        /// @p TSet is `ArtGenSet` or `const ArtGenSet`, so the two public overloads share one body
        template <typename TSet>
        auto* FindJobIn(TSet& set, StringView name) {
            const auto it = std::find_if(set.jobs.begin(), set.jobs.end(), [&](const ArtGenSetJob& job) { return StringView(job.name) == name; });
            return it == set.jobs.end() ? nullptr : &*it;
        }

    }  // namespace

    ArtGenSetJob* FindJob(ArtGenSet& set, StringView name) {
        return FindJobIn(set, name);
    }

    const ArtGenSetJob* FindJob(const ArtGenSet& set, StringView name) {
        return FindJobIn(set, name);
    }

    const ArtGenSetVariant* FindVariant(const ArtGenSetJob& job, int64_t seed) {
        const auto it = std::find_if(job.variants.begin(), job.variants.end(), [seed](const ArtGenSetVariant& variant) { return variant.seed == seed; });
        return it == job.variants.end() ? nullptr : &*it;
    }

    bool PickVariant(ArtGenSetJob& job, int64_t seed) {
        if (FindVariant(job, seed) == nullptr) {
            return false;
        }
        job.pick = seed;
        return true;
    }

    bool KeepJob(ArtGenSetJob& job, StringView date) {
        if (!IsLive(job) || !job.pick || FindVariant(job, *job.pick) == nullptr) {
            return false;
        }
        const int64_t pick = *job.pick;
        job.variants.erase(std::remove_if(job.variants.begin(), job.variants.end(), [pick](const ArtGenSetVariant& variant) { return variant.seed != pick; }), job.variants.end());
        job.accepted->kept = true;
        job.accepted->date = String(date);
        return true;
    }

}  // namespace BECore
