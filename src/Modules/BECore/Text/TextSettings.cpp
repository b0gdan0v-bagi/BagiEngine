#include "TextSettings.h"

#include <BECore/Text/FontAtlas.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr int kMinWeight = 100;
        constexpr int kMaxWeight = 900;
        constexpr int kRegularWeight = 400;
        constexpr int kMediumWeight = 500;
        constexpr int kRankStride = 1024;  // above any weight distance: the group of a face outranks its distance

        /// The CSS font matching order as one number, the lowest wins: the group (which side of the asked weight, in
        /// which order) times a stride plus the distance inside the group
        int FaceRank(int weight, int faceWeight) {
            if (weight < kRegularWeight) {
                return faceWeight <= weight ? weight - faceWeight : kRankStride + (faceWeight - weight);
            }
            if (weight > kMediumWeight) {
                return faceWeight >= weight ? faceWeight - weight : kRankStride + (weight - faceWeight);
            }
            if (faceWeight >= weight && faceWeight <= kMediumWeight) {
                return faceWeight - weight;
            }
            if (faceWeight < weight) {
                return kRankStride + (weight - faceWeight);
            }
            return 2 * kRankStride + (faceWeight - weight);
        }

        const FontFace* PickFace(const FontFamily& family, int weight) {
            const FontFace* best = nullptr;
            int bestRank = 0;
            for (const FontFace& face : family.faces) {
                const int rank = FaceRank(weight, face.weight);
                if (!best || rank < bestRank) {
                    best = &face;
                    bestRank = rank;
                }
            }
            return best;
        }

        const FontFamily* FindFamily(const Vector<FontFamily>& families, PoolString name) {
            const auto found = eastl::find_if(families.begin(), families.end(), [name](const FontFamily& family) { return family.name == name; });
            return found != families.end() ? &*found : nullptr;
        }

        /// Appends a file the chain does not have yet, while it has room
        void Append(FontChainPaths& chain, PoolString path, float baselineShift) {
            if (chain.size == chain.fonts.size()) {
                return;
            }
            const auto end = chain.fonts.begin() + chain.size;
            if (eastl::any_of(chain.fonts.begin(), end, [path](const FontChainEntry& entry) { return entry.path == path; })) {
                return;
            }
            chain.fonts[chain.size] = {path, baselineShift};
            ++chain.size;
        }

        Vector<PoolString> ParseFamilyList(const XmlNode& node) {
            Vector<PoolString> names;
            if (const auto list = node.ParseAttribute<StringView>("fallback")) {
                for (const StringView name : SplitFamilyList(*list)) {
                    names.push_back(PoolString::Intern(name));
                }
            }
            return names;
        }

        /// Once all families are read, so that a list may name a family that comes later
        void DropUnknownFamilies(Vector<PoolString>& names, const Vector<FontFamily>& families) {
            eastl::erase_if(names, [&families](PoolString name) {
                if (FindFamily(families, name)) {
                    return false;
                }
                LOG_WARNING("TextConfig: a fallback names '{}', which is no family of the table, ignoring it", name.ToStringView());
                return true;
            });
        }

        FontFamily ParseFamily(const XmlNode& node) {
            FontFamily family;
            const auto name = node.ParseAttribute<StringView>("name");
            if (!name || name->empty()) {
                LOG_WARNING("TextConfig: a family needs a name, ignoring it");
                return family;
            }
            family.name = PoolString::Intern(*name);
            family.fallback = ParseFamilyList(node);
            family.baselineShift = node.ParseAttribute<float>("baselineShift").value_or(0.0f);
            for (XmlNode face : node.Children()) {
                const auto weight = face.ParseAttribute<int>("weight");
                const auto path = face.ParseAttribute<StringView>("path");
                if (!weight || *weight < TextSettingsLimits::kMinFaceWeight || *weight > TextSettingsLimits::kMaxFaceWeight || !path || path->empty()) {
                    LOG_WARNING("TextConfig: a face of the family '{}' needs a weight of 1..1000 and a path, ignoring it", *name);
                    continue;
                }
                family.faces.push_back({*weight, PoolString::Intern(*path)});
            }
            if (family.faces.empty()) {
                LOG_WARNING("TextConfig: the family '{}' has no valid face, ignoring it", *name);
                family.name = PoolString{};
            }
            return family;
        }

    }  // namespace

    StringUtils::SmallStrVector SplitFamilyList(StringView list) {
        StringUtils::SmallStrVector names;
        for (const StringView part : StringUtils::Split(list, ',')) {
            if (const StringView name = AsciiText::TrimWhitespace(part); !name.empty()) {
                names.push_back(name);
            }
        }
        return names;
    }

    TextSettings TextSettings::Default() {
        TextSettings settings;
        settings.preload = {
            {0x0020, 0x007E},  // Basic Latin
            {0x00A0, 0x00FF},  // Latin-1 Supplement
            {0x0400, 0x04FF},  // Cyrillic
            {0x2010, 0x2027},  // dashes, quotes, bullets, the ellipsis
            {0x2116, 0x2116},  // numero sign
        };
        return settings;
    }

    PoolString TextSettings::ResolveFontPath(PoolString family, int weight, bool* known) const {
        if (known) {
            *known = true;
        }
        const bool asked = !family.Empty();
        if (const FontFamily* found = FindFamily(families, asked ? family : defaultFamily)) {
            if (const FontFace* face = PickFace(*found, std::clamp(weight, kMinWeight, kMaxWeight))) {
                return face->path;
            }
        }
        if (asked && known) {
            *known = false;
        }
        return defaultFont;
    }

    FontChainPaths TextSettings::ResolveFontChain(PoolString fontPath, PoolString family, int weight, bool* known) const {
        if (known) {
            *known = true;
        }
        FontChainPaths chain;
        const auto appendFamilies = [this, &chain, weight](const Vector<PoolString>& names) {
            for (const PoolString name : names) {
                const FontFamily* found = FindFamily(families, name);
                if (const FontFace* face = found ? PickFace(*found, std::clamp(weight, kMinWeight, kMaxWeight)) : nullptr) {
                    Append(chain, face->path, found->baselineShift);
                }
            }
        };

        // The primary keeps its baseline, so it takes no shift
        if (!fontPath.Empty()) {
            Append(chain, fontPath, 0.0f);
        } else {
            Append(chain, ResolveFontPath(family, weight, known), 0.0f);
            if (const FontFamily* own = FindFamily(families, family.Empty() ? defaultFamily : family)) {
                appendFamilies(own->fallback);
            }
        }
        appendFamilies(fallback);
        return chain;
    }

    TextSettings TextSettings::FromConfig(const XmlNode& node) {
        TextSettings settings = Default();
        if (!node) {
            return settings;
        }
        if (auto font = node.ParseAttribute<StringView>("defaultFont")) {
            settings.defaultFont = PoolString::Intern(*font);
        }
        if (auto family = node.ParseAttribute<StringView>("defaultFamily")) {
            settings.defaultFamily = PoolString::Intern(*family);
        }
        if (auto pageSize = node.ParseAttribute<uint32_t>("pageSize")) {
            settings.pageSize = std::clamp(*pageSize, FontAtlas::kMinPageSize, TextSettingsLimits::kMaxPageSize);
        }
        if (XmlNode families = node.GetChild("families")) {
            for (XmlNode child : families.Children()) {
                FontFamily family = ParseFamily(child);
                if (!family.name.Empty()) {
                    settings.families.push_back(eastl::move(family));
                }
            }
        }
        settings.fallback = ParseFamilyList(node);
        DropUnknownFamilies(settings.fallback, settings.families);
        for (FontFamily& family : settings.families) {
            DropUnknownFamilies(family.fallback, settings.families);
        }
        if (XmlNode preload = node.GetChild("preload")) {
            settings.preload.clear();
            for (XmlNode range : preload.Children()) {
                const auto first = range.ParseAttribute<uint32_t>("from");
                const auto last = range.ParseAttribute<uint32_t>("to");
                if (!first || !last || *first > *last) {
                    LOG_ERROR("TextConfig: a preload range needs from <= to, ignoring it");
                    continue;
                }
                if (*first > Utf8::kMaxCodePoint) {
                    LOG_ERROR("TextConfig: a preload range starts past U+{:X}, ignoring it", static_cast<uint32_t>(Utf8::kMaxCodePoint));
                    continue;
                }
                if (*last > Utf8::kMaxCodePoint) {
                    LOG_ERROR("TextConfig: a preload range ends past U+{:X}, cutting it there", static_cast<uint32_t>(Utf8::kMaxCodePoint));
                }
                settings.preload.push_back({static_cast<char32_t>(*first), std::min(static_cast<char32_t>(*last), Utf8::kMaxCodePoint)});
            }
        }
        return settings;
    }

}  // namespace BECore
