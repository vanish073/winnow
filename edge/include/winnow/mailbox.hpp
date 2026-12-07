#pragma once
// One-slot "latest frame wins" mailbox between the decoder and the detector (PLAN D9).
// The producer never blocks and never queues: a new item replaces an unconsumed one, and the
// replaced item is counted as dropped. The consumer blocks until an item arrives or the box closes.
// put_wait() is the back-pressure variant for as-fast-as-possible replay: it waits for the slot to
// empty, so nothing is dropped and the run measures throughput.

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

namespace winnow {

template <typename T>
class LatestMailbox {
 public:
  // Returns true when an unconsumed item was replaced (a drop).
  bool put(T item) {
    bool dropped = false;
    {
      std::lock_guard lock(m_);
      dropped = slot_.has_value();
      slot_ = std::move(item);
      ++put_;
      if (dropped) ++dropped_;
    }
    cv_.notify_one();
    return dropped;
  }

  // Waits until the slot is empty (or the box is closed), then puts. Never drops.
  void put_wait(T item) {
    {
      std::unique_lock lock(m_);
      emptied_.wait(lock, [&] { return !slot_.has_value() || closed_; });
      if (closed_) return;
      slot_ = std::move(item);
      ++put_;
    }
    cv_.notify_one();
  }

  // Waits for an item; nullopt once the box is closed and empty.
  std::optional<T> take() {
    std::unique_lock lock(m_);
    cv_.wait(lock, [&] { return slot_.has_value() || closed_; });
    if (!slot_) return std::nullopt;
    std::optional<T> out = std::move(slot_);
    slot_.reset();
    ++taken_;
    lock.unlock();
    emptied_.notify_one();
    return out;
  }

  // No more puts. A pending item can still be taken.
  void close() {
    {
      std::lock_guard lock(m_);
      closed_ = true;
    }
    cv_.notify_all();
    emptied_.notify_all();
  }

  struct Counts {
    uint64_t put = 0, taken = 0, dropped = 0;
  };
  Counts counts() const {
    std::lock_guard lock(m_);
    return {put_, taken_, dropped_};
  }

 private:
  mutable std::mutex m_;
  std::condition_variable cv_, emptied_;
  std::optional<T> slot_;
  bool closed_ = false;
  uint64_t put_ = 0, taken_ = 0, dropped_ = 0;
};

}  // namespace winnow

namespace winnow {

// Bounded FIFO that never blocks the producer: when full, the oldest item is discarded and counted.
// Used between the packet reader and the analysis thread, so recording never waits for decoding.
template <typename T>
class DropOldestQueue {
 public:
  explicit DropOldestQueue(size_t capacity) : capacity_(capacity == 0 ? 1 : capacity) {}

  // Returns true when an older item was discarded to make room.
  bool push(T item) {
    bool dropped = false;
    {
      std::lock_guard lock(m_);
      if (q_.size() >= capacity_) {
        q_.pop_front();
        dropped = true;
        ++dropped_;
      }
      q_.push_back(std::move(item));
    }
    cv_.notify_one();
    return dropped;
  }

  // Back-pressure variant for as-fast-as-possible replay: waits for room, never discards.
  void push_wait(T item) {
    {
      std::unique_lock lock(m_);
      space_.wait(lock, [&] { return q_.size() < capacity_ || closed_; });
      if (closed_) return;
      q_.push_back(std::move(item));
    }
    cv_.notify_one();
  }

  // Waits for the oldest item; nullopt once closed and empty.
  std::optional<T> pop() {
    std::unique_lock lock(m_);
    cv_.wait(lock, [&] { return !q_.empty() || closed_; });
    if (q_.empty()) return std::nullopt;
    std::optional<T> out = std::move(q_.front());
    q_.pop_front();
    lock.unlock();
    space_.notify_one();
    return out;
  }

  void close() {
    {
      std::lock_guard lock(m_);
      closed_ = true;
    }
    cv_.notify_all();
    space_.notify_all();
  }

  uint64_t dropped() const {
    std::lock_guard lock(m_);
    return dropped_;
  }

 private:
  mutable std::mutex m_;
  std::condition_variable cv_, space_;
  std::deque<T> q_;
  size_t capacity_;
  bool closed_ = false;
  uint64_t dropped_ = 0;
};

// Unbounded FIFO for work that must never be lost but may wait (clips to write and blur). The
// producer never blocks; the deepest backlog is recorded.
template <typename T>
class WorkQueue {
 public:
  void push(T item) {
    {
      std::lock_guard lock(m_);
      q_.push_back(std::move(item));
      max_depth_ = std::max(max_depth_, q_.size());
    }
    cv_.notify_one();
  }

  // Waits for the oldest item; nullopt once closed and empty.
  std::optional<T> pop() {
    std::unique_lock lock(m_);
    cv_.wait(lock, [&] { return !q_.empty() || closed_; });
    if (q_.empty()) return std::nullopt;
    std::optional<T> out = std::move(q_.front());
    q_.pop_front();
    return out;
  }

  void close() {
    {
      std::lock_guard lock(m_);
      closed_ = true;
    }
    cv_.notify_all();
  }

  size_t max_depth() const {
    std::lock_guard lock(m_);
    return max_depth_;
  }

 private:
  mutable std::mutex m_;
  std::condition_variable cv_;
  std::deque<T> q_;
  bool closed_ = false;
  size_t max_depth_ = 0;
};

}  // namespace winnow
