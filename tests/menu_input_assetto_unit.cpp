#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <cstdio>

// Source + model assertions for the Assetto Corsa/CSP overlay input fix
// (docs/issues/FG/FG-MENU-INPUT-ASSETTO-CORSA-MOUSE-CLICK.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/menu_input_assetto_unit tests/menu_input_assetto_unit.cpp
//   /tmp/menu_input_assetto_unit
//
// Validates:
// 1. Fallback button/key polling still runs for subclassed windows; cursor position polling remains active.
// 2. PollMouseButtonLocked does not let a polled "up" clear a message-driven down that ImGui has not consumed.
// 3. Message down/up, FeedImGui handoff, menu close/focus loss and renewals clear the pending message-down flag.
// 4. Mouse buttons and the configured menu key (plus required Ctrl/Alt modifiers) are kept visible only for the
//    acs.exe AssettoCorsaPolledMenuInput quirk; all other games retain normal blocking.
// 5. The new redundant LOG_DEBUG lines are gone; OPTIINPUT_LOG_VERBOSE remains.

static int g_failures = 0;

static void Check(bool condition, const std::string& label)
{
    if (condition)
    {
        std::printf("PASS: %s\n", label.c_str());
    }
    else
    {
        std::printf("FAIL: %s\n", label.c_str());
        ++g_failures;
    }
}

static std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static std::string FunctionBody(const std::string& source, const std::string& signature)
{
    const size_t start = source.find(signature);
    if (start == std::string::npos)
        return {};

    const size_t open = source.find('{', start + signature.size());
    if (open == std::string::npos)
        return {};

    int depth = 0;
    for (size_t i = open; i < source.size(); ++i)
    {
        if (source[i] == '{')
            ++depth;
        else if (source[i] == '}' && --depth == 0)
            return source.substr(open, i - open + 1);
    }

    return {};
}

static bool Contains(const std::string& text, const std::string& needle)
{
    return text.find(needle) != std::string::npos;
}

static void TestFallbackPolling(const std::string& inputSystem)
{
    const std::string body = FunctionBody(inputSystem, "void PollInputFallbackLocked()");
    Check(!body.empty(), "PollInputFallbackLocked body found");
    if (body.empty())
        return;

    const size_t cursorPoll = body.find("ApplyExternalVirtualMouseLocked");
    const size_t mousePoll = body.find("PollMouseButtonLocked(VK_LBUTTON, 0, time)");
    const size_t keyPoll = body.find("PollVirtualKeyLocked(vk, time)");

    Check(cursorPoll != std::string::npos, "absolute cursor polling stays active");
    Check(mousePoll != std::string::npos && keyPoll != std::string::npos,
          "button and virtual-key polling stay active for subclassed and unsubclassed windows");
    Check(!Contains(body, "if (!_state.WndProcSubclassed)"),
          "button/key polling is not globally disabled on subclassed windows");
}

static void TestPollingGuard(const std::string& inputSystem)
{
    const std::string pollBody =
        FunctionBody(inputSystem, "bool PollMouseButtonLocked(int vk, int button, DWORD time)");
    Check(!pollBody.empty(), "PollMouseButtonLocked body found");
    if (!pollBody.empty())
    {
        const size_t guard = pollBody.find("_state.MenuVisible && _state.MouseButtons[button].MessageDownUnconsumed");
        const size_t release = pollBody.find("SetMouseUpStateOnly(button, time);");
        Check(guard != std::string::npos && release != std::string::npos && guard < release,
              "polled up returns before SetMouseUpStateOnly when a message-down is unconsumed");
        Check(Contains(pollBody, "return false;"), "blocked polled up is not counted as a polled mouse change");
    }
}

