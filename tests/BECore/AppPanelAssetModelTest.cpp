#include <BECore/AppControlTest.h>
#include <BECore/Reflection/TypedRef.h>
#include <Common/AllocCheck.h>
#include <Common/Printers.h>
#include <Common/TestText.h>
#include <Widgets/AppPanel/AppPanelAssetModel.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The row of `AppPanelView::methods` whose signature starts with @p name
        size_t MethodRow(const AppPanelView& view, StringView name) {
            for (size_t i = 0; i < view.methods.size(); ++i) {
                if (StringView(view.methods[i].signature).starts_with(name)) {
                    return i;
                }
            }
            ADD_FAILURE() << "no method row " << String(name).c_str();
            return 0;
        }

        String IndexText(size_t index) {
            return ToString(index);
        }

    }  // namespace

    class AppPanelAssetModelTest : public ::testing::Test {
    protected:
        const AppPanelView& View() const {
            return _model.GetView();
        }

        /// The view the way the panel's input writes it: through the object the model hands out
        AppPanelView& Edit() {
            return *static_cast<AppPanelView*>(_model.GetObject().Address());
        }

        bool Run(const PoolString command, StringView argument = {}) {
            return _model.RunCommand(command.ToStringView(), argument);
        }

        FakeControllableGame _game;
        AppPanelAssetModel _model;
    };

    TEST_F(AppPanelAssetModelTest, TheViewOfAControllableGameHasItsNameVersionActionsAndState) {
        _model.SetApp(&_game);

        EXPECT_TRUE(View().hasApp);
        EXPECT_TRUE(View().isControllable);
        EXPECT_FALSE(View().notControllable);
        EXPECT_TRUE(Contains(View().appName, "FakeControllable"));
        EXPECT_EQ(View().versionText, "v0");
        EXPECT_EQ(View().countText, "1 / 1");
        EXPECT_TRUE(View().showActionsList);
        ASSERT_EQ(View().actions.size(), 1u);
        EXPECT_EQ(View().actions[0].label, "inc");
        EXPECT_EQ(View().actions[0].index, 0u);
        EXPECT_TRUE(Contains(View().stateText, "\"counter\": 0"));
        EXPECT_TRUE(View().showMethods);
        EXPECT_FALSE(View().resultOk || View().resultError);
    }

    TEST_F(AppPanelAssetModelTest, TheFilterTypedIntoTheViewNarrowsTheActions) {
        _model.SetApp(&_game);

        Edit().filter = "zzz";
        _model.Update();
        EXPECT_FALSE(View().showActionsList);
        EXPECT_TRUE(View().actions.empty());
        EXPECT_TRUE(View().noActionMatches);
        EXPECT_FALSE(View().noActionsLegal);
        EXPECT_EQ(View().countText, "0 / 1");

        Edit().filter = "INC";
        _model.Update();
        EXPECT_EQ(View().actions.size(), 1u);
        EXPECT_FALSE(View().noActionMatches);
    }

    TEST_F(AppPanelAssetModelTest, PerformByIndexChangesTheGameAndShowsTheResult) {
        _model.SetApp(&_game);

        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelPerform, "0"));

        EXPECT_EQ(_game.counter, 1);
        EXPECT_TRUE(View().resultOk);
        EXPECT_FALSE(View().resultError);
        EXPECT_EQ(View().lastResult, "{\"counter\":1}");
        EXPECT_TRUE(Contains(View().stateText, "\"counter\": 1"));
    }

    TEST_F(AppPanelAssetModelTest, AnArgumentThatIsNoIndexOrIsPastTheListDoesNothing) {
        _model.SetApp(&_game);

        for (const char* argument : {"", "x", "-1", "1", "99999999999999999999", "0 "}) {
            EXPECT_TRUE(Run(EditorCommandIds::kAppPanelPerform, argument)) << argument;
        }
        EXPECT_EQ(_game.counter, 0);
        EXPECT_FALSE(View().resultOk || View().resultError);

        const size_t past = View().methods.size();
        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelCall, IndexText(past)));
        EXPECT_FALSE(View().resultOk || View().resultError);
    }

    TEST_F(AppPanelAssetModelTest, ResetByCommandStartsTheGameOver) {
        _game.counter = 4;
        ++_game.version;
        _model.SetApp(&_game);

        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelReset));

        EXPECT_EQ(_game.counter, 0);
        EXPECT_TRUE(View().resultOk);
        EXPECT_EQ(View().lastResult, "ok");
    }

    TEST_F(AppPanelAssetModelTest, ACallRunsTheMethodWithTheArgumentsTypedInItsRow) {
        _model.SetApp(&_game);
        const size_t row = MethodRow(View(), "AddToCounter");
        EXPECT_TRUE(View().methods[row].callable);
        EXPECT_TRUE(View().methods[row].hasParams);

        Edit().methods[row].arguments = "amount=5";
        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelCall, IndexText(row)));

        EXPECT_EQ(_game.counter, 5);
        EXPECT_TRUE(View().resultOk);

        Edit().methods[row].arguments = "amount=text";
        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelCall, IndexText(row)));
        EXPECT_TRUE(View().resultError);
        EXPECT_EQ(_game.counter, 5);
    }

    TEST_F(AppPanelAssetModelTest, TheArgumentsTypedForAMethodSurviveAStateChangeAndAreDroppedWithAnotherGame) {
        _model.SetApp(&_game);
        const size_t row = MethodRow(View(), "AddToCounter");
        Edit().methods[row].arguments = "amount=2";

        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelPerform, "0"));
        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelPerform, "0"));
        EXPECT_EQ(View().methods[row].arguments, "amount=2");

        FakeControllableGame other;
        _model.SetApp(&other);
        EXPECT_TRUE(View().methods[MethodRow(View(), "AddToCounter")].arguments.empty());
    }

    TEST_F(AppPanelAssetModelTest, AGameThatIsNotControllableHasNoActionsOrState) {
        FakePlainGame plain;
        _model.SetApp(&plain);

        EXPECT_TRUE(View().hasApp);
        EXPECT_FALSE(View().isControllable);
        EXPECT_TRUE(View().notControllable);
        EXPECT_FALSE(View().noActionsLegal);
        EXPECT_FALSE(View().showActionsList);
        EXPECT_TRUE(View().versionText.empty());
        EXPECT_TRUE(View().stateText.empty());
        EXPECT_TRUE(View().actions.empty());

        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelReset));
        EXPECT_EQ(plain.resetCalls, 1);
    }

    TEST_F(AppPanelAssetModelTest, NoGameShowsOnlyTheEmptyState) {
        _model.SetApp(nullptr);

        EXPECT_FALSE(View().hasApp);
        EXPECT_FALSE(View().isControllable);
        EXPECT_FALSE(View().notControllable);
        EXPECT_TRUE(View().appName.empty());
        EXPECT_TRUE(View().actions.empty());
        EXPECT_TRUE(View().methods.empty());
        EXPECT_FALSE(View().showMethods);

        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelPerform, "0"));
        EXPECT_TRUE(Run(EditorCommandIds::kAppPanelReset));
        EXPECT_FALSE(View().resultOk || View().resultError);
    }

    TEST_F(AppPanelAssetModelTest, ACommandOfAnotherModelIsNotTaken) {
        _model.SetApp(&_game);

        EXPECT_FALSE(_model.RunCommand("fileChanges.rescan", ""));
        EXPECT_FALSE(_model.RunCommand("appPanel.unknown", "0"));
        EXPECT_FALSE(_model.RunCommand("", ""));
    }

    TEST_F(AppPanelAssetModelTest, AChangeOfTheGameOutsideThePanelShowsOnTheNextUpdate) {
        _model.SetApp(&_game);

        _game.counter = 7;
        ++_game.version;
        _model.Update();

        EXPECT_EQ(View().versionText, "v1");
        EXPECT_TRUE(Contains(View().stateText, "\"counter\": 7"));
    }

    TEST_F(AppPanelAssetModelTest, TheSourceOfTheGameGivesTheGameItselfAndNothingWithoutOne) {
        ActiveAppSourceModel source;
        source.SetApp(nullptr);
        EXPECT_FALSE(source.GetObject());

        source.SetApp(&_game);
        const TypedRef object = source.GetObject();
        ASSERT_TRUE(object);
        EXPECT_EQ(object.object, static_cast<void*>(&_game));
        EXPECT_FALSE(source.RunCommand("appPanel.reset", ""));
    }

    TEST_F(AppPanelAssetModelTest, ASteadyUpdateAllocatesNothing) {
        _model.SetApp(&_game);
        _model.Update();

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < 20; ++frame) {
                _model.Update();
            }
        });
    }

}  // namespace BECore::Tests
