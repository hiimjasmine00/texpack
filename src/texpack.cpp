#include <asp/fs/fs.hpp>
#include <fmt/format.h>
#include <pugixml.hpp>
#include <rectpack2D/finders_interface.h>
#include <spng.h>
#include <texpack.hpp>

using namespace texpack;
using namespace geode;
using namespace rectpack2D;

std::string Point::string() const {
    return fmt::format("{{{},{}}}", x, y);
}

std::string Size::string() const {
    return fmt::format("{{{},{}}}", width, height);
}

std::string Rect::string() const {
    return fmt::format("{{{{{},{}}},{{{},{}}}}}", origin.x, origin.y, size.width, size.height);
}

Image::Image() = default;
Image::Image(std::span<const uint8_t> data, uint32_t width, uint32_t height) : data(data.begin(), data.end()), width(width), height(height) {}
Image::Image(std::vector<uint8_t>&& data, uint32_t width, uint32_t height) : data(std::move(data)), width(width), height(height) {}

Image::Image(const Image&) = default;
Image::Image(Image&&) = default;
Image& Image::operator=(const Image&) = default;
Image& Image::operator=(Image&&) = default;

Packer::Packer(int capacity) : m_frames(), m_image(), m_capacity(capacity) {}

Packer::Packer(const Packer&) = default;
Packer::Packer(Packer&&) = default;
Packer& Packer::operator=(const Packer&) = default;
Packer& Packer::operator=(Packer&&) = default;

void Packer::frame(std::string name, std::span<const uint8_t> data, uint32_t width, uint32_t height) {
    auto it = std::ranges::find_if(m_frames, [&name](const Frame& frame) { return frame.name == name; });
    if (it != m_frames.end()) m_frames.erase(it, m_frames.end());

    Frame frame;

    frame.name = std::move(name);
    frame.size.width = width;
    frame.size.height = height;

    if (width == 0 || height == 0) {
        frame.offset.x = 0;
        frame.offset.y = 0;
        frame.rect.size.width = 0;
        frame.rect.size.height = 0;
        frame.rotated = false;
        m_frames.push_back(std::move(frame));
        return;
    }

    auto left = -1;
    for (int x = 0; x < width; x++) {
        for (int y = 0; y < height; y++) {
            if (data[(y * width + x) * 4 + 3] != 0) {
                left = x;
                break;
            }
        }
        if (left != -1) break;
    }
    left = std::max(left, 0);

    auto right = 0;
    for (int x = width - 1; x >= 0; x--) {
        for (int y = 0; y < height; y++) {
            if (data[(y * width + x) * 4 + 3] != 0) {
                right = x + 1;
                break;
            }
        }
        if (right != 0) break;
    }
    right = std::min<int>(right, width);

    if (left >= right) right = left + 1;

    auto top = -1;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (data[(y * width + x) * 4 + 3] != 0) {
                top = y;
                break;
            }
        }
        if (top != -1) break;
    }
    top = std::max(top, 0);

    auto bottom = 0;
    for (int y = height - 1; y >= 0; y--) {
        for (int x = 0; x < width; x++) {
            if (data[(y * width + x) * 4 + 3] != 0) {
                bottom = y + 1;
                break;
            }
        }
        if (bottom != 0) break;
    }
    bottom = std::min<int>(bottom, height);

    if (top >= bottom) bottom = top + 1;

    auto w = right - left;
    auto h = bottom - top;
    frame.offset.x = left - (width - w) / 2 - (width % 2 != w % 2);
    frame.offset.y = (height - h) / 2 + (height % 2 != h % 2) - top;
    frame.data.resize(w * h * 4);

    for (int x = 0; x < w * 4; x++) {
        for (int y = 0; y < h; y++) {
            frame.data[y * w * 4 + x] = data[(y + top) * width * 4 + left * 4 + x];
        }
    }

    frame.rect.size.width = w;
    frame.rect.size.height = h;
    frame.rotated = false;

    m_frames.push_back(std::move(frame));
}

Result<> Packer::frame(std::string name, std::istream& stream, bool premultiplyAlpha) {
    GEODE_UNWRAP_INTO(auto image, fromPNG(stream, premultiplyAlpha));
    frame(std::move(name), image);
    return Ok();
}

Result<> Packer::frame(std::string name, std::span<const uint8_t> data, bool premultiplyAlpha) {
    GEODE_UNWRAP_INTO(auto image, fromPNG(data, premultiplyAlpha));
    frame(std::move(name), image);
    return Ok();
}

Result<> Packer::frame(std::string name, asp::fs::PathView path, bool premultiplyAlpha) {
    GEODE_UNWRAP_INTO(auto image, fromPNG(path, premultiplyAlpha));
    frame(std::move(name), image);
    return Ok();
}

