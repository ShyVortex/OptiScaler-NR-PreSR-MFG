#include "../OptiScaler/menu/StartupToastQueue.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// Toasts raised before the overlay exists must be built on its first frame, or ImGuiNotify's dismiss clock runs out
// before they are seen (FG-NVNGXFG-OUTPUT-IGNORED-WARNING.md, Lost Soul Aside: queued at DllMain, first overlay
// frame 48 s later, 20 s toast never shown).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -pthread -o /tmp/startup_toast_queue_unit tests/startup_toast_queue_unit.cpp
//   /tmp/startup_toast_queue_unit
//
// Validates:
// 1. Nothing runs at Push; Flush runs every action once, in push order, and returns the count; a second Flush runs
//    nothing. Empty actions are ignored.
// 2. The toast is built at Flush time, not at Push time (a clock read inside the action is after the delay).
// 3. Actions pushed from another thread while the queue is flushed are neither lost nor run twice; an action may
//    push again (it runs on the next Flush, not inside the current one).
// 4. DllMain pushes the nvngxfg toast through the queue, never with a direct ImGui::InsertNotification at startup.
// 5. The overlay flushes the queue in UpdateVersionAndStartupNotifications, before BeginMenuFrameIfNeeded decides
//    whether to start an ImGui frame (it does when notifications are pending), and never in RenderNotifications:
//    a toast inserted there was drawn without ImGui::NewFrame and crashed pre5 on the next frame.

static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                                               \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

static std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static void Test1_Order()
{
    StartupToasts::Queue queue;
    std::vector<int> ran;
    queue.Push([&] { ran.push_back(1); });
    queue.Push({});
    queue.Push([&] { ran.push_back(2); });
    CHECK(ran.empty());
    CHECK(queue.PendingCount() == 2);
    CHECK(queue.Flush() == 2);
    CHECK((ran == std::vector<int> { 1, 2 }));
    CHECK(queue.Flush() == 0);
    CHECK(ran.size() == 2 && queue.PendingCount() == 0);
    std::printf("Test 1 done\n");
}

static void Test2_BuiltAtFlush()
{
    using Clock = std::chrono::steady_clock;
    StartupToasts::Queue queue;
    const auto pushed = Clock::now();
    Clock::time_point built {};
    queue.Push([&] { built = Clock::now(); });
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    queue.Flush();
    CHECK(built - pushed >= std::chrono::milliseconds(30));
    std::printf("Test 2 done\n");
}

static void Test3_Threads()
{
    StartupToasts::Queue queue;
    std::atomic<int> ran { 0 };
    constexpr int kPushes = 2000;
    std::thread producer(
        [&]
        {
            for (int i = 0; i < kPushes; ++i)
                queue.Push([&] { ran.fetch_add(1); });
        });
    while (ran.load() < kPushes)
        queue.Flush();
    producer.join();
    queue.Flush();
    CHECK(ran.load() == kPushes);

    int nested = 0;
    queue.Push([&] { queue.Push([&] { ++nested; }); });
    CHECK(queue.Flush() == 1 && nested == 0);
    CHECK(queue.Flush() == 1 && nested == 1);
    std::printf("Test 3 done\n");
}

static void Test4_DllMain()
{
    const std::string source = ReadSource("OptiScaler/dllmain.cpp");
    CHECK(source.find("#include <menu/StartupToastQueue.h>") != std::string::npos);
    const size_t warn = source.find("LOG_WARN(\"FGInput=nvngxfg: FGOutput={} is ignored;");
    const size_t push = source.find("StartupToasts::Instance().Push(", warn);
    const size_t insert = source.find("ImGui::InsertNotification(", push);
    const size_t toast =
        source.find("ImGuiToastType::Warning, 20000, NvngxFgConfigPolicy::kOutputIgnoredMessage", push);
    CHECK(warn != std::string::npos && push != std::string::npos);
    CHECK(insert != std::string::npos && toast != std::string::npos && push < insert && insert < toast);
    // No direct insert between the warning and the push.
    CHECK(source.find("ImGui::InsertNotification(", warn) == insert);
    std::printf("Test 4 done\n");
}

static void Test5_Menu()
{
    const std::string source = ReadSource("OptiScaler/menu/menu_common.cpp");
    CHECK(source.find("#include <menu/StartupToastQueue.h>") != std::string::npos);

    // Flushed in the startup-notification step, the same place the update toast is inserted.
    const size_t startup = source.find("void MenuCommon::UpdateVersionAndStartupNotifications(RenderMenuContext& ctx)");
    const size_t flush = source.find("StartupToasts::Instance().Flush();", startup);
    const size_t nextFn = source.find("\nvoid MenuCommon::", startup + 1);
    CHECK(startup != std::string::npos && flush != std::string::npos && nextFn != std::string::npos);
    CHECK(startup < flush && flush < nextFn);
    CHECK(source.find("StartupToasts::Instance().Flush();", flush + 1) == std::string::npos);

    // That step runs before the frame decision, which starts an ImGui frame only when notifications are pending.
    const size_t render = source.find("bool MenuCommon::RenderMenu(ImVec2 framebufferSize)");
    const size_t step = source.find("UpdateVersionAndStartupNotifications(ctx);", render);
    const size_t begin = source.find("BeginMenuFrameIfNeeded(ctx);", render);
    const size_t draw = source.find("RenderNotifications(ctx);", render);
    CHECK(render != std::string::npos && step != std::string::npos && begin != std::string::npos);
    CHECK(step < begin && begin < draw);

    const size_t decide = source.find("void MenuCommon::BeginMenuFrameIfNeeded(RenderMenuContext& ctx)");
    CHECK(source.find("ImGui::notifications.size() > 0", decide) < source.find("ImGui::NewFrame();", decide));

    // Never inside RenderNotifications: a toast inserted there is drawn without ImGui::NewFrame (pre5 crash).
    const size_t fn = source.find("void MenuCommon::RenderNotifications(RenderMenuContext& ctx)");
    const size_t fnEnd = source.find("\nvoid MenuCommon::", fn + 1);
    const size_t inFn = source.find("StartupToasts::", fn);
    CHECK(fn != std::string::npos && (inFn == std::string::npos || inFn > fnEnd));
    std::printf("Test 5 done\n");
}

int main()
{
    Test1_Order();
    Test2_BuiltAtFlush();
    Test3_Threads();
    Test4_DllMain();
    Test5_Menu();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 5 tests passed\n");
    return 0;
}
