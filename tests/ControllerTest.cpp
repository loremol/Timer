#include <gtest/gtest.h>
#include <wx/wx.h>
#include <chrono>
#include <functional>
#include <thread>
#include "../src/App.h"

wxIMPLEMENT_APP_NO_MAIN(app);

class controllerTest : public testing::Test {
protected:
    app *myApp{};
    std::shared_ptr<controller> con;
    size_t timers{}, threads{};

    void SetUp() override {
        remove("timers.txt");
        char name[] = "wxUnitTest";
        int argc = 1;
        char *argv[1] = {name};
        myApp = new app();
        wxApp::SetInstance(myApp);
        wxEntryStart(argc, argv);
        // Log to stderr: a GUI log dialog would block the test, and flushing one
        // in wxEntryCleanup() after myApp is deleted crashes.
        delete wxLog::SetActiveTarget(new wxLogStderr);
        myApp->OnInit();
        con = myApp->c;
        con->setNamePrompt([](auto &, auto &, auto &) { return wxString("Test timer"); });
    }

    void TearDown() override {
        con.reset();
        myApp->OnExit();
        delete myApp;
        wxEntryCleanup();
    }

    void updateTimerCount() {
        timers = con->getTimers().size();
    }

    void updateThreadCount() {
        threads = con->getThreads().size();
    }

    frame *view() {
        return dynamic_cast<frame *>(con->getView());
    }

    // Processes pending wx events (e.g. those posted by timer threads) until cond() holds.
    static bool pumpUntil(const std::function<bool()> &cond, int timeoutMs = 3000) {
        for (int waited = 0; waited < timeoutMs; waited += 20) {
            wxYield();
            if (cond()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return cond();
    }
};

TEST_F(controllerTest, Timers) {
    updateTimerCount();
    con->createNewTimer();
    ASSERT_EQ(con->getTimers().size(), timers + 1);

    con->deleteSelectedTimer();
    ASSERT_EQ(con->getTimers().size(), timers);
}

TEST_F(controllerTest, Threads) {
    updateThreadCount();
    con->createNewTimer();
    con->startSelectedTimer();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(myApp->c->getSelectedTimer()->isRunning(), true);
    EXPECT_EQ(myApp->c->getThreads().size(), threads + 1);

    con->stopSelectedTimer();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(myApp->c->getSelectedTimer()->isRunning(), false);
    EXPECT_EQ(myApp->c->getThreads().size(), threads);
}

// Prompt stub: the first call cancels (wxGetTextFromUser returns "" on Cancel);
// any later call would answer "fallback".
static namePrompt cancellingPrompt(int &calls) {
    return [&calls](auto &, auto &, auto &) { return ++calls == 1 ? wxString() : wxString("fallback"); };
}

TEST_F(controllerTest, CancellingNewTimerCreatesNothing) {
    int calls = 0;
    con->setNamePrompt(cancellingPrompt(calls));
    con->createNewTimer();
    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(con->getTimers().empty());
}

TEST_F(controllerTest, CancellingRenameKeepsName) {
    con->createNewTimer();
    int calls = 0;
    con->setNamePrompt(cancellingPrompt(calls));
    con->renameSelectedTimer();
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(con->getSelectedTimer()->getName(), "Test timer");
}

TEST_F(controllerTest, DeletingFirstTimerSelectsNext) {
    con->createNewTimer();
    con->createNewTimer();
    auto second = con->getTimers()[1];
    view()->timerList()->SetSelection(0);
    con->updateTimerView();

    con->deleteSelectedTimer();

    ASSERT_EQ(con->getTimers().size(), 1u);
    ASSERT_NE(con->getSelectedTimer(), nullptr);
    EXPECT_EQ(con->getSelectedTimer(), second);
    EXPECT_EQ(view()->timerList()->GetSelection(), 0);
    con->createNewTimer(); // segfaulted when nothing was selected
    EXPECT_EQ(con->getTimers().size(), 2u);
}

TEST_F(controllerTest, DeletingLastTimerSelectsPrevious) {
    con->createNewTimer();
    con->createNewTimer();
    auto first = con->getTimers()[0];
    view()->timerList()->SetSelection(1);
    con->updateTimerView();

    con->deleteSelectedTimer();

    ASSERT_EQ(con->getTimers().size(), 1u);
    EXPECT_EQ(con->getSelectedTimer(), first);
    EXPECT_EQ(view()->timerList()->GetSelection(), 0);
}

TEST_F(controllerTest, DeletingOnlyTimerClearsSelection) {
    con->createNewTimer();

    con->deleteSelectedTimer();

    EXPECT_TRUE(con->getTimers().empty());
    EXPECT_EQ(con->getSelectedTimer(), nullptr);
    EXPECT_EQ(view()->timerList()->GetSelection(), wxNOT_FOUND);
    con->createNewTimer();
    EXPECT_EQ(con->getTimers().size(), 1u);
}

TEST_F(controllerTest, SpinControlsLockedWhileRunning) {
    con->createNewTimer();
    con->startSelectedTimer();
    // The Start button is disabled once the TimerStarted event has been handled.
    ASSERT_TRUE(pumpUntil([&] { return !view()->getStartButton()->IsEnabled(); }));

    for (auto *spinCtrl: view()->timeControls()) EXPECT_FALSE(spinCtrl->IsEnabled());

    con->stopSelectedTimer();
    for (auto *spinCtrl: view()->timeControls()) EXPECT_TRUE(spinCtrl->IsEnabled());
}

TEST_F(controllerTest, SpinControlsEnabledForStoppedTimerWhileAnotherRuns) {
    con->createNewTimer();
    con->createNewTimer(); // selected: index 1
    con->startSelectedTimer();
    ASSERT_TRUE(pumpUntil([&] { return !view()->getStartButton()->IsEnabled(); }));

    view()->timerList()->SetSelection(0);
    con->updateTimerView();

    ASSERT_FALSE(con->getSelectedTimer()->isRunning());
    for (auto *spinCtrl: view()->timeControls()) EXPECT_TRUE(spinCtrl->IsEnabled());
}

TEST_F(controllerTest, DatesClearedWhenTimerFinishesOnItsOwn) {
    con->createNewTimer();
    for (auto *spinCtrl: view()->timeControls()) spinCtrl->SetValue(0);
    view()->timeControls()[5]->SetValue(1); // seconds
    con->updateSelectedTimerDuration();
    con->startSelectedTimer();
    ASSERT_TRUE(pumpUntil([&] { return !view()->startDate()->GetLabel().empty(); }));

    ASSERT_TRUE(pumpUntil([&] { return con->getThreads().empty(); }));

    EXPECT_EQ(view()->startDate()->GetLabel().ToStdString(), "");
    EXPECT_EQ(view()->endDate()->GetLabel().ToStdString(), "");
}
