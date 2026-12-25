#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace geiss4pi {

// Single-producer, single-consumer lock-free ring buffer for float PCM samples.
// The producer (audio callback/thread) calls write(); the consumer (analyzer
// thread) calls read()/available(). No locks in either path.
class RingBuffer {
public:
    explicit RingBuffer(size_t capacity) : capacity_(capacity), buffer_(capacity) {}

    size_t write(const float* data, size_t count) {
        size_t w = writePos_.load(std::memory_order_relaxed);
        size_t r = readPos_.load(std::memory_order_acquire);
        size_t toWrite = std::min(count, capacity_ - (w - r));
        size_t start = w % capacity_;
        size_t head = std::min(toWrite, capacity_ - start);
        std::copy_n(data, head, buffer_.begin() + start);
        std::copy_n(data + head, toWrite - head, buffer_.begin());
        writePos_.store(w + toWrite, std::memory_order_release);
        return toWrite;
    }

    size_t read(float* out, size_t count) {
        size_t r = readPos_.load(std::memory_order_relaxed);
        size_t w = writePos_.load(std::memory_order_acquire);
        size_t avail = w - r;
        size_t toRead = std::min(count, avail);
        size_t start = r % capacity_;
        size_t head = std::min(toRead, capacity_ - start);
        std::copy_n(buffer_.begin() + start, head, out);
        std::copy_n(buffer_.begin(), toRead - head, out + head);
        readPos_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

    size_t available() const {
        size_t w = writePos_.load(std::memory_order_acquire);
        size_t r = readPos_.load(std::memory_order_acquire);
        return w - r;
    }

private:
    size_t capacity_;
    std::vector<float> buffer_;
    std::atomic<size_t> writePos_{0};
    std::atomic<size_t> readPos_{0};
};

} // namespace geiss4pi
