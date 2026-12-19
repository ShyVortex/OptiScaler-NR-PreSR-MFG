#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// OptiScaler-side guard for the GetModuleHandleW -> LoadLibraryW(NVNGX_DLSSG_Path) recursion with a sideloaded
// DLSS-G proxy whose LoadLibrary hook calls GetModuleHandleW (released sdli1995 dlssg_sm86 0.4.3-bugfix2).
// See docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-PROXY-RECURSION.md.
//
// Validates:
// 1. Both GetModuleHandleA/W hooks guard the lazy LoadLibraryW with a thread_local reentrancy guard.
// 2. Normal (non-reentrant) lazy loading still loads and returns NVNGX_DLSSG_Path once.
// 3. A reentrant GetModuleHandleW during LoadLibraryW returns the pure lookup result (nullptr) without calling
//    LoadLibraryW again.

namespace fs = std::filesystem;

static std::string ReadFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static size_t Count(const std::string& text, const std::string& needle)
{
    size_t count = 0;
    for (size_t pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + needle.size()))
        ++count;
    return count;
}

int main()
{
    const auto root = fs::weakly_canonical(fs::path(__FILE__)).parent_path().parent_path();
    const std::string hooks = ReadFile(root / "OptiScaler" / "hooks" / "Kernel_Hooks.cpp");
    assert(!hooks.empty());

    // 1. Guard declaration and both lazy-load sites.
    assert(hooks.find("static thread_local bool s_nvngxDlssgLazyLoadActive = false;") != std::string::npos);
    assert(hooks.find("struct ScopedNvngxDlssgLazyLoadGuard") != std::string::npos);
    const std::string loadCall = "LoadLibraryW(State::Instance().NVNGX_DLSSG_Path.value().c_str())";
    assert(Count(hooks, loadCall) == 2);
    assert(Count(hooks, "!s_nvngxDlssgLazyLoadActive") == 2);
    assert(Count(hooks, "ScopedNvngxDlssgLazyLoadGuard lazyLoadGuard(s_nvngxDlssgLazyLoadActive);") == 2);

    // 2. Model of the lazy LoadLibraryW call including the proxy's reentrant GetModuleHandleW during the load.
    struct Model
    {
        bool pathSet = true;
        bool lazyLoadActive = false;
        int loadCalls = 0;
        void* loadedModule = reinterpret_cast<void*>(0x3000);
        bool pathLoadSucceeds = true;

        void* GetModuleHandleW(void* original, bool proxyReenters)
        {
            if (original != nullptr)
                return original;
            if (pathSet && !lazyLoadActive)
            {
                lazyLoadActive = true;
                ++loadCalls;
                if (proxyReenters)
                {
                    // The proxy's LoadLibrary hook calls GetModuleHandleW again on the same thread.
                    void* nested = GetModuleHandleW(nullptr, false);
                    assert(nested == nullptr);
                    assert(loadCalls == 1);
                }
                lazyLoadActive = false;
                return pathLoadSucceeds ? loadedModule : nullptr;
            }
            return nullptr;
        }
    };

    Model reentrant;
    assert(reentrant.GetModuleHandleW(nullptr, true) == reentrant.loadedModule);
    assert(reentrant.loadCalls == 1);

    Model plain;
    assert(plain.GetModuleHandleW(nullptr, false) == plain.loadedModule);
    assert(plain.loadCalls == 1);
    // A later lookup finds the loaded module through the original lookup and does not load again.
    assert(plain.GetModuleHandleW(plain.loadedModule, false) == plain.loadedModule);
    assert(plain.loadCalls == 1);

    Model failing;
    failing.pathLoadSucceeds = false;
    assert(failing.GetModuleHandleW(nullptr, true) == nullptr);
    assert(failing.loadCalls == 1);

    std::puts("kernel_hooks_lazy_load_unit: all checks passed");
    return 0;
}
