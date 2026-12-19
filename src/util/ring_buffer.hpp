#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace nesdr {

// Single-producer / single-consumer lock-free ring buffer.
template <typename T>
class RingBuffer {
public:
    explicit RingBuffer(size_t capacity)
        : buf_(capacity + 1), cap_(capacity + 1) {}

    size_t capacity() const { return cap_ - 1; }

    size_t size() const {
        const size_t w = write_.load(std::memory_order_acquire);
        const size_t r = read_.load(std::memory_order_acquire);
        return (w + cap_ - r) % cap_;
    }

    size_t space() const { return capacity() - size(); }

    size_t write(const T* data, size_t n) {
        const size_t w = write_.load(std::memory_order_relaxed);
        const size_t r = read_.load(std::memory_order_acquire);
        const size_t free = (r + cap_ - w - 1) % cap_;
        n = std::min(n, free);
        for (size_t i = 0; i < n; ++i) {
            buf_[(w + i) % cap_] = data[i];
        }
        write_.store((w + n) % cap_, std::memory_order_release);
        return n;
    }

    size_t read(T* data, size_t n) {
        const size_t r = read_.load(std::memory_order_relaxed);
        const size_t w = write_.load(std::memory_order_acquire);
        const size_t avail = (w + cap_ - r) % cap_;
        n = std::min(n, avail);
        for (size_t i = 0; i < n; ++i) {
            data[i] = buf_[(r + i) % cap_];
        }
        read_.store((r + n) % cap_, std::memory_order_release);
        return n;
    }

    void clear() {
        read_.store(0, std::memory_order_relaxed);
        write_.store(0, std::memory_order_relaxed);
    }

private:
    std::vector<T> buf_;
    size_t cap_;
    std::atomic<size_t> write_{0};
    std::atomic<size_t> read_{0};
};

}  // namespace nesdr
