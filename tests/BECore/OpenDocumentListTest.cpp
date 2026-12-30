// The list of a source's open documents and the holder of a source's registrations, over a document and a source of the test's own.

#include <BECore/Control/ControlProperty.h>
#include <BECore/Widgets/OpenDocumentList.h>
#include <BECore/Widgets/RegisteredDocumentSource.h>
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

        class ProbeSource final : public ContentDocumentSource {
        public:
            EditorDocumentKind GetKind() const override {
                return EditorDocumentKind::Material;
            }

            void AppendFiles(Vector<EditorDocumentState>& /*out*/) override {}

            std::expected<ContentDocument*, ControlError> Open(StringView /*path*/) override {
                return nullptr;
            }

            ContentDocument* Find(StringView /*id*/) override {
                return nullptr;
            }

            void AppendNewKinds(Vector<NewContentKind>& /*out*/) override {}

            void AppendUnsaved(Vector<EditorDocumentState>& out) const {
                EditorDocumentState state;
                state.id = "probe";
                out.push_back(std::move(state));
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

        TEST(RegisteredDocumentSourceTest, TheSourceIsRegisteredInBothRegistriesWhileItsHolderLives) {
            ContentDocuments contentDocuments;
            EditorDocuments editorDocuments;
            {
                const RegisteredDocumentSource<ProbeSource> registered(MakeUnique<ProbeSource>(), contentDocuments, editorDocuments);

                EXPECT_TRUE(contentDocuments.Supports(EditorDocumentKind::Material));
                EXPECT_EQ(editorDocuments.Collect().size(), 1u);
            }

            EXPECT_FALSE(contentDocuments.Supports(EditorDocumentKind::Material));
            EXPECT_TRUE(editorDocuments.Collect().empty());
        }

    }  // namespace

}  // namespace BECore::Tests