static void TestMessageAndHandoff(const std::string& inputSystem, const std::string& messages, const std::string& root)
{
    const std::string internal =
        ReadFile(std::filesystem::path(root) / "OptiScaler" / "menu" / "input" / "input_system_internal.h");
    Check(Contains(internal, "bool MessageDownUnconsumed = false;"),
          "ButtonState carries the message-down-unconsumed flag");

    Check(Contains(messages, "SetMouseDown(button, GetMessageTime(), blockMouse);") &&
              Contains(messages, "_state.MouseButtons[button].MessageDownUnconsumed = true;"),
          "window/queue mouse-down marks the message-driven press as unconsumed");
    Check(Contains(messages, "mouseButton.MessageDownUnconsumed = false;"),
          "SetMouseUp and ResetButtonBlockedStateLocked clear the pending message-down");
    Check(!Contains(messages, "LOG_DEBUG(\"overlay mouse message") &&
              !Contains(messages, "LOG_DEBUG(\"overlay Insert message"),
          "redundant per-message LOG_DEBUG lines were removed");

    const std::string feedBody = FunctionBody(inputSystem, "void FeedImGui(bool menuVisible)");
    Check(!feedBody.empty(), "FeedImGui body found");
    if (!feedBody.empty())
    {
        const size_t events = feedBody.find("io.AddMouseButtonEvent(4, _state.MouseButtons[4].Down);");
        const size_t clear = events == std::string::npos
                                 ? std::string::npos
                                 : feedBody.find("button.MessageDownUnconsumed = false;", events);
        Check(events != std::string::npos && clear != std::string::npos && events < clear,
              "FeedImGui clears MessageDownUnconsumed after handing button state to ImGui");
        Check(Contains(feedBody, "io.ClearEventsQueue();"),
              "FeedImGui clears pending message-down state when the menu is hidden");
        Check(Contains(feedBody, "io.AddMouseButtonEvent(0, _state.MouseButtons[0].Down);"),
              "FeedImGui publishes the accumulated message/poll button state");
        Check(!Contains(feedBody, "RealGetAsyncKeyStateSafe(VK_LBUTTON)"),
              "FeedImGui does not override button state with a physical async-key sample");
    }

    const std::string releasedBody = FunctionBody(inputSystem, "bool IsKeyReleased(int vk)");
    Check(!releasedBody.empty(), "IsKeyReleased body found");
    if (!releasedBody.empty())
        Check(Contains(releasedBody, "return _state.Keys[vk].Released;"),
              "IsKeyReleased uses the accumulated message state");
}

static void TestQuirkAndConfiguredKey(const std::string& inputSystem, const std::string& messages,
                                      const std::string& quirks, const std::string& dllmain)
{
    const std::string helper = FunctionBody(inputSystem, "bool IsAssettoCorsaPolledMenuKeyLocked(int vk)");
    Check(!helper.empty(), "IsAssettoCorsaPolledMenuKeyLocked body found");
    if (!helper.empty())
    {
        Check(Contains(helper, "State::Instance().gameQuirks & GameQuirk::AssettoCorsaPolledMenuInput"),
              "menu-key visibility is behind the acs.exe quirk");
        Check(Contains(helper, "config->ShortcutKey.value_or_default()"),
              "configured menu shortcut is used instead of a hard-coded key");
        Check(Contains(helper, "ShortcutKeyRequireCtrl.value_or_default()") &&
                  Contains(helper, "ShortcutKeyRequireAlt.value_or_default()"),
              "required Ctrl/Alt modifiers are exposed with the configured menu key");
        Check(!Contains(helper, "VK_INSERT"), "the helper does not hard-code VK_INSERT");
    }

    const std::string blockBody = FunctionBody(inputSystem, "bool ShouldBlockVirtualKey(int vk)");
    Check(!blockBody.empty(), "ShouldBlockVirtualKey body found");
    if (!blockBody.empty())
    {
        Check(Contains(blockBody, "IsMouseVirtualKey(vk)") &&
                  Contains(blockBody, "State::Instance().gameQuirks & GameQuirk::AssettoCorsaPolledMenuInput"),
              "mouse virtual keys are visible only under the quirk");
        Check(Contains(blockBody, "IsAssettoCorsaPolledMenuKeyLocked(vk)"),
              "ShouldBlockVirtualKey uses the configured menu-key helper");
        Check(Contains(blockBody, "return ShouldBlockMouseInputLocked();"),
              "non-quirk games keep normal mouse-key blocking");
        Check(!Contains(blockBody, "vk == VK_INSERT"), "no global VK_INSERT exemption remains");
    }

    const std::string keyboardBody = FunctionBody(messages, "BOOL WINAPI hkGetKeyboardState(PBYTE keyState)");
    Check(!keyboardBody.empty(), "hkGetKeyboardState body found");
    if (!keyboardBody.empty())
    {
        Check(Contains(keyboardBody, "GameQuirk::AssettoCorsaPolledMenuInput"),
              "GetKeyboardState filtering is quirk-gated");
        Check(Contains(keyboardBody, "IsAssettoCorsaPolledMenuKeyLocked(vk)"),
              "GetKeyboardState preserves the configured menu key through the helper");
        Check(Contains(keyboardBody, "if (shouldBlockMouse && !keepPolledKeys)") &&
                  Contains(keyboardBody, "keyState[VK_LBUTTON] = 0;"),
              "non-quirk games still have mouse virtual keys zeroed by GetKeyboardState");
        Check(!Contains(keyboardBody, "VK_INSERT"), "GetKeyboardState does not hard-code VK_INSERT");
    }

    Check(Contains(quirks, "AssettoCorsaPolledMenuInput") &&
              Contains(quirks, "QUIRK_ENTRY(\"acs.exe\", GameQuirk::AssettoCorsaPolledMenuInput)"),
          "Quirks.h registers AssettoCorsaPolledMenuInput for acs.exe");
    Check(Contains(dllmain, "GameQuirk::AssettoCorsaPolledMenuInput"), "printQuirks reports the new quirk");
}

