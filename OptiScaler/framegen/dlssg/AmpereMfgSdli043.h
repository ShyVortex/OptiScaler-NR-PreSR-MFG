#pragma once

// sdli1995 dlssg_for_sm86 0.4.3 INI keys (FG-AMPERE-MFG-SDLI1995-043-UPDATE.md):
//   [DLSSG] Mode               Quality (default, bit-exact) / Performance (INT8 2:4 sparse FG kernels)
//   [SuperResolution] Mode     Off / Auto-INT8 / Auto-PERF / M-INT8 / L-INT8 / M-PERF / L-PERF / M-FP16 / L-FP16
//   [RayReconstruction] Mode   Off / Mixed / Performance
//   [Debug] DebugHud, ToggleOfficialKey
// The mod refuses a value it does not know and turns the whole feature off, so only canonical spellings are written.
// With SR on and dlssg_sm86\sr\ missing it refuses the game's nvngx_dlss.dll load (no DLSS at all), so SR / RR are
// written only when their files are there.

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace AmpereMfgSdli043
{
struct Options
{
    std::string FgKernelMode = "Quality";
    std::string SrMode = "Off";
    std::string RrMode = "Off";
    bool DebugHud = false;
    std::string ToggleOfficialKey; // empty: not written
};

inline std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Returns the canonical spelling from `values` matching `text` case-insensitively, or `fallback`.
template <size_t N>
inline std::string Canonical(const std::string& text, const char* const (&values)[N], const char* fallback)
{
    const std::string lower = Lower(text);
    for (const char* value : values)
    {
        if (Lower(value) == lower)
            return value;
    }
    return fallback;
}

inline constexpr const char* FgKernelModes[] = { "Quality", "Performance" };
inline constexpr const char* SrModes[] = { "Off",    "Auto-INT8", "Auto-PERF", "M-INT8", "L-INT8",
                                           "M-PERF", "L-PERF",    "M-FP16",    "L-FP16" };
inline constexpr const char* RrModes[] = { "Off", "Mixed", "Performance" };

inline std::string NormalizeFgKernelMode(const std::string& text) { return Canonical(text, FgKernelModes, "Quality"); }
inline std::string NormalizeSrMode(const std::string& text) { return Canonical(text, SrModes, "Off"); }
inline std::string NormalizeRrMode(const std::string& text) { return Canonical(text, RrModes, "Off"); }

// The mod accepts F1..F24, Insert, Delete, Home, End, PageUp, PageDown, Pause, ScrollLock, one letter or digit, or a
// virtual-key code (decimal or 0x hex). Returns the canonical spelling, or empty when the text is none of these.
inline std::string NormalizeToggleKey(const std::string& text)
{
    if (text.empty())
        return {};

    static constexpr const char* named[] = { "Insert", "Delete",   "Home",  "End",
                                             "PageUp", "PageDown", "Pause", "ScrollLock" };
    const std::string lower = Lower(text);
    for (const char* name : named)
    {
        if (Lower(name) == lower)
            return name;
    }

    if (lower.size() >= 2 && lower.size() <= 3 && lower[0] == 'f' &&
        std::all_of(lower.begin() + 1, lower.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
    {
        const int n = std::atoi(lower.c_str() + 1);
        if (n >= 1 && n <= 24 && lower[1] != '0')
            return "F" + std::to_string(n);
        return {};
    }

    if (text.size() == 1 && std::isalnum(static_cast<unsigned char>(text[0])))
        return std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(text[0]))));

    const bool hex = lower.size() > 2 && lower[0] == '0' && lower[1] == 'x';
    const std::string digits = hex ? lower.substr(2) : lower;
    if (digits.empty() || digits.size() > 4)
        return {};
    for (unsigned char c : digits)
    {
        if (hex ? !std::isxdigit(c) : !std::isdigit(c))
            return {};
    }
    const long vk = std::strtol(digits.c_str(), nullptr, hex ? 16 : 10);
    if (vk < 1 || vk > 254)
        return {};
    return std::to_string(vk);
}

// Keys the menu offers for ToggleOfficialKey (a key set in the INI by hand may be any NormalizeToggleKey accepts).
struct ToggleKeyChoice
{
    const char* Name;
    int Vk;
};

