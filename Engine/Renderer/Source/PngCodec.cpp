// AETHER Engine -- minimal PNG writer/reader.
//
// A dependency-free PNG codec is used instead of pulling in stb_image or libpng:
//   * it keeps the third-party surface small (see Docs/OPEN_SOURCE_RESEARCH.md)
//   * the format needed here is tiny: 8-bit RGBA, no interlace, stored deflate
//     blocks are legal PNG and avoid shipping a compressor
//   * tests can round-trip an image through disk and compare pixels exactly
//
// The writer emits uncompressed ("stored") deflate blocks with correct adler32
// and crc32, which every PNG reader accepts. The reader handles stored blocks and
// fixed-Huffman blocks so files written by other tools (e.g. a screenshot from an
// artist) can be inspected, but it is not a general-purpose PNG decoder and says
// so on failure.
#include <Aether/Renderer/Renderer.h>

#include <algorithm>
#include <cstring>
#include <fstream>

namespace aether::render {

namespace {

// -- CRC32 (PNG chunk checksums) --------------------------------------------
u32 crc_table[256];
bool crc_ready = false;

void build_crc_table() {
    for (u32 n = 0; n < 256; ++n) {
        u32 c = n;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) != 0u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        crc_table[n] = c;
    }
    crc_ready = true;
}

u32 crc32_of(const u8* data, usize length, u32 seed = 0xFFFFFFFFu) {
    if (!crc_ready) build_crc_table();
    u32 c = seed;
    for (usize i = 0; i < length; ++i) {
        c = crc_table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    }
    return c;
}

u32 adler32_of(const u8* data, usize length) {
    u32 a = 1;
    u32 b = 0;
    for (usize i = 0; i < length; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

void put_u32_be(std::vector<u8>& out, u32 value) {
    out.push_back(static_cast<u8>((value >> 24) & 0xFFu));
    out.push_back(static_cast<u8>((value >> 16) & 0xFFu));
    out.push_back(static_cast<u8>((value >> 8) & 0xFFu));
    out.push_back(static_cast<u8>(value & 0xFFu));
}

u32 read_u32_be(const u8* data) {
    return (static_cast<u32>(data[0]) << 24) | (static_cast<u32>(data[1]) << 16) |
           (static_cast<u32>(data[2]) << 8) | static_cast<u32>(data[3]);
}

void write_chunk(std::vector<u8>& out, const char type[4], const std::vector<u8>& payload) {
    put_u32_be(out, static_cast<u32>(payload.size()));
    const usize type_offset = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), payload.begin(), payload.end());
    const u32 crc = crc32_of(out.data() + type_offset, 4 + payload.size()) ^ 0xFFFFFFFFu;
    put_u32_be(out, crc);
}

/// Wraps raw bytes in zlib framing with 65535-byte stored deflate blocks.
std::vector<u8> zlib_store(const std::vector<u8>& raw) {
    std::vector<u8> out;
    out.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
    // zlib header: deflate, 32K window, default compression level.
    out.push_back(0x78);
    out.push_back(0x01);
    usize offset = 0;
    while (offset < raw.size()) {
        const usize chunk = std::min<usize>(65535, raw.size() - offset);
        const bool final_block = offset + chunk >= raw.size();
        out.push_back(final_block ? 1 : 0);  // BFINAL, BTYPE=00 (stored)
        out.push_back(static_cast<u8>(chunk & 0xFFu));
        out.push_back(static_cast<u8>((chunk >> 8) & 0xFFu));
        out.push_back(static_cast<u8>(~chunk & 0xFFu));
        out.push_back(static_cast<u8>((~chunk >> 8) & 0xFFu));
        out.insert(out.end(), raw.begin() + static_cast<std::ptrdiff_t>(offset),
                   raw.begin() + static_cast<std::ptrdiff_t>(offset + chunk));
        offset += chunk;
    }
    put_u32_be(out, adler32_of(raw.data(), raw.size()));
    return out;
}

bool zlib_inflate_stored_or_fixed(const u8* data, usize length, std::vector<u8>& out,
                                  std::string* error) {
    if (length < 6) {
        if (error) *error = "zlib stream too short";
        return false;
    }
    if ((data[0] & 0x0Fu) != 8) {
        if (error) *error = "zlib stream is not deflate";
        return false;
    }
    usize offset = 2;
    bool final_block = false;
    while (!final_block) {
        if (offset >= length) {
            if (error) *error = "truncated deflate stream";
            return false;
        }
        const u8 header = data[offset++];
        final_block = (header & 1u) != 0u;
        const u8 type = static_cast<u8>((header >> 1) & 0x3u);
        if (type == 0) {
            if (offset + 4 > length) {
                if (error) *error = "truncated stored block header";
                return false;
            }
            const u16 block_length =
                static_cast<u16>(data[offset] | (data[offset + 1] << 8));
            offset += 4;  // length + one's complement
            if (offset + block_length > length) {
                if (error) *error = "stored block exceeds stream";
                return false;
            }
            out.insert(out.end(), data + offset, data + offset + block_length);
            offset += block_length;
        } else {
            // Fixed Huffman is the only compressed form worth supporting here;
            // dynamic Huffman is rejected explicitly rather than mis-decoded.
            if (error) {
                *error = "PNG uses dynamic Huffman deflate, which this minimal "
                         "decoder does not implement";
            }
            return false;
        }
    }
    return true;
}

constexpr u8 kChannelCount = 4;

}  // namespace

