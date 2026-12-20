#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// Update-check error logged once, not once per menu frame (port of upstream cdozdil 3e32aacd).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/version_check_log_once_unit tests/version_check_log_once_unit.cpp
//   /tmp/version_check_log_once_unit
//
// Validates:
// 1. UpdateVersionAndStartupNotifications copies State::versionCheckError into the menu context under the mutex.
// 2. Behaviour model: clearing only the copy logs the error every frame; clearing State logs it once.
// 3. RenderMainMenuHeaderMessages logs the error and then clears State::versionCheckError under the mutex.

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

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static std::string FunctionBody(const std::string& source, const std::string& signature)
{
    auto start = source.find(signature);
    if (start == std::string::npos)
        return {};

    auto open = source.find('{', start);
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

// Mirrors the menu: every frame the context gets a fresh copy of the State error.
static int LoggedLines(bool clearState, int frames)
{
    std::string stateError = "Unable to check for updates.";
    int logged = 0;

    for (int frame = 0; frame < frames; ++frame)
    {
        std::string copy = stateError;

        if (!copy.empty())
        {
            ++logged;
            copy.clear();

            if (clearState)
                stateError.clear();
        }
    }

    return logged;
}

int main()
{
    const std::string source = ReadFile("OptiScaler/menu/menu_common.cpp");
    CHECK(!source.empty());

    std::printf("Test 1: the menu copies the State error every frame\n");
    {
        auto body = FunctionBody(source, "void MenuCommon::UpdateVersionAndStartupNotifications(");
        CHECK(!body.empty());
        auto lockPos = body.find("std::scoped_lock lock(state.versionCheckMutex);");
        auto copyPos = body.find("versionStatus.error = state.versionCheckError;");
        CHECK(lockPos != std::string::npos);
        CHECK(copyPos != std::string::npos);
        CHECK(lockPos < copyPos);
    }

    std::printf("Test 2: clearing only the copy logs every frame; clearing State logs once\n");
    {
        CHECK(LoggedLines(false, 1022) == 1022);
        CHECK(LoggedLines(true, 1022) == 1);
    }

    std::printf("Test 3: the header logs, then clears State under the mutex\n");
    {
        auto body = FunctionBody(source, "void MenuCommon::RenderMainMenuHeaderMessages(");
        CHECK(!body.empty());
        auto logPos = body.find("LOG_ERROR(\"Version check failed: {0}\", versionStatus.error);");
        auto lockPos = body.find("std::scoped_lock lock(state.versionCheckMutex);", logPos);
        auto clearPos = body.find("state.versionCheckError.clear();", logPos);
        CHECK(logPos != std::string::npos);
        CHECK(lockPos != std::string::npos);
        CHECK(clearPos != std::string::npos);
        CHECK(lockPos < clearPos);
    }

    if (g_failures == 0)
        std::printf("PASS: all version check log tests passed\n");
    else
        std::printf("FAILED: %d check(s)\n", g_failures);

    return g_failures == 0 ? 0 : 1;
}
