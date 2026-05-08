#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <vector>

// Thread-safe bounded FIFO backed by a power-of-2 ring buffer.
// Capacity is rounded up to the next power of 2. Condition variables
// are signalled only on empty→non-empty and full→not-full transitions
// to minimise futex overhead.
template <typename T>
class ThreadSafeQueue {
 public:
  explicit ThreadSafeQueue(std::size_t capacity = 4096) {
    std::size_t cap = 1;
    while (cap < capacity) cap <<= 1;
    buf_.resize(cap);
    mask_ = cap - 1;
    capacity_ = cap;
  }

  void push(T value) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_space_.wait(lock, [&] { return closed_ || size_ < capacity_; });
    if (closed_) return;
    const bool was_empty = (size_ == 0);
    buf_[(head_ + size_) & mask_] = std::move(value);
    ++size_;
    if (was_empty) cv_data_.notify_one();
  }

  bool waitPop(T& value) {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_data_.wait(lock, [&] { return closed_ || size_ > 0; });
    if (size_ == 0) return false;
    const bool was_full = (size_ == capacity_);
    value = std::move(buf_[head_ & mask_]);
    head_ = (head_ + 1) & mask_;
    --size_;
    if (was_full) cv_space_.notify_one();
    return true;
  }

  bool tryPop(T& value) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) return false;
    const bool was_full = (size_ == capacity_);
    value = std::move(buf_[head_ & mask_]);
    head_ = (head_ + 1) & mask_;
    --size_;
    if (was_full) cv_space_.notify_one();
    return true;
  }

  void close() {
    std::lock_guard<std::mutex> lock(mutex_);
    closed_ = true;
    cv_data_.notify_all();
    cv_space_.notify_all();
  }

  bool empty() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_ == 0;
  }

 private:
  mutable std::mutex mutex_;
  std::condition_variable cv_data_;
  std::condition_variable cv_space_;
  std::vector<T> buf_;
  std::size_t head_ = 0;
  std::size_t size_ = 0;
  std::size_t mask_ = 0;
  std::size_t capacity_ = 0;
  bool closed_ = false;
};
