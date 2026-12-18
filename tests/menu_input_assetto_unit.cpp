#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// Source + model assertions for the Assetto Corsa/CSP overlay input fix
// (docs/issues/FG/FG-MENU-INPUT-ASSETTO-CORSA-MOUSE-CLICK.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/menu_input_assetto_unit tests/menu_input_assetto_unit.cpp
//   /tmp/menu_input_assetto_unit
//
// Validates:
// 1. Subclassed windows do not merge GetAsyncKeyState button/key polling into the message-driven state;
//    cursor position polling remains active for every window.
// 2. Mouse virtual keys and VK_INSERT are left visible to games that derive legacy messages by polling
//    GetAsyncKeyState / GetKeyState / GetKeyboardState (Assetto Corsa with CSP).
// 3. ImGui receives the message-driven button state and released shortcuts; no physical async-key edge
//    overrides the message state at handoff.
// 4. A model replay: a message-driven down state is not cleared by a later GetAsyncKeyState poll returning 0.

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

static void TestPollingGate(const std::string& inputSystem)
{
    const std::string body = FunctionBody(inputSystem, "void PollInputFallbackLocked()");
    Check(!body.empty(), "PollInputFallbackLocked body found");
    if (body.empty())
        return;

    const size_t gate = body.find("if (!_state.WndProcSubclassed)");
    const size_t cursorPoll = body.find("ApplyExternalVirtualMouseLocked");
    const size_t mousePoll = body.find("PollMouseButtonLocked(VK_LBUTTON, 0, time)");
    const size_t keyPoll = body.find("PollVirtualKeyLocked(vk, time)");

    Check(gate != std::string::npos, "button/key polling is gated on !WndProcSubclassed");
    Check(cursorPoll != std::string::npos && cursorPoll < gate,
          "absolute cursor polling still runs before the subclassed-window gate");
    Check(mousePoll != std::string::npos && gate < mousePoll,
          "GetAsyncKeyState mouse-button polling only runs when the window is not subclassed");
    Check(keyPoll != std::string::npos && gate < keyPoll,
          "GetAsyncKeyState keyboard polling only runs when the window is not subclassed");
}

static void TestVirtualKeyVisibility(const std::string& inputSystem, const std::string& messages)
{
    const std::string blockBody = FunctionBody(inputSystem, "bool ShouldBlockVirtualKey(int vk)");
    Check(!blockBody.empty(), "ShouldBlockVirtualKey body found");
    if (!blockBody.empty())
    {
        const size_t earlyReturn = blockBody.find("IsMouseVirtualKey(vk) || vk == VK_INSERT");
        const size_t lock = blockBody.find("std::unique_lock lock(_state.Mutex)");
        Check(earlyReturn != std::string::npos && lock != std::string::npos && earlyReturn < lock,
              "ShouldBlockVirtualKey leaves mouse keys and VK_INSERT unblocked before taking the lock");
        Check(Contains(blockBody, "return false;"), "ShouldBlockVirtualKey returns false for synthetic-input keys");
        Check(!Contains(blockBody, "return ShouldBlockMouseInputLocked();"),
              "ShouldBlockVirtualKey no longer hides mouse keys from GetAsyncKeyState/GetKeyState");
    }

    const std::string keyboardBody = FunctionBody(messages, "BOOL WINAPI hkGetKeyboardState(PBYTE keyState)");
    Check(!keyboardBody.empty(), "hkGetKeyboardState body found");
    if (!keyboardBody.empty())
    {
        Check(Contains(keyboardBody, "if (!IsMouseVirtualKey(vk) && vk != VK_INSERT)"),
              "hkGetKeyboardState keeps mouse virtual keys and VK_INSERT visible");
        Check(!Contains(keyboardBody, "keyState[VK_LBUTTON] = 0;"),
              "hkGetKeyboardState no longer zeroes mouse buttons");
    }
}

static void TestImGuiHandoff(const std::string& inputSystem)
{
    const std::string feedBody = FunctionBody(inputSystem, "void FeedImGui(bool menuVisible)");
    Check(!feedBody.empty(), "FeedImGui body found");
    if (!feedBody.empty())
    {
        Check(Contains(feedBody, "io.AddMouseButtonEvent(0, _state.MouseButtons[0].Down);"),
              "FeedImGui publishes the message-driven left-button state");
        Check(!Contains(feedBody, "RealGetAsyncKeyStateSafe(VK_LBUTTON)"),
              "FeedImGui no longer overrides the button state with a physical async-key sample");
    }

    const std::string releasedBody = FunctionBody(inputSystem, "bool IsKeyReleased(int vk)");
    Check(!releasedBody.empty(), "IsKeyReleased body found");
    if (!releasedBody.empty())
        Check(Contains(releasedBody, "return _state.Keys[vk].Released;"),
              "IsKeyReleased uses the accumulated message state");
}

static void TestPollingClobberModel()
{
    // A synthetic click delivers WM_LBUTTONDOWN, then Present runs before WM_LBUTTONUP. Wine's
    // GetAsyncKeyState(VK_LBUTTON) reports 0 here, so the old unconditional poll cleared Down before
    // FeedImGui saw it. With the fixed gate, only message state updates the button while subclassed.
    struct Model
    {
        bool wndProcSubclassed = true;
        bool down = false;

        void OnMouseDownMessage() { down = true; }
        void OnMouseUpMessage() { down = false; }
        void Poll(bool oldBehavior)
        {
            const bool asyncDown = false; // GetAsyncKeyState returns 0 in the failing game/session
            if (oldBehavior || !wndProcSubclassed)
                down = asyncDown;
        }
        bool FeedImGui() const { return down; }
    };

    Model oldModel;
    oldModel.OnMouseDownMessage();
    oldModel.Poll(true);
    Check(!oldModel.FeedImGui(), "old behavior: polling clobbers a message-driven down before ImGui");

    Model fixedModel;
    fixedModel.OnMouseDownMessage();
    fixedModel.Poll(false);
    Check(fixedModel.FeedImGui(), "fixed behavior: subclassed window keeps the message-driven down for ImGui");
    fixedModel.OnMouseUpMessage();
    Check(!fixedModel.FeedImGui(), "fixed behavior: the matching up message still releases the button");

    Model fallbackModel;
    fallbackModel.wndProcSubclassed = false;
    fallbackModel.OnMouseDownMessage();
    fallbackModel.Poll(false);
    Check(!fallbackModel.FeedImGui(), "fallback behavior: unsubclassed windows still poll GetAsyncKeyState");
}

int main()
{
    const std::filesystem::path root =
        std::filesystem::weakly_canonical(std::filesystem::path(__FILE__)).parent_path().parent_path();
    const std::string inputSystem = ReadFile(root / "OptiScaler" / "menu" / "input" / "input_system.cpp");
    const std::string messages = ReadFile(root / "OptiScaler" / "menu" / "input" / "input_system_messages.cpp");

    Check(!inputSystem.empty(), "read input_system.cpp");
    Check(!messages.empty(), "read input_system_messages.cpp");
    if (inputSystem.empty() || messages.empty())
    {
        std::printf("FAIL: menu_input_assetto_unit (%d failure(s))\n", g_failures);
        return 1;
    }

    TestPollingGate(inputSystem);
    TestVirtualKeyVisibility(inputSystem, messages);
    TestImGuiHandoff(inputSystem);
    TestPollingClobberModel();

    if (g_failures == 0)
    {
        std::printf("PASS: menu_input_assetto_unit (all checks passed)\n");
        return 0;
    }

    std::printf("FAIL: menu_input_assetto_unit (%d failure(s))\n", g_failures);
    return 1;
}
