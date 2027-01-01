#include "graphics/vulkan/TextureStreamer.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <limits>

namespace Qorvexa {

TextureStreamer::TextureStreamer(std::size_t decoded_budget_bytes)
    : budget_bytes_(std::max<std::size_t>(decoded_budget_bytes, 1024u * 1024u)) {}

TextureStreamer::~TextureStreamer() {
    Stop();
}

bool TextureStreamer::Start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_) return true;
    stopping_ = false;
    try {
        worker_ = std::thread(&TextureStreamer::Worker, this);
    } catch (...) {
        return false;
    }
    running_ = true;
    return true;
}

void TextureStreamer::Request(std::string path) {
    if (path.empty()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_ || stopping_) return;
        if (std::find(requests_.begin(), requests_.end(), path) != requests_.end())
            return;
        requests_.push_back(std::move(path));
    }
    wake_.notify_one();
}

bool TextureStreamer::TryPop(StreamedTexture& texture) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (completed_.empty()) return false;
    queued_bytes_ -= completed_.front().rgba.size();
    texture = std::move(completed_.front());
    completed_.pop_front();
    return true;
}

void TextureStreamer::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) return;
        stopping_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    requests_.clear();
    completed_.clear();
    queued_bytes_ = 0;
    running_ = false;
}

bool TextureStreamer::DecodePpm(const std::string& path, StreamedTexture& output) const {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    std::vector<std::uint8_t> bytes;
    for(char value;file.get(value);)
        bytes.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(value)));
    std::size_t cursor = 0;

    auto token = [&]() -> std::string {
        while (cursor < bytes.size()) {
            if (std::isspace(bytes[cursor])) {
                ++cursor;
                continue;
            }
            if (bytes[cursor] == '#') {
                while (cursor < bytes.size() && bytes[cursor] != '\n') ++cursor;
                continue;
            }
            break;
        }
        const std::size_t begin = cursor;
        while (cursor < bytes.size() && !std::isspace(bytes[cursor]) &&
               bytes[cursor] != '#') ++cursor;
        return std::string(bytes.begin() + static_cast<std::ptrdiff_t>(begin),
                           bytes.begin() + static_cast<std::ptrdiff_t>(cursor));
    };

    if (token() != "P6") return false;
    const std::string width_text = token();
    const std::string height_text = token();
    const std::string maximum_text = token();
    if (width_text.empty() || height_text.empty() || maximum_text != "255")
        return false;

    std::uint32_t width = 0, height = 0;
    try {
        const unsigned long w = std::stoul(width_text);
        const unsigned long h = std::stoul(height_text);
        if (w == 0 || h == 0 || w > 16384 || h > 16384) return false;
        width = static_cast<std::uint32_t>(w);
        height = static_cast<std::uint32_t>(h);
    } catch (...) {
        return false;
    }

    if (cursor >= bytes.size() || !std::isspace(bytes[cursor])) return false;
    ++cursor;
    const std::uint64_t pixel_count =
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    if (pixel_count > (std::numeric_limits<std::size_t>::max() / 4u) ||
        pixel_count * 3u > bytes.size() - cursor) return false;

    output.path = path;
    output.width = width;
    output.height = height;
    output.rgba.resize(static_cast<std::size_t>(pixel_count * 4u));
    for (std::size_t i = 0; i < static_cast<std::size_t>(pixel_count); ++i) {
        output.rgba[i * 4u + 0u] = bytes[cursor + i * 3u + 0u];
        output.rgba[i * 4u + 1u] = bytes[cursor + i * 3u + 1u];
        output.rgba[i * 4u + 2u] = bytes[cursor + i * 3u + 2u];
        output.rgba[i * 4u + 3u] = 255u;
    }
    return true;
}

void TextureStreamer::Worker() {
    for (;;) {
        std::string path;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !requests_.empty(); });
            if (stopping_ && requests_.empty()) return;
            path = std::move(requests_.front());
            requests_.pop_front();
        }

        StreamedTexture decoded;
        if (!DecodePpm(path, decoded) || decoded.rgba.size() > budget_bytes_)
            continue;

        std::lock_guard<std::mutex> lock(mutex_);
        while (!completed_.empty() &&
               queued_bytes_ + decoded.rgba.size() > budget_bytes_) {
            queued_bytes_ -= completed_.front().rgba.size();
            completed_.pop_front();
        }
        if (queued_bytes_ + decoded.rgba.size() <= budget_bytes_) {
            queued_bytes_ += decoded.rgba.size();
            completed_.push_back(std::move(decoded));
        }
    }
}

} // namespace Qorvexa