Result<Frame&> Packer::frame(std::string_view name) {
    auto it = std::ranges::find_if(m_frames, [name](const Frame& frame) { return frame.name == name; });
    if (it == m_frames.end()) return Err("Frame not found");

    return Ok(*it);
}

Result<const Frame&> Packer::frame(std::string_view name) const {
    auto it = std::ranges::find_if(m_frames, [name](const Frame& frame) { return frame.name == name; });
    if (it == m_frames.end()) return Err("Frame not found");

    return Ok(*it);
}

Result<> Packer::pack(int padding) {
    if (m_frames.empty()) return Ok();

    std::ranges::sort(m_frames, [](const Frame& a, const Frame& b) {
        return a.name < b.name;
    });

    std::vector<rect_xywhf> rects;
    rects.reserve(m_frames.size());
    auto doublePadding = padding * 2;
    for (auto& frame : m_frames) {
        rects.emplace_back(0, 0, frame.rect.size.width + doublePadding, frame.rect.size.height + doublePadding, false);
    }

    auto index = 0;
    auto success = true;
    auto result = find_best_packing<empty_spaces<true>>(rects, make_finder_input(
        m_capacity, 1,
        [&index](auto&) {
            index++;
            return callback_result::CONTINUE_PACKING;
        },
        [&success](auto&) {
            success = false;
            return callback_result::ABORT_PACKING;
        },
        flipping_option::ENABLED
    ));

    if (!success) return Err(fmt::format("Packing failed on {}", m_frames[index].name));
    else if (result.w <= 0 || result.h <= 0) return Err("Packing failed");

    for (int i = 0; i < rects.size(); i++) {
        auto& frame = m_frames[i];
        auto& rect = rects[i];
        frame.rect.origin.x = rect.x + padding;
        frame.rect.origin.y = rect.y + padding;
        frame.rotated = rect.flipped;

        if (frame.rotated) {
            std::vector<uint8_t> original(frame.data.size());
            frame.data.swap(original);
            auto [w, h] = frame.rect.size;
            for (int x = 0; x < w * 4; x++) {
                for (int y = h - 1; y >= 0; y--) {
                    frame.data[(x / 4 * h + h - 1 - y) * 4 + x % 4] = original[y * w * 4 + x];
                }
            }
        }
    }

    auto& data = m_image.data;
    data.clear();
    data.resize(result.w * result.h * 4);
    for (auto& frame : m_frames) {
        auto [l, t] = frame.rect.origin;
        auto w = frame.rotated ? frame.rect.size.height : frame.rect.size.width;
        auto h = frame.rotated ? frame.rect.size.width : frame.rect.size.height;
        auto& frameData = frame.data;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w * 4; x++) {
                data[(t + y) * result.w * 4 + l * 4 + x] = frameData[y * w * 4 + x];
            }
        }
    }

    m_image.width = result.w;
    m_image.height = result.h;

    return Ok();
}

void Packer::plist(std::ostream& stream, std::string_view name, std::string_view indent) const {
    auto plistData = plist(name, indent);
    stream.write(plistData.data(), plistData.size());
}

struct xml_string_writer : pugi::xml_writer {
    fmt::memory_buffer result;

    void write(const void* data, size_t size) override {
        fmt::format_to(std::back_inserter(result), "{}", std::string_view(static_cast<const char*>(data), size));
    }
};

std::string Packer::plist(std::string_view name, std::string_view indent) const {
    pugi::xml_document doc;
    auto root = doc.append_child("plist");
    root.append_attribute("version") = "1.0";
    auto dict = root.append_child("dict");

    dict.append_child("key").text() = "frames";
    auto frames = dict.append_child("dict");
    for (auto& frame : m_frames) {
        frames.append_child("key").text() = frame.name;
        auto frameNode = frames.append_child("dict");
        frameNode.append_child("key").text() = "spriteOffset";
        frameNode.append_child("string").text() = frame.offset.string();
        frameNode.append_child("key").text() = "spriteSize";
        frameNode.append_child("string").text() = frame.rect.size.string();
        frameNode.append_child("key").text() = "spriteSourceSize";
        frameNode.append_child("string").text() = frame.size.string();
        frameNode.append_child("key").text() = "textureRect";
        frameNode.append_child("string").text() = frame.rect.string();
        frameNode.append_child("key").text() = "textureRotated";
        frameNode.append_child(frame.rotated ? "true" : "false");
    }

    dict.append_child("key").text() = "metadata";
    auto metadata = dict.append_child("dict");
    metadata.append_child("key").text() = "format";
    metadata.append_child("integer").text() = 3;
    metadata.append_child("key").text() = "realTextureFileName";
    metadata.append_child("string").text() = name;
    metadata.append_child("key").text() = "size";
    metadata.append_child("string").text() = fmt::format("{{{}, {}}}", m_image.width, m_image.height);
    metadata.append_child("key").text() = "textureFileName";
    metadata.append_child("string").text() = name;

    xml_string_writer writer;
    doc.save(writer, indent.data());
    return fmt::to_string(writer.result);
}

