#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>

// How the upscaler's output relates to the picture the game presents. A game set below the screen's resolution keeps
// a full-size swapchain and stretches the smaller upscaled image into it.
namespace DlssNr::FinishedSize
{
struct Extent
{
    uint32_t width = 0, height = 0;
};

enum class Match
{
    Same,
    Scaled,    // same shape, another size: evenly stretched over the whole picture
    Different, // another shape (letterboxed or cropped), or an unknown size
};

inline Match Classify(Extent output, Extent picture)
{
    if (!output.width || !output.height || !picture.width || !picture.height)
        return Match::Different;
    if (output.width == picture.width && output.height == picture.height)
        return Match::Same;
    // Sizes are whole pixels, so equal shapes can differ by one pixel (1366x768 against 1920x1080).
    const auto cross = std::abs((int64_t) output.width * picture.height - (int64_t) picture.width * output.height);
    return cross <= (int64_t) std::max(picture.width, picture.height) ? Match::Scaled : Match::Different;
}

inline std::string SkippedMessage(Extent output, Extent picture)
{
    const auto text = [](Extent size) { return std::to_string(size.width) + "x" + std::to_string(size.height); };
    return "NR is not applied: the upscaler outputs " + text(output) + " but the finished picture is " + text(picture) +
           ". Match the game's resolution to the screen, or turn off \"Apply NR to the finished picture\".";
}

// Counts presents in a row whose only captures have another size. A single one means little: a second window may
// present between two edited pictures, or a small view may be upscaled on its own.
class MismatchStreak
{
  public:
    static constexpr unsigned kPresents = 8;

    // True once the mismatch has lasted.
    bool Mismatch()
    {
        count = std::min(count + 1, kPresents);
        return count == kPresents;
    }
    void Same() { count = 0; }

  private:
    unsigned count = 0;
};

// Which captures may edit this picture. Equal sizes always may. A stretched one only when the mismatch has lasted, on
// the main window, and when NR runs on the picture itself: a saved pre-SR edit is read pixel by pixel.
inline bool Usable(Match match, bool lasting, bool mainWindow, bool savedEdit)
{
    return match == Match::Same || (match == Match::Scaled && lasting && mainWindow && !savedEdit);
}
} // namespace DlssNr::FinishedSize