inline constexpr ToggleKeyChoice ToggleKeyChoices[] = {
    { "F1", 0x70 },  { "F2", 0x71 },     { "F3", 0x72 },       { "F4", 0x73 },     { "F5", 0x74 },
    { "F6", 0x75 },  { "F7", 0x76 },     { "F8", 0x77 },       { "F9", 0x78 },     { "F10", 0x79 },
    { "F11", 0x7A }, { "F12", 0x7B },    { "Insert", 0x2D },   { "Delete", 0x2E }, { "Home", 0x24 },
    { "End", 0x23 }, { "PageUp", 0x21 }, { "PageDown", 0x22 }, { "Pause", 0x13 },  { "ScrollLock", 0x91 },
};

// The virtual-key code the mod reads for `key`, or 0 when it is not a key the mod accepts.
inline int ToggleKeyVk(const std::string& key)
{
    const std::string canonical = NormalizeToggleKey(key);
    if (canonical.empty())
        return 0;
    for (const auto& choice : ToggleKeyChoices)
    {
        if (canonical == choice.Name)
            return choice.Vk;
    }
    if (canonical[0] == 'F' && canonical.size() > 1)
        return 0x70 + std::atoi(canonical.c_str() + 1) - 1; // F13..F24
    if (canonical.size() == 1)
        return canonical[0];             // one letter or digit: its virtual key is its upper-case ASCII code
    return std::atoi(canonical.c_str()); // a virtual-key code, already decimal
}

// True when `key` is one of OptiScaler's own hotkeys (menu, FPS overlay, FG, NR toggle); unbound entries are < 1.
template <size_t N> inline bool ToggleKeyTaken(const std::string& key, const int (&optiScalerKeys)[N])
{
    const int vk = ToggleKeyVk(key);
    if (vk == 0)
        return false;
    for (int taken : optiScalerKeys)
    {
        if (taken > 0 && taken == vk)
            return true;
    }
    return false;
}

struct RouteFiles
{
    bool Sr = false;
    bool Rr = false;
};

// modDir is the folder of the loaded proxy (OptiScaler\dlssg_sm86\); the mod resolves dlssg_sm86\sr|rr\ from there.
inline RouteFiles FindRouteFiles(const std::filesystem::path& modDir)
{
    std::error_code ec;
    const auto present = [&](const wchar_t* sub, const wchar_t* snippet, const wchar_t* pack)
    {
        const auto dir = modDir / L"dlssg_sm86" / sub;
        return std::filesystem::is_regular_file(dir / snippet, ec) && std::filesystem::is_regular_file(dir / pack, ec);
    };
    return { present(L"sr", L"nvngx_dlss.dll", L"sr_kernels.dll"),
             present(L"rr", L"nvngx_dlssd.dll", L"rr_kernels.dll") };
}

// The SR / RR modes actually written: a mode whose files are missing becomes Off.
inline Options Effective(Options options, const RouteFiles& files)
{
    options.FgKernelMode = NormalizeFgKernelMode(options.FgKernelMode);
    options.SrMode = files.Sr ? NormalizeSrMode(options.SrMode) : "Off";
    options.RrMode = files.Rr ? NormalizeRrMode(options.RrMode) : "Off";
    options.ToggleOfficialKey = NormalizeToggleKey(options.ToggleOfficialKey);
    return options;
}

// Adds the 0.4.3 keys to an INI made by FormatIniContent030. [DLSSG] Mode goes into the existing [DLSSG] section (a
// second [DLSSG] header is never written); the other sections are appended. Off / default values are still written
// for SR / RR so the file states what runs.
inline std::string AppendSections(const std::string& ini, const Options& options)
{
    std::string out = ini;
    const std::string header = "[DLSSG]\n";
    const std::string mode = "Mode=" + NormalizeFgKernelMode(options.FgKernelMode) + "\n";
    if (const auto pos = out.find(header); pos != std::string::npos)
        out.insert(pos + header.size(), mode);
    else
        out += "\n" + header + mode;

    if (!out.empty() && out.back() != '\n')
        out += "\n";
    out += "\n[SuperResolution]\nMode=" + NormalizeSrMode(options.SrMode) + "\n";
    out += "\n[RayReconstruction]\nMode=" + NormalizeRrMode(options.RrMode) + "\n";

    const std::string key = NormalizeToggleKey(options.ToggleOfficialKey);
    if (options.DebugHud || !key.empty())
    {
        out += "\n[Debug]\n";
        if (options.DebugHud)
            out += "DebugHud=1\n";
        if (!key.empty())
            out += "ToggleOfficialKey=" + key + "\n";
    }
    return out;
}
} // namespace AmpereMfgSdli043