Result<> Packer::plist(asp::fs::PathView path, std::string_view name, std::string_view indent) const {
    return asp::fs::write(path, plist(name, indent));
}

Result<> Packer::png(std::ostream& stream) const {
    return toPNG(stream, m_image);
}

Result<std::vector<uint8_t>> Packer::png() const {
    return toPNG(m_image);
}

Result<> Packer::png(asp::fs::PathView path) const {
    return toPNG(path, m_image);
}

Result<Image> texpack::fromPNG(std::istream& stream, bool premultiplyAlpha) {
    return fromPNG(std::vector<uint8_t>(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()), premultiplyAlpha);
}

Result<Image> texpack::fromPNG(std::span<const uint8_t> data, bool premultiplyAlpha) {
    if (
        data.size() < 8 ||
        data[0] != 137 || data[1] != 80 || data[2] != 78 || data[3] != 71 ||
        data[4] != 13 || data[5] != 10 || data[6] != 26 || data[7] != 10
    ) return Err("Invalid PNG data");

    auto ctx = spng_ctx_new(0);
    if (!ctx) return Err("Failed to create PNG context");

    if (auto result = spng_set_png_buffer(ctx, data.data(), data.size())) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to set PNG buffer: {}", spng_strerror(result)));
    }

    spng_ihdr ihdr;
    if (auto result = spng_get_ihdr(ctx, &ihdr)) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to get image header: {}", spng_strerror(result)));
    }

    size_t imageSize = 0;
    if (auto result = spng_decoded_image_size(ctx, SPNG_FMT_RGBA8, &imageSize)) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to get image size: {}", spng_strerror(result)));
    }

    std::vector<uint8_t> image(imageSize);
    if (auto result = spng_decode_image(ctx, image.data(), imageSize, SPNG_FMT_RGBA8, SPNG_DECODE_TRNS)) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to decode image: {}", spng_strerror(result)));
    }

    spng_ctx_free(ctx);

    if (premultiplyAlpha) {
        for (size_t i = 0; i < image.size(); i += 4) {
            auto alpha = image[i + 3] / 255.0;
            image[i] *= alpha;
            image[i + 1] *= alpha;
            image[i + 2] *= alpha;
        }
    }

    return Ok(Image(std::move(image), ihdr.width, ihdr.height));
}

Result<Image> texpack::fromPNG(asp::fs::PathView path, bool premultiplyAlpha) {
    GEODE_UNWRAP_INTO(auto data, asp::fs::read(path));
    return fromPNG(data, premultiplyAlpha);
}

Result<> texpack::toPNG(std::ostream& stream, std::span<const uint8_t> data, uint32_t width, uint32_t height) {
    GEODE_UNWRAP_INTO(auto pngData, toPNG(data, width, height));
    stream.write(reinterpret_cast<const char*>(pngData.data()), pngData.size());
    return Ok();
}

Result<std::vector<uint8_t>> texpack::toPNG(std::span<const uint8_t> data, uint32_t width, uint32_t height) {
    auto ctx = spng_ctx_new(SPNG_CTX_ENCODER);
    if (!ctx) return Err("Failed to create PNG context");

    std::vector<uint8_t> pngData;
    if (auto result = spng_set_png_stream(ctx, [](spng_ctx* ctx, void* user, void* data, size_t size) {
        auto pngData = reinterpret_cast<std::vector<uint8_t>*>(user);
        auto pngSize = pngData->size();
        pngData->resize(pngSize + size);
        #ifdef GEODE_IS_WINDOWS
        memcpy_s(pngData->data() + pngSize, pngSize + size, data, size);
        #else
        memcpy(pngData->data() + pngSize, data, size);
        #endif
        return 0;
    }, &pngData)) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to set PNG stream: {}", spng_strerror(result)));
    }

    spng_ihdr ihdr = { width, height, 8, SPNG_COLOR_TYPE_TRUECOLOR_ALPHA, 0, SPNG_FILTER_NONE, SPNG_INTERLACE_NONE };
    if (auto result = spng_set_ihdr(ctx, &ihdr)) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to set image header: {}", spng_strerror(result)));
    }

    if (auto result = spng_encode_image(ctx, data.data(), width * height * 4, SPNG_FMT_PNG, SPNG_ENCODE_FINALIZE)) {
        spng_ctx_free(ctx);
        return Err(fmt::format("Failed to encode image: {}", spng_strerror(result)));
    }

    spng_ctx_free(ctx);
    return Ok(std::move(pngData));
}

Result<> texpack::toPNG(asp::fs::PathView path, std::span<const uint8_t> data, uint32_t width, uint32_t height) {
    GEODE_UNWRAP_INTO(auto pngData, toPNG(data, width, height));
    return asp::fs::write(path, pngData);
}
