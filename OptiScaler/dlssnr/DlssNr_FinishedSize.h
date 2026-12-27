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

// Reports only a lasting mismatch: a second window of another size may present between two edited pictures.
class SkipNotice
{
  public:
    static constexpr unsigned kPresents = 8;

    bool Skipped()
    {
        count = std::min(count + 1, kPresents);
        return count == kPresents;
    }
    void Applied() { count = 0; }

  private:
    unsigned count = 0;
};
} // namespace DlssNr::FinishedSize