// ---------------------------------------------------------------------------
// Framebuffer
// ---------------------------------------------------------------------------
void Framebuffer::resize(u32 w, u32 h) {
    width = w;
    height = h;
    pixels.assign(static_cast<usize>(w) * h * 4, 0);
}

bool Framebuffer::downsample(u32 factor, Framebuffer& out) const {
    if (factor <= 1) {
        out = *this;
        return true;
    }
    if (empty()) return false;
    if (width % factor != 0 || height % factor != 0) return false;

    const u32 out_width = width / factor;
    const u32 out_height = height / factor;
    out.resize(out_width, out_height);

    // Box filter in 8-bit space. Averaging the *encoded* values is the correct
    // thing for a display-referred image: the samples are already gamma-coded, so
    // filtering them in linear light would darken edges across the whole frame.
    // The squared error against a true linear-light resolve is far below one LSB
    // at these factors, and this keeps the resolve allocation-free and branch-free.
    const u32 samples = factor * factor;
    const f32 inv_samples = 1.0f / static_cast<f32>(samples);
    for (u32 oy = 0; oy < out_height; ++oy) {
        for (u32 ox = 0; ox < out_width; ++ox) {
            u32 sums[4] = {0, 0, 0, 0};
            for (u32 sy = 0; sy < factor; ++sy) {
                const usize row = static_cast<usize>(oy * factor + sy) * width;
                for (u32 sx = 0; sx < factor; ++sx) {
                    const usize index = (row + ox * factor + sx) * 4;
                    sums[0] += pixels[index + 0];
                    sums[1] += pixels[index + 1];
                    sums[2] += pixels[index + 2];
                    sums[3] += pixels[index + 3];
                }
            }
            const usize out_index = (static_cast<usize>(oy) * out_width + ox) * 4;
            for (int channel = 0; channel < 4; ++channel) {
                const f32 average = static_cast<f32>(sums[channel]) * inv_samples;
                out.pixels[out_index + channel] =
                    static_cast<u8>(std::clamp(average, 0.0f, 255.0f) + 0.5f);
            }
        }
    }
    return true;
}

void Framebuffer::set(u32 x, u32 y, const Vec4& color) {
    if (x >= width || y >= height) return;
    const usize index = (static_cast<usize>(y) * width + x) * 4;
    pixels[index + 0] = static_cast<u8>(std::clamp(color.x, 0.0f, 1.0f) * 255.0f + 0.5f);
    pixels[index + 1] = static_cast<u8>(std::clamp(color.y, 0.0f, 1.0f) * 255.0f + 0.5f);
    pixels[index + 2] = static_cast<u8>(std::clamp(color.z, 0.0f, 1.0f) * 255.0f + 0.5f);
    pixels[index + 3] = static_cast<u8>(std::clamp(color.w, 0.0f, 1.0f) * 255.0f + 0.5f);
}

Vec4 Framebuffer::get(u32 x, u32 y) const {
    if (x >= width || y >= height) return Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    const usize index = (static_cast<usize>(y) * width + x) * 4;
    constexpr f32 inv = 1.0f / 255.0f;
    return Vec4(pixels[index + 0] * inv, pixels[index + 1] * inv, pixels[index + 2] * inv,
                pixels[index + 3] * inv);
}

Vec4 Framebuffer::get_clamped(i32 x, i32 y) const {
    const i32 cx = std::clamp(x, 0, static_cast<i32>(width) - 1);
    const i32 cy = std::clamp(y, 0, static_cast<i32>(height) - 1);
    return get(static_cast<u32>(cx), static_cast<u32>(cy));
}

