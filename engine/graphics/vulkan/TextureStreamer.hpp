#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Qorvexa {

struct StreamedTexture {
    std::string path;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;
};

// Bounded asynchronous CPU-side image staging. PPM P6 is intentionally used
// as a dependency-free first format; the render thread can consume decoded
// RGBA images through TryPop for Vulkan image creation/upload.
class TextureStreamer final {
public:
    explicit TextureStreamer(std::size_t decoded_budget_bytes = 32u * 1024u * 1024u);
    ~TextureStreamer();

    TextureStreamer(const TextureStreamer&) = delete;
    TextureStreamer& operator=(const TextureStreamer&) = delete;

    bool Start();
    void Request(std::string path);
    bool TryPop(StreamedTexture& texture);
    void Stop();

private:
    void Worker();
    bool DecodePpm(const std::string& path, StreamedTexture& output) const;

    const std::size_t budget_bytes_;
    std::size_t queued_bytes_ = 0;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::string> requests_;
    std::deque<StreamedTexture> completed_;
    std::thread worker_;
    bool running_ = false;
    bool stopping_ = false;
};

} // namespace Qorvexa
