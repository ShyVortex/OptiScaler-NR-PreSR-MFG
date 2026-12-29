#pragma once

#include <atomic>
#include <charconv>
#include <string>
#include <string_view>
#include <system_error>

// How many generated frames the game's own sl.dlss_g accepts, read from its startup log line:
//   Multi-frame supported, max generated frames 3 (SL Plugin supports 3, NGX feature supports 5)
//
// In External FG mode the game keeps its own Streamline, so an older sl.dlss_g caps the multiplier below what the
// RTX 20/30 unlocker offers (The Last of Us Part II ships 2.7.2: 4X at most). OptiScaler only names the limit in the
// menu; it never replaces or patches the game's plugin there (FG-AMPERE-INTERNAL-AUTO-CONFIG.md, section 10).
namespace GameDlssgFrameLimit
{
struct Limit
{
    int plugin = 0; // generated frames the game's plugin supports
    int ngx = 0;    // generated frames the DLSS-G runtime (the unlocker) supports
};

// Reads the number right after `label`; 0 when the label or the number is missing
inline int NumberAfter(std::string_view text, std::string_view label)
{
    const size_t at = text.find(label);
    if (at == std::string_view::npos)
        return 0;

    const std::string_view digits = text.substr(at + label.size());
    int value = 0;
    const auto result = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    return result.ec == std::errc() ? value : 0;
}

// Fills `out` from Streamline's line. Any other message, or a wording that states no numbers, gives false.
inline bool Parse(const char* message, Limit& out)
{
    if (message == nullptr)
        return false;

    const std::string_view text { message };
    const Limit found { NumberAfter(text, "(SL Plugin supports "), NumberAfter(text, "NGX feature supports ") };

    if (found.plugin < 1 || found.ngx < 1)
        return false;

    out = found;
    return true;
}

// Only when the game's plugin is what holds the multiplier back
constexpr bool GameHoldsBack(bool externalMode, bool unlockerActive, const Limit& limit)
{
    return externalMode && unlockerActive && limit.plugin > 0 && limit.plugin < limit.ngx;
}

inline std::string NoteText(const Limit& limit)
{
    return "This game's own DLSS-G plugin stops at " + std::to_string(limit.plugin + 1) + "X. The unlocker allows " +
           std::to_string(limit.ngx + 1) + "X; Internal mode uses OptiScaler's plugin instead of the game's.";
}

// Written by the game's Streamline log callback, read by the menu
inline std::atomic<int> g_plugin { 0 };
inline std::atomic<int> g_ngx { 0 };

inline void NoteMessage(const char* message)
{
    Limit limit;
    if (!Parse(message, limit))
        return;

    g_plugin.store(limit.plugin, std::memory_order_relaxed);
    g_ngx.store(limit.ngx, std::memory_order_relaxed);
}

inline Limit Current() { return { g_plugin.load(std::memory_order_relaxed), g_ngx.load(std::memory_order_relaxed) }; }
} // namespace GameDlssgFrameLimit