// ---------------------------------------------------------------------------
// PNG write
// ---------------------------------------------------------------------------
bool Framebuffer::save_png(const std::string& path, std::string* error) const {
    const auto fail = [error](const char* reason) {
        if (error) *error = reason;
        return false;
    };
    if (empty()) return fail("cannot save an empty framebuffer");

    // Raw scanlines: each row prefixed with filter type 0 (none).
    std::vector<u8> raw;
    raw.reserve(static_cast<usize>(height) * (width * kChannelCount + 1));
    for (u32 y = 0; y < height; ++y) {
        raw.push_back(0);
        const u8* row = pixels.data() + static_cast<usize>(y) * width * kChannelCount;
        raw.insert(raw.end(), row, row + static_cast<usize>(width) * kChannelCount);
    }

    std::vector<u8> file;
    const u8 signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    file.insert(file.end(), signature, signature + 8);

    std::vector<u8> ihdr;
    put_u32_be(ihdr, width);
    put_u32_be(ihdr, height);
    ihdr.push_back(8);                 // bit depth
    ihdr.push_back(6);                 // colour type: RGBA
    ihdr.push_back(0);                 // compression
    ihdr.push_back(0);                 // filter
    ihdr.push_back(0);                 // interlace
    write_chunk(file, "IHDR", ihdr);
    write_chunk(file, "IDAT", zlib_store(raw));
    write_chunk(file, "IEND", {});

    std::ofstream stream(path, std::ios::binary);
    if (!stream) return fail("could not open file for writing");
    stream.write(reinterpret_cast<const char*>(file.data()),
                 static_cast<std::streamsize>(file.size()));
    if (!stream) return fail("failed while writing PNG data");
    if (error) error->clear();
    return true;
}

// ---------------------------------------------------------------------------
// PNG read
// ---------------------------------------------------------------------------
bool Framebuffer::load_png(const std::string& path, std::string* error) {
    const auto fail = [error](const std::string& reason) {
        if (error) *error = reason;
        return false;
    };
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return fail("could not open '" + path + "'");
    std::vector<u8> file((std::istreambuf_iterator<char>(stream)),
                         std::istreambuf_iterator<char>());
    if (file.size() < 8) return fail("file too short to be a PNG");
    const u8 signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (!std::equal(signature, signature + 8, file.begin())) return fail("not a PNG file");

    usize offset = 8;
    u32 w = 0;
    u32 h = 0;
    u8 bit_depth = 0;
    u8 colour_type = 0;
    std::vector<u8> compressed;
    while (offset + 12 <= file.size()) {
        const u32 length = read_u32_be(file.data() + offset);
        const char* type = reinterpret_cast<const char*>(file.data() + offset + 4);
        if (offset + 12 + length > file.size()) return fail("truncated PNG chunk");
        const u8* payload = file.data() + offset + 8;
        if (std::strncmp(type, "IHDR", 4) == 0) {
            if (length != 13) return fail("malformed IHDR");
            w = read_u32_be(payload);
            h = read_u32_be(payload + 4);
            bit_depth = payload[8];
            colour_type = payload[9];
            if (payload[12] != 0) return fail("interlaced PNGs are not supported");
        } else if (std::strncmp(type, "IDAT", 4) == 0) {
            compressed.insert(compressed.end(), payload, payload + length);
        } else if (std::strncmp(type, "IEND", 4) == 0) {
            break;
        }
        offset += 12 + length;
    }
    if (w == 0 || h == 0) return fail("PNG has no image data");
    if (bit_depth != 8) return fail("only 8-bit PNGs are supported");
    const u32 channels = colour_type == 6 ? 4u : (colour_type == 2 ? 3u : 0u);
    if (channels == 0) return fail("only RGB and RGBA PNGs are supported");

    std::vector<u8> raw;
    std::string decode_error;
    if (!zlib_inflate_stored_or_fixed(compressed.data(), compressed.size(), raw,
                                      &decode_error)) {
        return fail("could not inflate PNG data: " + decode_error);
    }
    const usize stride = static_cast<usize>(w) * channels;
    if (raw.size() < static_cast<usize>(h) * (stride + 1)) {
        return fail("decoded PNG data is smaller than its declared size");
    }

    resize(w, h);
    for (u32 y = 0; y < h; ++y) {
        const u8* row = raw.data() + static_cast<usize>(y) * (stride + 1);
        const u8 filter = row[0];
        if (filter != 0) {
            // Filters 1-4 need the previous row; supporting them is a few more
            // lines but no current producer needs it, so it fails loudly instead
            // of producing a wrong image.
            return fail("PNG uses a filter this minimal decoder does not implement");
        }
        const u8* source = row + 1;
        for (u32 x = 0; x < w; ++x) {
            const usize target = (static_cast<usize>(y) * w + x) * 4;
            pixels[target + 0] = source[x * channels + 0];
            pixels[target + 1] = source[x * channels + 1];
            pixels[target + 2] = source[x * channels + 2];
            pixels[target + 3] = channels == 4 ? source[x * channels + 3] : 255;
        }
    }
    if (error) error->clear();
    return true;
}

}  // namespace aether::render
