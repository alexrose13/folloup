#ifndef EPUB_ENGINE_BUFFER_H_
#define EPUB_ENGINE_BUFFER_H_

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace epub_engine {

// Heap block whose allocation can fail without aborting: the firmware is built without C++
// exceptions, so a std::vector that runs out of memory would restart the device.
class Buffer {
public:
    Buffer() = default;
    ~Buffer() { std::free(data_); }
    Buffer(Buffer&& other) noexcept { *this = std::move(other); }
    Buffer& operator=(Buffer&& other) noexcept
    {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        return *this;
    }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;

    // Contents are undefined afterwards.
    bool Allocate(size_t size)
    {
        Free();
        data_ = static_cast<uint8_t*>(std::malloc(size > 0 ? size : 1));
        size_ = data_ != nullptr ? size : 0;
        return data_ != nullptr;
    }
    // Gives back the unused tail.
    void Shrink(size_t size)
    {
        if (size >= size_) {
            return;
        }
        void* smaller = std::realloc(data_, size > 0 ? size : 1);
        if (smaller != nullptr) {
            data_ = static_cast<uint8_t*>(smaller);
        }
        size_ = size;
    }
    void Free()
    {
        std::free(data_);
        data_ = nullptr;
        size_ = 0;
    }

    uint8_t* data() { return data_; }
    const uint8_t* data() const { return data_; }
    size_t size() const { return size_; }
    std::string_view view() const { return {reinterpret_cast<const char*>(data_), size_}; }

private:
    uint8_t* data_ = nullptr;
    size_t size_ = 0;
};

}  // namespace epub_engine

#endif  // EPUB_ENGINE_BUFFER_H_
