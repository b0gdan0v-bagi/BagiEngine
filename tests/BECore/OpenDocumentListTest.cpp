// The list of a source's open documents, over a document of the test's own.

#include <BECore/Control/ControlProperty.h>
#include <BECore/Widgets/OpenDocumentList.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        struct ProbeDocument {
            String name;
            bool dirty = false;
            bool readable = true;
            int* destroyed = nullptr;

            ~ProbeDocument() {
                if (destroyed != nullptr) {
                    ++*destroyed;
                }
            }

            std::expected<void, ControlError> Refresh() const {
                if (readable) {
                    return {};
                }
                return std::unexpected(MakeControlError(ControlErrors::kNotEditable, String("unreadable")));
            }

            bool HasUnsavedEdits() const {
                return dirty;
            }

            EditorDocumentState GetInfo() const {
                EditorDocumentState state;
                state.id = name;
                return state;
            }
        };

        class OpenDocumentListTest : public ::testing::Test {
        protected:
            ProbeDocument* Open(StringView name) {
                auto document = MakeUnique<ProbeDocument>();
                document->name = String(name);
                document->destroyed = &_destroyed;
                const auto added = _list.Add(std::move(document));
                return added ? *added : nullptr;
            }

            static Vector<String> Ids(const Vector<EditorDocumentState>& rows) {
                Vector<String> ids;
                for (const EditorDocumentState& row : rows) {
                    ids.push_back(row.id);
                }
                return ids;
            }

            int _destroyed = 0;
            OpenDocumentList<ProbeDocument> _list{[](const ProbeDocument& document) { return StringView(document.name); }};
        };

        TEST_F(OpenDocumentListTest, ADocumentThatRefusesItsReadIsNotKept) {
            auto document = MakeUnique<ProbeDocument>();
            document->name = "a";
            document->readable = false;

            const auto added = _list.Add(std::move(document));

            ASSERT_FALSE(added);
            EXPECT_EQ(added.error().message, "unreadable");
            EXPECT_EQ(_list.Find("a"), nullptr);
        }

        TEST_F(OpenDocumentListTest, CloseDestroysACleanDocumentAndRefusesUnsavedEditsAndAnUnknownKey) {
            ProbeDocument* const dirty = Open("a");
            ASSERT_NE(dirty, nullptr);
            dirty->dirty = true;
            ASSERT_NE(Open("b"), nullptr);

            EXPECT_FALSE(_list.Close("a"));
            EXPECT_FALSE(_list.Close("c"));
            EXPECT_EQ(_destroyed, 0);
            EXPECT_EQ(_list.Find("a"), dirty);

            EXPECT_TRUE(_list.Close("b"));
            EXPECT_EQ(_destroyed, 1);
            EXPECT_EQ(_list.Find("b"), nullptr);
        }

        TEST_F(OpenDocumentListTest, UnsavedRowsAreThoseOfDirtyDocumentsAlone) {
            ASSERT_NE(Open("a"), nullptr);
            ProbeDocument* const dirty = Open("b");
            ASSERT_NE(dirty, nullptr);
            dirty->dirty = true;

            Vector<EditorDocumentState> rows;
            _list.AppendUnsaved(rows);

            EXPECT_EQ(Ids(rows), (Vector<String>{"b"}));
        }

        TEST_F(OpenDocumentListTest, UnlistedRowsAreTheDocumentsNotPassedInTheOrderTheyWereOpened) {
            ASSERT_NE(Open("c"), nullptr);
            const ProbeDocument* const listed = Open("b");
            ASSERT_NE(Open("a"), nullptr);

            Vector<EditorDocumentState> rows;
            _list.AppendUnlisted({listed}, rows);

            EXPECT_EQ(Ids(rows), (Vector<String>{"c", "a"}));
        }

    }  // namespace

}  // namespace BECore::Tests
