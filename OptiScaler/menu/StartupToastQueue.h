#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

// Toasts raised before the overlay exists (DllMain, config load). ImGuiNotify starts a toast's dismiss clock when the
// toast is constructed, and the overlay's first frame can come long after DllMain (48 s in Lost Soul Aside), so a
// toast queued there with ImGui::InsertNotification expired unseen. Push an action that builds and inserts the toast
// instead; the overlay runs the pending actions in its startup-notification step, before it decides whether to start
// an ImGui frame, so each toast is constructed (and its clock starts) when it can be seen. Never flush after that
// decision: a toast inserted later is drawn outside an ImGui frame. FG-NVNGXFG-OUTPUT-IGNORED-WARNING.md.
namespace StartupToasts
{
class Queue
{
  public:
    void Push(std::function<void()> show)
    {
        if (!show)
            return;

        std::scoped_lock lock(_mutex);
        _pending.push_back(std::move(show));
        _hasPending.store(true, std::memory_order_release);
    }

    // Runs every pending action once, in push order, outside the lock. Returns how many ran.
    size_t Flush()
    {
        if (!_hasPending.load(std::memory_order_acquire))
            return 0;

        std::vector<std::function<void()>> ready;
        {
            std::scoped_lock lock(_mutex);
            ready.swap(_pending);
            _hasPending.store(false, std::memory_order_release);
        }

        for (auto& show : ready)
            show();

        return ready.size();
    }

    size_t PendingCount() const
    {
        std::scoped_lock lock(_mutex);
        return _pending.size();
    }

  private:
    mutable std::mutex _mutex;
    std::vector<std::function<void()>> _pending;
    std::atomic<bool> _hasPending { false };
};

inline Queue& Instance()
{
    static Queue queue;
    return queue;
}
} // namespace StartupToasts
