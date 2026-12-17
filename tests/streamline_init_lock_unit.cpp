#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

// Source assertions for the Streamline boot lock in OptiScaler/proxies/Streamline_Proxy.h
// (docs/issues/FG/FG-STREAMLINE-DOUBLE-INIT-RACE.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/streamline_init_lock_unit tests/streamline_init_lock_unit.cpp
//   /tmp/streamline_init_lock_unit
//
// Validates:
// 1. _initMutex is declared as a std::recursive_mutex.
// 2. std::lock_guard<std::recursive_mutex> ...(_initMutex) is the first statement of LoadStreamline,
//    InitWithD3D12, InitWithD3D11 and ShutdownD3D12.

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

static std::string ReadSource(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static size_t SkipTrivia(const std::string& src, size_t pos)
{
    while (pos < src.size())
    {
        if (std::isspace(static_cast<unsigned char>(src[pos])))
        {
            ++pos;
        }
        else if (pos + 1 < src.size() && src[pos] == '/' && src[pos + 1] == '/')
        {
            pos += 2;
            while (pos < src.size() && src[pos] != '\n')
                ++pos;
        }
        else if (pos + 1 < src.size() && src[pos] == '/' && src[pos + 1] == '*')
        {
            pos += 2;
            while (pos + 1 < src.size() && !(src[pos] == '*' && src[pos + 1] == '/'))
                ++pos;
            pos = pos + 1 < src.size() ? pos + 2 : src.size();
        }
        else
        {
            break;
        }
    }
    return pos;
}

// Returns the first statement after the opening brace of the function whose exact signature is given.
static std::string FirstStatementOf(const std::string& src, const std::string& signature)
{
    const size_t sig = src.find(signature);
    if (sig == std::string::npos)
        return {};

    const size_t open = src.find('{', sig + signature.size());
    if (open == std::string::npos)
        return {};

    const size_t pos = SkipTrivia(src, open + 1);
    const size_t semi = src.find(';', pos);
    if (pos >= src.size() || semi == std::string::npos)
        return {};

    return src.substr(pos, semi - pos + 1);
}

static bool IsInitLockStatement(const std::string& statement)
{
    static const std::regex pattern(
        R"(^\s*std::lock_guard\s*<\s*std::recursive_mutex\s*>\s+[A-Za-z_][A-Za-z0-9_]*\s*\(\s*_initMutex\s*\)\s*;\s*$)");
    return std::regex_match(statement, pattern);
}

static void CheckFunctionStartsWithInitLock(const std::string& proxy, const char* signature, const char* name)
{
    const std::string statement = FirstStatementOf(proxy, signature);
    Check(!statement.empty(), std::string(name) + ": function body and first statement found");
    if (!statement.empty())
    {
        Check(IsInitLockStatement(statement),
              std::string(name) + ": first statement is std::lock_guard<std::recursive_mutex> ...(_initMutex);");
        if (!IsInitLockStatement(statement))
            std::printf("      found: %s\n", statement.c_str());
    }
}

int main()
{
    const std::filesystem::path headerPath =
        std::filesystem::weakly_canonical(std::filesystem::path(__FILE__)).parent_path().parent_path() / "OptiScaler" /
        "proxies" / "Streamline_Proxy.h";
    const std::string proxy = ReadSource(headerPath);

    Check(!proxy.empty(), "read " + headerPath.string());
    if (proxy.empty())
    {
        std::printf("FAIL: streamline_init_lock_unit (%d failure(s))\n", g_failures);
        return 1;
    }

    Check(proxy.find("std::recursive_mutex _initMutex") != std::string::npos,
          "_initMutex is declared as std::recursive_mutex");

    CheckFunctionStartsWithInitLock(proxy, "static bool LoadStreamline()", "LoadStreamline");
    CheckFunctionStartsWithInitLock(proxy, "static bool InitWithD3D12(ID3D12Device* device)", "InitWithD3D12");
    CheckFunctionStartsWithInitLock(proxy, "static bool InitWithD3D11(ID3D11Device* device)", "InitWithD3D11");
    CheckFunctionStartsWithInitLock(proxy, "static void ShutdownD3D12()", "ShutdownD3D12");

    if (g_failures == 0)
    {
        std::printf("PASS: streamline_init_lock_unit (all checks passed)\n");
        return 0;
    }

    std::printf("FAIL: streamline_init_lock_unit (%d failure(s))\n", g_failures);
    return 1;
}
