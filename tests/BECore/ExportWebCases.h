#pragma once

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/Path.h>
#include <Common/TestFiles.h>
#include <CoreSDL/ImageFile.h>
#include <CoreSDL/SDLScreenshot.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// `tools/export/tests/web_page_cases.json`: the project trees and what a web page takes from them, which the export script's pytest reads too
    class ExportWebCases {
    public:
        ExportWebCases() : _text(ReadFile(Path(__FILE__).Parent().Parent().Parent() / "tools" / "export" / "tests" / "web_page_cases.json")) {
            EXPECT_TRUE(_tape.Parse(_text).has_value());
        }

        /// The cases of `streamed` or `webApp`
        [[nodiscard]] JsonView Section(StringView name) const {
            const Optional<JsonView> section = JsonView(_tape, 0).Find(name);
            EXPECT_TRUE(section.has_value()) << name.data();
            return section.value_or(JsonView{});
        }

    private:
        String _text;
        JsonTape _tape;
    };

    /// The text of the member @p key, empty without one
    inline String CaseText(const JsonView& entry, StringView key) {
        String text;
        if (const Optional<JsonView> value = entry.Find(key)) {
            EXPECT_TRUE(value->ReadText(text)) << key.data();
        }
        return text;
    }

    /// The text of a case with `{project}` replaced by the path of @p project
    inline String WithProject(String text, const Path& project) {
        constexpr StringView kPlaceholder = "{project}";
        for (size_t at = text.find(kPlaceholder.data()); at != String::npos; at = text.find(kPlaceholder.data())) {
            text.replace(at, kPlaceholder.size(), project.View().data(), project.View().size());
        }
        return text;
    }

    inline void WriteSquarePng(const Path& file, uint32_t side) {
        const auto png = EncodePng(PixelBuffer{side, side, Vector<uint8_t>(size_t{side} * side * kBytesPerPixel, UINT8_MAX)}, 0);
        ASSERT_TRUE(png.has_value()) << png.error().c_str();
        WriteFile(file, StringView(reinterpret_cast<const char*>(png->bytes.data()), png->bytes.size()));
    }

    /// The `files` and `pngs` of a case, written below @p project byte for byte
    inline void WriteCaseProject(const Path& project, const JsonView& entry) {
        MakeDirectory(project);
        String name;
        String text;
        if (const Optional<JsonView> files = entry.Find("files")) {
            for (const JsonMember member : files->Members()) {
                ASSERT_TRUE(member.key.ReadText(name) && member.value.ReadText(text));
                WriteFile(project / name, text);
            }
        }
        if (const Optional<JsonView> pngs = entry.Find("pngs")) {
            for (const JsonMember member : pngs->Members()) {
                ASSERT_TRUE(member.key.ReadText(name) && member.value.AsUint64());
                ASSERT_NO_FATAL_FAILURE(WriteSquarePng(project / name, static_cast<uint32_t>(*member.value.AsUint64())));
            }
        }
    }

}  // namespace BECore::Tests
