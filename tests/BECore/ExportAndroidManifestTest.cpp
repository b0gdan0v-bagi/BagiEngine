#include <BECore/ExportWebCases.h>
#include <BECore/Utils/Sha256.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/Export/ExportAndroidManifest.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        Path ExportTestFile(StringView name) {
            return Path(__FILE__).Parent().Parent().Parent() / "tools" / "export" / "tests" / name;
        }

        /// The manifest of the ready Android player as aapt2 links it
        Vector<uint8_t> PlayerManifest() {
            return ReadFileBytes(ExportTestFile("android_manifest.bin"));
        }

        String Hex(const Sha256Digest& digest) {
            String text;
            for (const uint8_t byte : digest) {
                text += Format("{:02x}", byte);
            }
            return text;
        }

        ExportAndroidSettings CaseSettings(const JsonView& entry) {
            ExportAndroidSettings settings;
            settings.package = CaseText(entry, "package");
            settings.label = CaseText(entry, "label");
            settings.versionName = CaseText(entry, "versionName");
            settings.versionCode = static_cast<uint32_t>(entry.Find("versionCode").value_or(JsonView{}).AsUint64().value_or(0));
            const String orientation = CaseText(entry, "orientation");
            settings.orientation = orientation == "portrait" ? ExportAndroidOrientation::Portrait : orientation == "all" ? ExportAndroidOrientation::All : ExportAndroidOrientation::Landscape;
            if (const Optional<JsonView> permissions = entry.Find("permissions")) {
                for (const JsonView item : permissions->Items()) {
                    ExportAndroidPermission& permission = settings.permissions.push_back();
                    permission.name = CaseText(item, "name");
                    if (const Optional<JsonView> limit = item.Find("maxSdkVersion")) {
                        permission.maxSdk = static_cast<uint32_t>(limit->AsUint64().value_or(0));
                    }
                    permission.neverForLocation = item.Find("neverForLocation").value_or(JsonView{}).AsBool().value_or(false);
                }
            }
            if (const Optional<JsonView> features = entry.Find("features")) {
                for (const JsonView item : features->Items()) {
                    settings.features.push_back(ExportAndroidFeature{.name = CaseText(item, "name"), .required = item.Find("required").value_or(JsonView{}).AsBool().value_or(false)});
                }
            }
            return settings;
        }

        ExportAndroidSettings PlainSettings() {
            ExportAndroidSettings settings;
            settings.package = "org.me.game";
            settings.label = "Game";
            settings.versionName = "1.0";
            return settings;
        }

        /// The element called @p name, the root or one below it
        ExportManifestElement* FindElement(ExportManifestElement& element, StringView name) {
            if (StringView(element.name.data(), element.name.size()) == name) {
                return &element;
            }
            for (ExportManifestElement& child : element.children) {
                if (ExportManifestElement* found = FindElement(child, name)) {
                    return found;
                }
            }
            return nullptr;
        }

        void ExpectRefused(const Vector<uint8_t>& player, const ExportAndroidSettings& settings, StringView reason) {
            const auto made = RewriteExportAndroidManifest(player, settings);
            ASSERT_FALSE(made.has_value());
            EXPECT_NE(made.error().find(reason.data(), 0, reason.size()), String::npos) << made.error().c_str();
        }

    }  // namespace

    TEST(ExportAndroidManifestTest, TheRewriteIsTheExportScriptsByteForByte) {
        const String text = ReadFile(ExportTestFile("android_manifest_cases.json"));
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(text).has_value());
        const JsonView cases(tape, 0);
        ASSERT_GT(cases.Size(), 0u);

        for (const JsonView entry : cases.Items()) {
            const String title = CaseText(entry, "name");
            SCOPED_TRACE(title.c_str());
            Vector<uint8_t> player = PlayerManifest();
            if (entry.Find("utf8")) {
                auto manifest = ReadExportAndroidManifest(player);
                ASSERT_TRUE(manifest.has_value()) << manifest.error().c_str();
                manifest->utf8 = true;
                auto written = WriteExportAndroidManifest(*manifest);
                ASSERT_TRUE(written.has_value()) << written.error().c_str();
                player = eastl::move(*written);
            }
            const Optional<JsonView> settings = entry.Find("settings");
            ASSERT_TRUE(settings.has_value());

            const auto made = RewriteExportAndroidManifest(player, CaseSettings(*settings));

            ASSERT_TRUE(made.has_value()) << made.error().c_str();
            EXPECT_EQ(Hex(Sha256(*made)), CaseText(entry, "sha256"));
        }
    }

    TEST(ExportAndroidManifestTest, CutAndForeignBytesAreRefused) {
        const Vector<uint8_t> player = PlayerManifest();
        ASSERT_FALSE(player.empty());
        for (size_t size = 0; size < player.size(); ++size) {
            const Vector<uint8_t> cut(player.begin(), player.begin() + size);
            ASSERT_FALSE(ReadExportAndroidManifest(cut).has_value()) << size;
        }
        for (const StringView foreign : {"<manifest/>", "\x89PNG\r\n\x1a\n and more"}) {
            const Vector<uint8_t> bytes(foreign.begin(), foreign.end());
            ExpectRefused(bytes, PlainSettings(), "cannot be read");
        }
    }

    TEST(ExportAndroidManifestTest, ADamagedManifestIsReadOrRefused) {
        const Vector<uint8_t> player = PlayerManifest();
        constexpr uint32_t kDamage[] = {0, 1, 8, 0x7FFF, 0x80000000, 0xFFFFFFFF};
        for (size_t at = 0; at + sizeof(uint32_t) <= player.size(); at += sizeof(uint16_t)) {
            for (const uint32_t value : kDamage) {
                Vector<uint8_t> damaged = player;
                for (size_t byte = 0; byte < sizeof(uint32_t); ++byte) {
                    damaged[at + byte] = static_cast<uint8_t>(value >> (8 * byte));
                }
                // A read outside the bytes is what the sanitizers and the bounds checks of the containers see
                const auto made = RewriteExportAndroidManifest(damaged, PlainSettings());
                if (made) {
                    const auto reread = ReadExportAndroidManifest(*made);
                    ASSERT_TRUE(reread.has_value()) << "offset " << at << ", value " << value << ": " << reread.error().c_str();
                } else {
                    ASSERT_FALSE(made.error().empty()) << "offset " << at << ", value " << value;
                }
            }
        }
    }

    TEST(ExportAndroidManifestTest, APlayerWithoutWhatIsRewrittenIsRefused) {
        const struct {
            StringView element;
            StringView attribute;
        } kWithout[] = {{"manifest", "package"}, {"manifest", "versionCode"}, {"application", "label"}, {"activity", "screenOrientation"}};
        for (const auto& [element, attribute] : kWithout) {
            auto manifest = ReadExportAndroidManifest(PlayerManifest());
            ASSERT_TRUE(manifest.has_value());
            ExportManifestElement* found = FindElement(manifest->root, element);
            ASSERT_NE(found, nullptr);
            const auto erased = eastl::remove_if(found->attributes.begin(), found->attributes.end(),
                                                 [attribute](const ExportManifestAttribute& each) { return StringView(each.name.data(), each.name.size()) == attribute; });
            ASSERT_NE(erased, found->attributes.end());
            found->attributes.erase(erased, found->attributes.end());
            const auto written = WriteExportAndroidManifest(*manifest);
            ASSERT_TRUE(written.has_value());

            ExpectRefused(*written, PlainSettings(), Format("has no {} in <{}>", attribute, element));
        }
    }

    TEST(ExportAndroidManifestTest, ANameThePlayerDeclaresItselfIsRefused) {
        ExportAndroidSettings permission = PlainSettings();
        permission.permissions.push_back(ExportAndroidPermission{.name = "android.permission.VIBRATE"});
        ExpectRefused(PlayerManifest(), permission, "android.permission.VIBRATE is already declared");

        ExportAndroidSettings feature = PlainSettings();
        feature.features.push_back(ExportAndroidFeature{.name = "android.hardware.gamepad"});
        ExpectRefused(PlayerManifest(), feature, "android.hardware.gamepad is already declared");

        // A permission and a feature are two names, whatever they are called
        ExportAndroidSettings other = PlainSettings();
        other.features.push_back(ExportAndroidFeature{.name = "android.permission.VIBRATE"});
        EXPECT_TRUE(RewriteExportAndroidManifest(PlayerManifest(), other).has_value());
    }

}  // namespace BECore::Tests
