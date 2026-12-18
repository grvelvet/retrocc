#pragma once
#include <cstddef>
#include <deque>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

#include "retrocc/types.hpp"

namespace retrocc {

// Thread-safe event queue connecting background/hook sensors to the render thread.
class EventBus {
public:
    static constexpr std::size_t kMaxQueueSize = 4096;

    void push(Event ev) {
        std::scoped_lock lock(mtx_);
        if (queue_.size() >= kMaxQueueSize) {
            queue_.pop_front();
        }
        queue_.push_back(std::move(ev));
    }

    std::vector<Event> drain() {
        std::vector<Event> out;
        std::scoped_lock lock(mtx_);
        if (!queue_.empty()) {
            out.reserve(queue_.size());
            out.assign(std::make_move_iterator(queue_.begin()), std::make_move_iterator(queue_.end()));
            queue_.clear();
        }
        return out;
    }

private:
    std::mutex mtx_;
    std::deque<Event> queue_;
};

} // namespace retrocc