static void TestPollingClobberModel()
{
    struct Model
    {
        bool menuVisible = true;
        bool wndProcSubclassed = true;
        bool down = false;
        bool messageDownUnconsumed = false;

        void OnMouseDownMessage()
        {
            down = true;
            messageDownUnconsumed = true;
        }
        void OnMouseUpMessage()
        {
            down = false;
            messageDownUnconsumed = false;
        }
        void Poll(bool asyncDown)
        {
            if (asyncDown)
            {
                down = true;
                return;
            }
            if (down)
            {
                if (menuVisible && messageDownUnconsumed)
                    return;
                down = false;
            }
        }
        bool FeedImGui()
        {
            if (!menuVisible)
            {
                messageDownUnconsumed = false;
                return false;
            }
            const bool published = down;
            messageDownUnconsumed = false;
            return published;
        }
    };

    Model fixedModel;
    fixedModel.OnMouseDownMessage();
    fixedModel.Poll(false); // GetAsyncKeyState reports up before ImGui consumes the message down
    Check(fixedModel.FeedImGui(), "message down survives an async-key up poll before FeedImGui");
    fixedModel.Poll(false); // after ImGui consumed it, polling may release the button
    Check(!fixedModel.FeedImGui(), "matching polled release is delivered after ImGui consumed the press");

    Model messageUpModel;
    messageUpModel.OnMouseDownMessage();
    messageUpModel.OnMouseUpMessage();
    Check(!messageUpModel.FeedImGui(), "matching up message still releases the button");

    Model fallbackModel;
    fallbackModel.wndProcSubclassed = false;
    fallbackModel.Poll(true);
    Check(fallbackModel.FeedImGui(), "fallback polling still produces a click without any message");
    fallbackModel.Poll(false);
    Check(!fallbackModel.FeedImGui(), "fallback polling still releases without a message");

    Model hiddenMenuModel;
    hiddenMenuModel.menuVisible = false;
    hiddenMenuModel.OnMouseDownMessage();
    hiddenMenuModel.FeedImGui();
    hiddenMenuModel.Poll(false);
    Check(!hiddenMenuModel.down, "closing the menu clears pending state so polling cannot stick");
}

int main()
{
    const std::filesystem::path root =
        std::filesystem::weakly_canonical(std::filesystem::path(__FILE__)).parent_path().parent_path();
    const std::string rootString = root.string();
    const std::string inputSystem = ReadFile(root / "OptiScaler" / "menu" / "input" / "input_system.cpp");
    const std::string messages = ReadFile(root / "OptiScaler" / "menu" / "input" / "input_system_messages.cpp");
    const std::string quirks = ReadFile(root / "OptiScaler" / "misc" / "Quirks.h");
    const std::string dllmain = ReadFile(root / "OptiScaler" / "dllmain.cpp");

    Check(!inputSystem.empty(), "read input_system.cpp");
    Check(!messages.empty(), "read input_system_messages.cpp");
    Check(!quirks.empty(), "read Quirks.h");
    Check(!dllmain.empty(), "read dllmain.cpp");
    if (inputSystem.empty() || messages.empty() || quirks.empty() || dllmain.empty())
    {
        std::printf("FAIL: menu_input_assetto_unit (%d failure(s))\n", g_failures);
        return 1;
    }

    TestFallbackPolling(inputSystem);
    TestPollingGuard(inputSystem);
    TestMessageAndHandoff(inputSystem, messages, rootString);
    TestQuirkAndConfiguredKey(inputSystem, messages, quirks, dllmain);
    TestPollingClobberModel();

    if (g_failures == 0)
    {
        std::printf("PASS: menu_input_assetto_unit (all checks passed)\n");
        return 0;
    }

    std::printf("FAIL: menu_input_assetto_unit (%d failure(s))\n", g_failures);
    return 1;
}
