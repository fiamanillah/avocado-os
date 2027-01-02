#include "avocado/engine/epub/cover_cache.h"

#ifdef AVOCADO_TARGET_ESP32S31
#include <esp_heap_caps.h>
#include "esp_jpeg_dec.h"
#else
#include <jpeglib.h>
#endif
#include <png.h>
#include <sys/stat.h>

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include "avocado/core/avocado_paths.h"
#include "avocado/core/avocado_util.h"
#include "avocado/engine/epub/epub_book.h"

namespace fs = std::filesystem;

namespace avocado {

namespace {

#ifdef AVOCADO_TARGET_ESP32S31
uint16_t align_down_8(uint16_t v) { return static_cast<uint16_t>(v & ~0x7u); }
uint16_t align_up_8(uint16_t v) { return static_cast<uint16_t>((v + 7u) & ~0x7u); }

void compute_jpeg_fit_scale(uint16_t src_w, uint16_t src_h, int max_w, int max_h,
                            uint16_t& out_w, uint16_t& out_h) {
    out_w = src_w;
    out_h = src_h;
    if (max_w <= 0 || max_h <= 0 || src_w == 0 || src_h == 0) return;
    if (src_w <= static_cast<uint16_t>(max_w) && src_h <= static_cast<uint16_t>(max_h)) return;

    const float s = std::min(static_cast<float>(max_w) / static_cast<float>(src_w),
                             static_cast<float>(max_h) / static_cast<float>(src_h));
    uint16_t tw = std::max<uint16_t>(8u, align_down_8(static_cast<uint16_t>(src_w * s)));
    uint16_t th = std::max<uint16_t>(8u, align_down_8(static_cast<uint16_t>(src_h * s)));

    // esp_new_jpeg requires scale target to be a multiple of 8 and >= ceil(src / 8)
    uint16_t min_w = align_up_8(static_cast<uint16_t>((src_w + 7u) / 8u));
    uint16_t min_h = align_up_8(static_cast<uint16_t>((src_h + 7u) / 8u));
    if (min_w > src_w) min_w = std::max<uint16_t>(8u, align_down_8(src_w));
    if (min_h > src_h) min_h = std::max<uint16_t>(8u, align_down_8(src_h));
    out_w = std::max(tw, min_w);
    out_h = std::max(th, min_h);
    if (out_w > src_w) out_w = src_w;
    if (out_h > src_h) out_h = src_h;
}

bool probe_jpeg_dims_mem(const uint8_t* data, size_t len, uint16_t& out_w, uint16_t& out_h) {
    out_w = 0;
    out_h = 0;
    if (!data || len < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
    size_t pos = 2;
    while (pos + 1 < len) {
        while (pos < len && data[pos] != 0xFF) ++pos;
        while (pos < len && data[pos] == 0xFF) ++pos;
        if (pos >= len) break;
        const uint8_t m = data[pos++];
        if (m == 0xD9 || m == 0xDA) break;
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) continue;
        if (pos + 2 > len) break;
        const uint16_t seg = static_cast<uint16_t>((static_cast<uint16_t>(data[pos]) << 8) | data[pos + 1]);
        if (seg < 2 || pos + seg > len) break;
        const bool is_sof = (m >= 0xC0 && m <= 0xC3) || (m >= 0xC5 && m <= 0xC7) ||
                            (m >= 0xC9 && m <= 0xCB) || (m >= 0xCD && m <= 0xCF);
        if (is_sof && seg >= 7) {
            out_h = static_cast<uint16_t>((static_cast<uint16_t>(data[pos + 3]) << 8) | data[pos + 4]);
            out_w = static_cast<uint16_t>((static_cast<uint16_t>(data[pos + 5]) << 8) | data[pos + 6]);
            return out_w > 0 && out_h > 0 && out_w <= 4096 && out_h <= 4096;
        }
        pos += seg;
    }
    return false;
}

bool decode_jpeg_gray(const uint8_t* data, size_t len,
                      std::vector<uint8_t>& out, int& w, int& h,
                      int hint_w = 0, int hint_h = 0, bool* out_full_res = nullptr) {
    if (!data || len < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
    const int max_w = (hint_w > 0) ? std::min(std::max(hint_w, 256), 684) : 684;
    const int max_h = (hint_h > 0) ? std::min(std::max(hint_h, 256), 1216) : 1216;

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    cfg.rotate = JPEG_ROTATE_0D;

    uint16_t src_w = 0, src_h = 0;
    bool scaled = false;
    if (probe_jpeg_dims_mem(data, len, src_w, src_h)) {
        uint16_t sw = src_w, sh = src_h;
        compute_jpeg_fit_scale(src_w, src_h, max_w, max_h, sw, sh);
        scaled = (sw != src_w || sh != src_h);
        if (scaled) {
            cfg.scale.width = sw;
            cfg.scale.height = sh;
        }
    }

    jpeg_dec_handle_t dec = nullptr;
    if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || !dec) return false;

    jpeg_dec_io_t io{};
    io.inbuf = const_cast<uint8_t*>(data);
    io.inbuf_len = static_cast<int>(len);
    jpeg_dec_header_info_t info{};
    if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK ||
        info.width == 0 || info.height == 0 || info.width > 4096 || info.height > 4096) {
        jpeg_dec_close(dec);
        return false;
    }

    if (src_w == 0) {
        uint16_t sw = info.width, sh = info.height;
        compute_jpeg_fit_scale(info.width, info.height, max_w, max_h, sw, sh);
        scaled = (sw != info.width || sh != info.height);
        if (scaled) {
            jpeg_dec_close(dec);
            dec = nullptr;
            cfg.scale.width = sw;
            cfg.scale.height = sh;
            if (jpeg_dec_open(&cfg, &dec) != JPEG_ERR_OK || !dec) return false;
            io = jpeg_dec_io_t{};
            io.inbuf = const_cast<uint8_t*>(data);
            io.inbuf_len = static_cast<int>(len);
            if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK) {
                jpeg_dec_close(dec);
                return false;
            }
        }
    }

    int out_len = 0;
    if (jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK || out_len <= 0) {
        jpeg_dec_close(dec);
        return false;
    }
    w = static_cast<int>(info.width);
    h = static_cast<int>(info.height);
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (w <= 0 || h <= 0 || static_cast<size_t>(out_len) < n * 2u) {
        jpeg_dec_close(dec);
        return false;
    }
    uint8_t* rgb_buf = static_cast<uint8_t*>(
        heap_caps_aligned_calloc(16, 1, static_cast<size_t>(out_len), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!rgb_buf) {
        jpeg_dec_close(dec);
        return false;
    }
    io.outbuf = rgb_buf;
    bool ok = (jpeg_dec_process(dec, &io) == JPEG_ERR_OK);
    jpeg_dec_close(dec);
    if (!ok) {
        heap_caps_free(rgb_buf);
        return false;
    }

    out.resize(n);
    const uint16_t* p16 = reinterpret_cast<const uint16_t*>(rgb_buf);
    for (size_t i = 0; i < n; ++i) {
        const uint16_t v = p16[i];
        const uint32_t r5 = (v >> 11) & 0x1Fu;
        const uint32_t g6 = (v >> 5) & 0x3Fu;
        const uint32_t b5 = v & 0x1Fu;
        const uint32_t r = (r5 << 3) | (r5 >> 2);
        const uint32_t g = (g6 << 2) | (g6 >> 4);
        const uint32_t b = (b5 << 3) | (b5 >> 2);
        out[i] = static_cast<uint8_t>((77u * r + 150u * g + 29u * b) >> 8);
    }
    heap_caps_free(rgb_buf);
    if (out_full_res) *out_full_res = !scaled;
    return true;
}
#else
struct JpegErrMgr {
    jpeg_error_mgr pub;
    jmp_buf jmp;
};

void jpeg_err_exit(j_common_ptr cinfo) {
    auto* mgr = reinterpret_cast<JpegErrMgr*>(cinfo->err);
    longjmp(mgr->jmp, 1);
}

bool decode_jpeg_gray(const uint8_t* data, size_t len,
                      std::vector<uint8_t>& out, int& w, int& h,
                      int hint_w = 0, int hint_h = 0, bool* out_full_res = nullptr) {
    jpeg_decompress_struct cinfo{};
    JpegErrMgr jerr{};
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_err_exit;
    if (setjmp(jerr.jmp)) {
        jpeg_destroy_decompress(&cinfo);
        out.clear();
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, static_cast<unsigned long>(len));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    cinfo.out_color_space = JCS_GRAYSCALE;
    if (hint_w > 0 && hint_h > 0) {
        // Choose highest safe IDCT downscale ratio (cuts peak RAM 4x-16x on large MP3 covers)
        if (cinfo.image_width >= static_cast<JDIMENSION>(hint_w * 8) &&
            cinfo.image_height >= static_cast<JDIMENSION>(hint_h * 8)) {
            cinfo.scale_num = 1;
            cinfo.scale_denom = 8;
        } else if (cinfo.image_width >= static_cast<JDIMENSION>(hint_w * 4) &&
                   cinfo.image_height >= static_cast<JDIMENSION>(hint_h * 4)) {
            cinfo.scale_num = 1;
            cinfo.scale_denom = 4;
        } else if (cinfo.image_width >= static_cast<JDIMENSION>(hint_w * 2) &&
                   cinfo.image_height >= static_cast<JDIMENSION>(hint_h * 2)) {
            cinfo.scale_num = 1;
            cinfo.scale_denom = 2;
        }
    } else if (cinfo.image_width > 900 || cinfo.image_height > 1200) {
        cinfo.scale_num = 1;
        cinfo.scale_denom = 2;
    }
    jpeg_start_decompress(&cinfo);
    w = static_cast<int>(cinfo.output_width);
    h = static_cast<int>(cinfo.output_height);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    out.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = &out[static_cast<size_t>(cinfo.output_scanline) * static_cast<size_t>(w)];
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    const bool full_res = (cinfo.scale_denom == 1);
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    if (out_full_res) *out_full_res = full_res;
    return true;
}
#endif

struct PngMemReader {
    const uint8_t* data;
    size_t len;
    size_t pos;
};

void png_read_mem(png_structp png_ptr, png_bytep out_bytes, png_size_t count) {
    auto* r = static_cast<PngMemReader*>(png_get_io_ptr(png_ptr));
    if (r->pos + count > r->len) {
        png_error(png_ptr, "PNG EOF");
        return;
    }
    std::memcpy(out_bytes, r->data + r->pos, count);
    r->pos += count;
}

bool decode_png_gray(const uint8_t* data, size_t len,
                     std::vector<uint8_t>& out, int& w, int& h) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) return false;
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        out.clear();
        return false;
    }
    PngMemReader reader{data, len, 0};
    png_set_read_fn(png, &reader, png_read_mem);
    png_read_info(png, info);

    w = static_cast<int>(png_get_image_width(png, info));
    h = static_cast<int>(png_get_image_height(png, info));
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        png_destroy_read_struct(&png, &info, nullptr);
        return false;
    }

    const int orig_color_type = png_get_color_type(png, info);
    const int bit_depth = png_get_bit_depth(png, info);
    const bool has_tRNS = (png_get_valid(png, info, PNG_INFO_tRNS) != 0);
    if (bit_depth == 16) png_set_strip_16(png);
    if (orig_color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (orig_color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (has_tRNS) png_set_tRNS_to_alpha(png);
    if ((orig_color_type & PNG_COLOR_MASK_ALPHA) || has_tRNS) {
        png_color_16 white{0, 255, 255, 255, 255};
        png_set_background(png, &white, PNG_BACKGROUND_GAMMA_SCREEN, 0, 1.0);
    }
    if (orig_color_type == PNG_COLOR_TYPE_RGB || orig_color_type == PNG_COLOR_TYPE_RGB_ALPHA ||
        orig_color_type == PNG_COLOR_TYPE_PALETTE) {
        png_set_rgb_to_gray_fixed(png, 1, -1, -1);
    }
    (void)png_set_interlace_handling(png);
    png_read_update_info(png, info);
    if (png_get_channels(png, info) != 1) {
        png_destroy_read_struct(&png, &info, nullptr);
        return false;
    }

    out.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    std::vector<png_bytep> rows(static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        rows[static_cast<size_t>(y)] = &out[static_cast<size_t>(y) * static_cast<size_t>(w)];
    }
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    return true;
}

void init_dsc(CachedCover& cov) {
    cov.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    cov.dsc.header.cf = LV_COLOR_FORMAT_L8;
    cov.dsc.header.flags = 0;
    cov.dsc.header.w = static_cast<uint32_t>(cov.width);
    cov.dsc.header.h = static_cast<uint32_t>(cov.height);
    cov.dsc.header.stride = static_cast<uint32_t>(cov.width);
    cov.dsc.header.reserved_2 = 0;
    cov.dsc.data_size = static_cast<uint32_t>(cov.pixels.size());
    cov.dsc.data = cov.pixels.data();
    cov.dsc.reserved = nullptr;
    cov.dsc.reserved_2 = nullptr;
}

}  // namespace

CoverCache::CoverCache(std::string cache_dir, size_t max_mem_entries)
    : cache_dir_(std::move(cache_dir)),
      max_mem_entries_(std::max<size_t>(1, max_mem_entries)) {}

bool CoverCache::decode_to_gray(const std::vector<uint8_t>& encoded,
                                std::vector<uint8_t>& out_gray, int& out_w, int& out_h,
                                int hint_w, int hint_h, bool* out_full_res) {
    if (out_full_res) *out_full_res = false;
    if (encoded.size() < 8) return false;
    if (encoded[0] == 0xFF && encoded[1] == 0xD8) {
        return decode_jpeg_gray(encoded.data(), encoded.size(), out_gray, out_w, out_h,
                                hint_w, hint_h, out_full_res);
    }
    if (encoded[0] == 0x89 && encoded[1] == 0x50 && encoded[2] == 0x4E && encoded[3] == 0x47) {
        bool ok = decode_png_gray(encoded.data(), encoded.size(), out_gray, out_w, out_h);
        if (ok && out_full_res) *out_full_res = true;
        return ok;
    }
    return false;
}

bool CoverCache::extract_mp3_artwork(const std::string& mp3_path, std::vector<uint8_t>& out_img) {
    out_img.clear();
    struct FileCloser {
        std::FILE* fp;
        ~FileCloser() { if (fp) std::fclose(fp); }
    } fc{std::fopen(mp3_path.c_str(), "rb")};
    std::FILE* f = fc.fp;
    if (!f) return false;

    uint8_t hdr[10];
    if (std::fread(hdr, 1, 10, f) != 10) return false;
    if (hdr[0] != 'I' || hdr[1] != 'D' || hdr[2] != '3') return false;

    const uint8_t ver = hdr[3];
    if (ver < 2 || ver > 4) return false;
    const uint8_t flags = hdr[5];
    const bool tag_unsync = (flags & 0x80) != 0;
    const uint32_t tag_size = (static_cast<uint32_t>(hdr[6] & 0x7F) << 21) |
                              (static_cast<uint32_t>(hdr[7] & 0x7F) << 14) |
                              (static_cast<uint32_t>(hdr[8] & 0x7F) << 7) |
                              static_cast<uint32_t>(hdr[9] & 0x7F);
    constexpr uint32_t kMaxTagScan = 4u * 1024u * 1024u;
    constexpr uint32_t kMaxArtBytes = 2u * 1024u * 1024u;
    if (tag_size == 0 || tag_size > kMaxTagScan) return false;

    uint64_t pos = 10;
    const uint64_t tag_end = 10ull + tag_size;

    // Skip optional ID3v2.3 / v2.4 extended header
    if ((flags & 0x40) && ver >= 3 && pos + 4 <= tag_end) {
        uint8_t ext_sz[4];
        if (std::fread(ext_sz, 1, 4, f) != 4) return false;
        uint32_t esz = (ver == 4)
                           ? ((static_cast<uint32_t>(ext_sz[0] & 0x7F) << 21) |
                              (static_cast<uint32_t>(ext_sz[1] & 0x7F) << 14) |
                              (static_cast<uint32_t>(ext_sz[2] & 0x7F) << 7) |
                              static_cast<uint32_t>(ext_sz[3] & 0x7F))
                           : ((static_cast<uint32_t>(ext_sz[0]) << 24) |
                              (static_cast<uint32_t>(ext_sz[1]) << 16) |
                              (static_cast<uint32_t>(ext_sz[2]) << 8) |
                              static_cast<uint32_t>(ext_sz[3]));
        uint64_t skip = (ver == 4) ? (esz >= 4 ? esz - 4 : 0) : esz;
        pos += 4 + skip;
        if (pos >= tag_end) return false;
        std::fseek(f, static_cast<long>(pos), SEEK_SET);
    }

    auto undo_unsync = [](std::vector<uint8_t>& buf) {
        size_t w = 0;
        for (size_t r = 0; r < buf.size(); ++r) {
            buf[w++] = buf[r];
            if (buf[r] == 0xFF && r + 1 < buf.size() && buf[r + 1] == 0x00) ++r;
        }
        buf.resize(w);
    };

    const uint32_t fhdr_len = (ver == 2) ? 6u : 10u;
    while (pos + fhdr_len <= tag_end) {
        uint8_t fh[10]{};
        if (std::fread(fh, 1, fhdr_len, f) != fhdr_len) return false;
        if (fh[0] == 0) break;  // Padding reached

        uint32_t fsz = 0;
        bool is_pic = false;
        bool frame_unsync = tag_unsync;
        if (ver == 2) {
            is_pic = (fh[0] == 'P' && fh[1] == 'I' && fh[2] == 'C');
            fsz = (static_cast<uint32_t>(fh[3]) << 16) | (static_cast<uint32_t>(fh[4]) << 8) |
                  static_cast<uint32_t>(fh[5]);
        } else {
            is_pic = (fh[0] == 'A' && fh[1] == 'P' && fh[2] == 'I' && fh[3] == 'C');
            if (ver == 4) {
                bool synchsafe_ok = ((fh[4] | fh[5] | fh[6] | fh[7]) & 0x80) == 0;
                fsz = synchsafe_ok
                          ? ((static_cast<uint32_t>(fh[4] & 0x7F) << 21) |
                             (static_cast<uint32_t>(fh[5] & 0x7F) << 14) |
                             (static_cast<uint32_t>(fh[6] & 0x7F) << 7) |
                             static_cast<uint32_t>(fh[7] & 0x7F))
                          : ((static_cast<uint32_t>(fh[4]) << 24) |
                             (static_cast<uint32_t>(fh[5]) << 16) |
                             (static_cast<uint32_t>(fh[6]) << 8) |
                             static_cast<uint32_t>(fh[7]));
                if ((fh[9] & 0x02) != 0) frame_unsync = true;
            } else {
                fsz = (static_cast<uint32_t>(fh[4]) << 24) | (static_cast<uint32_t>(fh[5]) << 16) |
                      (static_cast<uint32_t>(fh[6]) << 8) | static_cast<uint32_t>(fh[7]);
            }
        }

        pos += fhdr_len;
        if (fsz == 0 || pos + fsz > tag_end) break;

        if (!is_pic) {
            // Stream-skip non-artwork frames without allocating RAM
            pos += fsz;
            std::fseek(f, static_cast<long>(pos), SEEK_SET);
            continue;
        }
        if (fsz > kMaxArtBytes) return false;

        std::vector<uint8_t> payload(fsz);
        if (std::fread(payload.data(), 1, fsz, f) != fsz) {
            return false;
        }
        if (frame_unsync) undo_unsync(payload);
        if (payload.size() < 16) return false;

        size_t off = 0;
        const uint8_t enc = payload[off++];
        if (ver == 2) {
            if (off + 4 > payload.size()) return false;
            off += 3;  // 3-char image format ("JPG" / "PNG")
            off += 1;  // picture type
        } else {
            while (off < payload.size() && payload[off] != 0) ++off;  // MIME string
            if (off + 2 >= payload.size()) return false;
            ++off;  // skip NUL
            ++off;  // skip picture type
        }
        // Skip description string (UTF-16 uses 2-byte NUL terminator)
        if (enc == 1 || enc == 2) {
            while (off + 1 < payload.size()) {
                if (payload[off] == 0 && payload[off + 1] == 0) {
                    off += 2;
                    break;
                }
                off += 2;
            }
        } else {
            while (off < payload.size() && payload[off] != 0) ++off;
            if (off < payload.size()) ++off;
        }

        // Verify JPEG or PNG magic (also allow scanning a few padding bytes if encoder added extra NUL)
        size_t img_start = off;
        for (size_t scan = off; scan + 4 <= payload.size() && scan <= off + 16; ++scan) {
            bool is_jpg = (payload[scan] == 0xFF && payload[scan + 1] == 0xD8);
            bool is_png = (payload[scan] == 0x89 && payload[scan + 1] == 0x50 &&
                           payload[scan + 2] == 0x4E && payload[scan + 3] == 0x47);
            if (is_jpg || is_png) {
                img_start = scan;
                break;
            }
        }
        if (img_start + 8 >= payload.size()) return false;
        out_img.assign(payload.begin() + static_cast<std::ptrdiff_t>(img_start), payload.end());
        return true;
    }
    return false;
}

void CoverCache::set_contrast_level(uint8_t level_0_to_10) {
    std::lock_guard<std::mutex> lk(mu_);
    uint8_t clamped = std::min<uint8_t>(level_0_to_10, 10);
    if (clamped == contrast_level_) return;
    contrast_level_ = clamped;
    // Evict unpinned entries so new contrast is immediately picked up cleanly
    for (auto it = mem_.begin(); it != mem_.end();) {
        if (pinned_.count(it->first) == 0) {
            if (it->second.is_large && large_unpinned_count_ > 0) --large_unpinned_count_;
            lru_.erase(it->second.lru_it);
            it = mem_.erase(it);
        } else {
            ++it;
        }
    }
}

void CoverCache::scale_and_dither(const std::vector<uint8_t>& src, int sw, int sh,
                                  int dw, int dh, std::vector<uint8_t>& dst,
                                  uint8_t contrast_level, bool preserve_aspect) {
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 ||
        src.size() < static_cast<size_t>(sw) * static_cast<size_t>(sh)) {
        dst.clear();
        return;
    }
    static const int8_t kBayer[4][4] = {
        {-8,  0, -6,  2},
        { 4, -4,  6, -2},
        {-5,  3, -7,  1},
        { 7, -1,  5, -3},
    };
    dst.resize(static_cast<size_t>(dw) * static_cast<size_t>(dh));
    const int gain_q8 = 166 + (static_cast<int>(std::min<uint8_t>(contrast_level, 10)) * 90) / 5;
    // level 0 -> 166/256 (~0.65), level 5 -> 256/256 (1.00), level 10 -> 346/256 (~1.35)
    int16_t contrast_lut[256];
    for (int i = 0; i < 256; ++i) {
        contrast_lut[i] = (contrast_level == 5)
                              ? static_cast<int16_t>(i)
                              : static_cast<int16_t>(128 + (((i - 128) * gain_q8) >> 8));
    }

    int64_t crop_w_q16 = static_cast<int64_t>(sw) << 16;
    int64_t crop_h_q16 = static_cast<int64_t>(sh) << 16;
    int64_t ox_q16 = 0, oy_q16 = 0;
    if (!preserve_aspect) {
        if (static_cast<int64_t>(sw) * dh > static_cast<int64_t>(sh) * dw) {
            crop_w_q16 = (static_cast<int64_t>(sh) * dw << 16) / dh;
            ox_q16 = ((static_cast<int64_t>(sw) << 16) - crop_w_q16) >> 1;
        } else {
            crop_h_q16 = (static_cast<int64_t>(sw) * dh << 16) / dw;
            oy_q16 = ((static_cast<int64_t>(sh) << 16) - crop_h_q16) >> 1;
        }
    }

    const int64_t step_x = crop_w_q16 / dw;
    const int64_t step_y = crop_h_q16 / dh;
    const int64_t max_x_q16 = static_cast<int64_t>(sw - 1) << 16;
    const int64_t max_y_q16 = static_cast<int64_t>(sh - 1) << 16;

    std::vector<int> xs0(static_cast<size_t>(dw));
    std::vector<int> xs1(static_cast<size_t>(dw));
    std::vector<uint16_t> wxs(static_cast<size_t>(dw));
    for (int x = 0; x < dw; ++x) {
        const int64_t fx = std::clamp<int64_t>(ox_q16 + (x * step_x) + (step_x >> 1) - 32768, 0, max_x_q16);
        const int x0 = static_cast<int>(fx >> 16);
        xs0[static_cast<size_t>(x)] = x0;
        xs1[static_cast<size_t>(x)] = std::min(x0 + 1, sw - 1);
        wxs[static_cast<size_t>(x)] = static_cast<uint16_t>((fx & 0xFFFF) >> 8);
    }
    static const uint8_t kQuant4Lut[256] = {
        0,0,0,0,0,0,0,0,0, 17,17,17,17,17,17,17,17,17,17,17,17,17,17,17,17,17,
        34,34,34,34,34,34,34,34,34,34,34,34,34,34,34,34,34,
        51,51,51,51,51,51,51,51,51,51,51,51,51,51,51,51,51,
        68,68,68,68,68,68,68,68,68,68,68,68,68,68,68,68,68,
        85,85,85,85,85,85,85,85,85,85,85,85,85,85,85,85,85,
        102,102,102,102,102,102,102,102,102,102,102,102,102,102,102,102,102,
        119,119,119,119,119,119,119,119,119,119,119,119,119,119,119,119,119,
        136,136,136,136,136,136,136,136,136,136,136,136,136,136,136,136,136,
        153,153,153,153,153,153,153,153,153,153,153,153,153,153,153,153,153,
        170,170,170,170,170,170,170,170,170,170,170,170,170,170,170,170,170,
        187,187,187,187,187,187,187,187,187,187,187,187,187,187,187,187,187,
        204,204,204,204,204,204,204,204,204,204,204,204,204,204,204,204,204,
        221,221,221,221,221,221,221,221,221,221,221,221,221,221,221,221,221,
        238,238,238,238,238,238,238,238,238,238,238,238,238,238,238,238,238,
        255,255,255,255,255,255,255,255,255
    };

    for (int y = 0; y < dh; ++y) {
        int64_t fy = std::clamp<int64_t>(oy_q16 + (y * step_y) + (step_y >> 1) - 32768, 0, max_y_q16);
        int y0 = static_cast<int>(fy >> 16);
        int y1 = std::min(y0 + 1, sh - 1);
        int wy = static_cast<int>((fy & 0xFFFF) >> 8);  // 0..255
        int iwy = 256 - wy;
        const uint8_t* row0 = src.data() + static_cast<size_t>(y0) * static_cast<size_t>(sw);
        const uint8_t* row1 = src.data() + static_cast<size_t>(y1) * static_cast<size_t>(sw);
        uint8_t* drow = dst.data() + static_cast<size_t>(y) * static_cast<size_t>(dw);
        const int8_t* bayer_row = kBayer[y & 3];

        for (int x = 0; x < dw; ++x) {
            const int x0 = xs0[static_cast<size_t>(x)];
            const int x1 = xs1[static_cast<size_t>(x)];
            const int wx = wxs[static_cast<size_t>(x)];
            const int iwx = 256 - wx;

            const int top = row0[x0] * iwx + row0[x1] * wx;
            const int bot = row1[x0] * iwx + row1[x1] * wx;
            const int v = contrast_lut[(top * iwy + bot * wy + 32768) >> 16];

            const int dithered = std::clamp(v + bayer_row[x & 3], 0, 255);
            drow[x] = kQuant4Lut[dithered];
        }
    }
}

void CoverCache::register_signature(const std::string& book_path, uint64_t size_bytes, uint64_t mtime_sec) {
    if (book_path.empty()) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (sig_cache_.size() > 1024) {
        // Evict half instead of clearing everything
        size_t target = sig_cache_.size() / 2;
        for (auto it = sig_cache_.begin(); it != sig_cache_.end() && sig_cache_.size() > target;) {
            it = sig_cache_.erase(it);
        }
    }
    sig_cache_[book_path] = FileSig{size_bytes, static_cast<int64_t>(mtime_sec)};
}

std::string CoverCache::cached_signature_locked(const std::string& book_path) const {
    auto format_sig = [](const FileSig& fs) -> std::string {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%llu:%lld",
                      static_cast<unsigned long long>(fs.size),
                      static_cast<long long>(fs.mtime));
        return buf;
    };
    auto it = sig_cache_.find(book_path);
    if (it != sig_cache_.end()) return format_sig(it->second);
    FileSig fs{};
    (void)file_sig_stat(book_path, fs.size, fs.mtime);
    if (sig_cache_.size() > 1024) {
        size_t target = sig_cache_.size() / 2;
        for (auto sit = sig_cache_.begin(); sit != sig_cache_.end() && sig_cache_.size() > target;) {
            sit = sig_cache_.erase(sit);
        }
    }
    sig_cache_[book_path] = fs;
    return format_sig(fs);
}

std::string CoverCache::file_signature(const std::string& book_path) {
    uint64_t sz = 0;
    int64_t mt = 0;
    if (!file_sig_stat(book_path, sz, mt)) return "0:0";
    return std::to_string(sz) + ":" + std::to_string(mt);
}

std::string CoverCache::make_mem_key(const std::string& book_path, const std::string& sig,
                                     int w, int h, bool preserve_aspect, uint8_t contrast_level) const {
    return book_path + "|" + sig + (preserve_aspect ? "#fit_" : "#") +
           std::to_string(w) + "x" + std::to_string(h) + "_c" + std::to_string(contrast_level);
}

std::string CoverCache::disk_name(const std::string& book_path, const std::string& sig,
                                  int w, int h, bool preserve_aspect, uint8_t contrast_level) const {
    std::string key = book_path + "|" + sig + "|c" + std::to_string(contrast_level);
    return fnv1a_64_hex(key) + (preserve_aspect ? "_fit_" : "_") +
           std::to_string(w) + "x" + std::to_string(h) + ".athm";
}

std::string CoverCache::disk_path(const std::string& book_path, const std::string& sig,
                                  int w, int h, bool preserve_aspect, uint8_t contrast_level) const {
    return cache_dir_ + "/" + disk_name(book_path, sig, w, h, preserve_aspect, contrast_level);
}

std::string CoverCache::nocov_name(const std::string& book_path, const std::string& sig) const {
    return fnv1a_64_hex(book_path + "|" + sig) + ".nocov";
}

void CoverCache::ensure_disk_index_locked() const {
    if (disk_indexed_) return;
    disk_indexed_ = true;
    disk_files_.clear();
    if (cache_dir_.empty()) return;
    std::error_code ec;
    if (!fs::exists(cache_dir_, ec) || !fs::is_directory(cache_dir_, ec)) return;
    for (fs::directory_iterator it(cache_dir_, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string fn = it->path().filename().string();
        if ((fn.size() > 5 && fn.compare(fn.size() - 5, 5, ".athm") == 0) ||
            (fn.size() > 6 && fn.compare(fn.size() - 6, 6, ".nocov") == 0)) {
            disk_files_.insert(fn);
        }
    }
}

void CoverCache::record_nocov_locked(const std::string& book_path, const std::string& sig) {
    no_cover_.insert(book_path + "|" + sig);
    if (cache_dir_.empty()) return;
    ensure_disk_index_locked();
    const std::string nn = nocov_name(book_path, sig);
    if (disk_files_.count(nn) > 0) return;
    std::error_code ec;
    fs::create_directories(cache_dir_, ec);
    FILE* nf = std::fopen((cache_dir_ + "/" + nn).c_str(), "wb");
    if (nf) {
        std::fclose(nf);
        disk_files_.insert(nn);
    }
}

bool CoverCache::is_known_missing_locked(const std::string& book_path, const std::string& sig) const {
    if (no_cover_.count(book_path + "|" + sig) > 0) return true;
    ensure_disk_index_locked();
    return disk_files_.count(nocov_name(book_path, sig)) > 0;
}

bool CoverCache::load_disk(const std::string& path, CachedCover& out) const {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t hdr[8];
    if (std::fread(hdr, 1, 8, f) != 8 || std::memcmp(hdr, "ATH2", 4) != 0) {
        std::fclose(f);
        return false;
    }
    uint16_t w = static_cast<uint16_t>(hdr[4] | (hdr[5] << 8));
    uint16_t h = static_cast<uint16_t>(hdr[6] | (hdr[7] << 8));
    if (w == 0 || h == 0 || w > 684 || h > 1216) {
        std::fclose(f);
        return false;
    }
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    const bool ok = (std::fread(out.pixels.data(), 1, out.pixels.size(), f) == out.pixels.size());
    std::fclose(f);
    if (!ok) {
        out.pixels.clear();
        return false;
    }
    init_dsc(out);
    return true;
}

bool CoverCache::save_disk(const std::string& path, const CachedCover& cov) const {
    return atomic_write_with(path, [&](std::FILE* f) {
        const uint8_t hdr[8] = {
            'A', 'T', 'H', '2',
            static_cast<uint8_t>(cov.width & 0xFF), static_cast<uint8_t>((cov.width >> 8) & 0xFF),
            static_cast<uint8_t>(cov.height & 0xFF), static_cast<uint8_t>((cov.height >> 8) & 0xFF),
        };
        return (std::fwrite(hdr, 1, 8, f) == 8) &&
               (std::fwrite(cov.pixels.data(), 1, cov.pixels.size(), f) == cov.pixels.size());
    });
}

void CoverCache::touch_lru_locked(const std::string& key) {
    auto it = mem_.find(key);
    if (it == mem_.end()) return;
    lru_.splice(lru_.begin(), lru_, it->second.lru_it);
    it->second.lru_it = lru_.begin();
}

void CoverCache::evict_if_needed_locked() {
    constexpr size_t kMaxLargeUnpinned = 2;
    auto rit = lru_.end();
    while (rit != lru_.begin() && (mem_.size() > max_mem_entries_ || large_unpinned_count_ > kMaxLargeUnpinned)) {
        --rit;
        if (pinned_.count(*rit) > 0) continue;
        auto it = mem_.find(*rit);
        if (it == mem_.end()) {
            rit = lru_.erase(rit);
            continue;
        }
        const bool is_large = it->second.is_large;
        if (mem_.size() <= max_mem_entries_ && !is_large) continue;
        std::string victim = *rit;
        if (is_large && large_unpinned_count_ > 0) --large_unpinned_count_;
        auto next_it = lru_.erase(rit);
        mem_.erase(victim);
        rit = next_it;
    }
}

size_t CoverCache::cached_count() const {
    std::lock_guard<std::mutex> lk(mu_);
    return mem_.size();
}

size_t CoverCache::pinned_count() const {
    std::lock_guard<std::mutex> lk(mu_);
    return pinned_.size();
}

void CoverCache::clear_pins() {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& k : pinned_) {
        auto it = mem_.find(k);
        if (it != mem_.end() && it->second.is_large) {
            ++large_unpinned_count_;
        }
    }
    pinned_.clear();
    evict_if_needed_locked();
}

void CoverCache::clear_memory_cache() {
    std::lock_guard<std::mutex> lk(mu_);
    pinned_.clear();
    lru_.clear();
    mem_.clear();
    large_unpinned_count_ = 0;
    no_cover_.clear();
    disk_files_.clear();
    disk_indexed_ = false;
    sig_cache_.clear();
}

void CoverCache::invalidate(const std::string& book_path) {
    std::lock_guard<std::mutex> lk(mu_);
    const std::string old_sig = cached_signature_locked(book_path);
    sig_cache_.erase(book_path);
    disk_files_.erase(nocov_name(book_path, old_sig));
    if (!cache_dir_.empty()) {
        std::error_code ec;
        fs::remove(cache_dir_ + "/" + nocov_name(book_path, old_sig), ec);
    }
    std::string prefix = book_path + "|";
    for (auto it = no_cover_.begin(); it != no_cover_.end();) {
        if (it->rfind(prefix, 0) == 0) it = no_cover_.erase(it);
        else ++it;
    }
    for (auto it = mem_.begin(); it != mem_.end();) {
        if (it->first.rfind(prefix, 0) == 0 && pinned_.count(it->first) == 0) {
            if (it->second.is_large && large_unpinned_count_ > 0) --large_unpinned_count_;
            lru_.erase(it->second.lru_it);
            it = mem_.erase(it);
        } else {
            ++it;
        }
    }
}

size_t CoverCache::prune_orphans(const std::unordered_set<std::string>& active_paths) {
    std::lock_guard<std::mutex> lk(mu_);
    if (cache_dir_.empty()) return 0;
    std::unordered_set<std::string> valid_athm_hashes;
    std::unordered_set<std::string> valid_nocov_names;
    valid_athm_hashes.reserve(active_paths.size());
    valid_nocov_names.reserve(active_paths.size());
    for (const auto& p : active_paths) {
        const std::string sig = cached_signature_locked(p);
        valid_athm_hashes.insert(fnv1a_64_hex(p + "|" + sig + "|c" + std::to_string(contrast_level_)));
        valid_nocov_names.insert(nocov_name(p, sig));
    }
    ensure_disk_index_locked();
    size_t removed = 0;
    std::error_code ec;
    for (auto it = disk_files_.begin(); it != disk_files_.end();) {
        const std::string& fn = *it;
        bool keep = false;
        if (fn.size() > 6 && fn.rfind(".nocov") == fn.size() - 6) {
            keep = valid_nocov_names.count(fn) > 0;
        } else if (fn.size() > 16 && fn[16] == '_') {
            keep = valid_athm_hashes.count(fn.substr(0, 16)) > 0;
        }
        if (!keep) {
            fs::remove(cache_dir_ + "/" + fn, ec);
            it = disk_files_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

bool CoverCache::is_known_missing(const std::string& book_path) const {
    if (book_path.empty()) return true;
    std::lock_guard<std::mutex> lk(mu_);
    std::string sig = cached_signature_locked(book_path);
    return is_known_missing_locked(book_path, sig);
}

bool CoverCache::has_disk_cache(const std::string& book_path, int target_w, int target_h,
                                bool preserve_aspect) const {
    if (book_path.empty() || target_w <= 0 || target_h <= 0) return false;
    std::lock_guard<std::mutex> lk(mu_);
    std::string sig = cached_signature_locked(book_path);
    if (sig.empty()) return false;
    ensure_disk_index_locked();
    return disk_files_.count(disk_name(book_path, sig, target_w, target_h, preserve_aspect, contrast_level_)) > 0;
}

const lv_image_dsc_t* CoverCache::get_cached_only(const std::string& book_path,
                                                  int target_w, int target_h,
                                                  bool preserve_aspect) {
    if (book_path.empty() || target_w <= 0 || target_h <= 0) return nullptr;
    std::lock_guard<std::mutex> lk(mu_);
    std::string sig = cached_signature_locked(book_path);
    std::string mem_key = make_mem_key(book_path, sig, target_w, target_h, preserve_aspect, contrast_level_);

    auto it = mem_.find(mem_key);
    if (it != mem_.end()) {
        touch_lru_locked(mem_key);
        if (pinned_.insert(mem_key).second && it->second.is_large && large_unpinned_count_ > 0) {
            --large_unpinned_count_;
        }
        return &it->second.cov->dsc;
    }

    if (is_known_missing_locked(book_path, sig)) return nullptr;
    ensure_disk_index_locked();
    const std::string dname = disk_name(book_path, sig, target_w, target_h, preserve_aspect, contrast_level_);
    if (disk_files_.count(dname) == 0) return nullptr;

    std::string dpath = cache_dir_ + "/" + dname;
    auto cov = std::make_unique<CachedCover>();
    if (!load_disk(dpath, *cov)) return nullptr;
    if (preserve_aspect) {
        if (cov->width <= 0 || cov->height <= 0 || cov->width > target_w || cov->height > target_h) {
            return nullptr;
        }
    } else if (cov->width != target_w || cov->height != target_h) {
        return nullptr;
    }

    const lv_image_dsc_t* ptr = &cov->dsc;
    const bool is_large =
        static_cast<size_t>(cov->width) * static_cast<size_t>(cov->height) > 200000u;
    lru_.push_front(mem_key);
    mem_.emplace(mem_key, LruEntry{std::move(cov), lru_.begin(), is_large});
    pinned_.insert(mem_key);
    evict_if_needed_locked();
    return ptr;
}

bool CoverCache::decode_cover_pixels(const std::string& book_path,
                                     int target_w, int target_h, bool preserve_aspect,
                                     uint8_t contrast_level, CachedCover& out) {
    std::vector<uint8_t> raw_img;
    std::string ext = lower_ext(book_path);
    if (ext == ".jpg" || ext == ".jpeg" || ext == ".png") {
        std::FILE* fp = std::fopen(book_path.c_str(), "rb");
        if (!fp) return false;
        struct stat st{};
        const int fd = fileno(fp);
        if (fd < 0 || ::fstat(fd, &st) != 0 || st.st_size <= 0 ||
            static_cast<uint64_t>(st.st_size) > 16u * 1024u * 1024u) {
            std::fclose(fp);
            return false;
        }
        raw_img.resize(static_cast<size_t>(st.st_size));
        const size_t rd = std::fread(raw_img.data(), 1, raw_img.size(), fp);
        const bool bad = (rd != raw_img.size()) || (std::ferror(fp) != 0);
        std::fclose(fp);
        if (bad || raw_img.empty()) return false;
    } else if (ext == ".mp3") {
        if (!extract_mp3_artwork(book_path, raw_img)) return false;
    } else {
        if (!BookDocument::extract_cover_bytes(book_path, raw_img)) return false;
    }

    std::vector<uint8_t> gray;
    int sw = 0, sh = 0;
    const bool ok = decode_to_gray(raw_img, gray, sw, sh, target_w, target_h);
    {
        std::vector<uint8_t>().swap(raw_img);
    }
    if (!ok) return false;

    int dw = target_w;
    int dh = target_h;
    if (preserve_aspect && sw > 0 && sh > 0) {
        if (static_cast<int64_t>(sw) * target_h >= static_cast<int64_t>(sh) * target_w) {
            dw = target_w;
            dh = std::max(1, std::min(target_h,
                                      static_cast<int>((static_cast<int64_t>(sh) * target_w + sw / 2) / sw)));
        } else {
            dh = target_h;
            dw = std::max(1, std::min(target_w,
                                      static_cast<int>((static_cast<int64_t>(sw) * target_h + sh / 2) / sh)));
        }
    }
    out.width = dw;
    out.height = dh;
    scale_and_dither(gray, sw, sh, dw, dh, out.pixels, contrast_level, preserve_aspect);
    return true;
}

bool CoverCache::warm_cover(const std::string& book_path, int target_w, int target_h,
                            bool preserve_aspect) {
    if (book_path.empty() || target_w <= 0 || target_h <= 0) return false;
    std::string sig;
    std::string dname;
    std::string dpath;
    uint8_t contrast = 5;
    {
        std::lock_guard<std::mutex> lk(mu_);
        sig = cached_signature_locked(book_path);
        if (is_known_missing_locked(book_path, sig)) return false;
        contrast = contrast_level_;
        dname = disk_name(book_path, sig, target_w, target_h, preserve_aspect, contrast);
        dpath = cache_dir_ + "/" + dname;
        ensure_disk_index_locked();
        if (disk_files_.count(dname) > 0) {
            std::FILE* chk = std::fopen(dpath.c_str(), "rb");
            if (chk) {
                struct stat st{};
                const int fd = fileno(chk);
                const uint64_t fsz = (fd >= 0 && ::fstat(fd, &st) == 0 && st.st_size > 0)
                                         ? static_cast<uint64_t>(st.st_size)
                                         : 0ull;
                uint8_t hdr[8] = {};
                const bool hdr_ok = (fsz > 8 && std::fread(hdr, 1, 8, chk) == 8 && std::memcmp(hdr, "ATH2", 4) == 0);
                std::fclose(chk);
                if (hdr_ok) {
                    uint16_t w = static_cast<uint16_t>(hdr[4] | (hdr[5] << 8));
                    uint16_t h = static_cast<uint16_t>(hdr[6] | (hdr[7] << 8));
                    const bool dims_ok = preserve_aspect
                                             ? (w > 0 && h > 0 && w <= target_w && h <= target_h)
                                             : (w == target_w && h == target_h);
                    if (dims_ok && fsz == 8ull + static_cast<uint64_t>(w) * static_cast<uint64_t>(h)) {
                        return true;
                    }
                }
            }
        }
    }

    // Heavy ZIP + JPEG/PNG decode + Bayer dither runs WITHOUT holding CoverCache::mu_!
    CachedCover cov;
    const bool decoded = decode_cover_pixels(book_path, target_w, target_h, preserve_aspect, contrast, cov);
    const bool saved_disk = decoded && save_disk(dpath, cov);
    std::lock_guard<std::mutex> lk(mu_);
    if (!decoded) {
        record_nocov_locked(book_path, sig);
        return false;
    }
    if (saved_disk) {
        ensure_disk_index_locked();
        disk_files_.insert(dname);
        return true;
    }
    return false;
}

const lv_image_dsc_t* CoverCache::get_cover(const std::string& book_path,
                                            int target_w, int target_h,
                                            bool preserve_aspect) {
    if (const auto* dsc = get_cached_only(book_path, target_w, target_h, preserve_aspect)) {
        return dsc;
    }
    if (book_path.empty() || target_w <= 0 || target_h <= 0) return nullptr;
    std::string sig;
    uint8_t contrast = 5;
    std::string dname;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(mu_);
        sig = cached_signature_locked(book_path);
        if (is_known_missing_locked(book_path, sig)) return nullptr;
        contrast = contrast_level_;
        dname = disk_name(book_path, sig, target_w, target_h, preserve_aspect, contrast);
        dpath = cache_dir_ + "/" + dname;
    }

    auto cov = std::make_unique<CachedCover>();
    if (!decode_cover_pixels(book_path, target_w, target_h, preserve_aspect, contrast, *cov)) {
        std::lock_guard<std::mutex> lk(mu_);
        record_nocov_locked(book_path, sig);
        return nullptr;
    }
    init_dsc(*cov);
    // Perform slow FatFS disk cache write without holding CoverCache::mu_.
    const bool saved_disk = save_disk(dpath, *cov);

    std::lock_guard<std::mutex> lk(mu_);
    if (saved_disk) {
        ensure_disk_index_locked();
        disk_files_.insert(dname);
    }
    // Key with the decode-time contrast snapshot and handle concurrent inserts without UAF.
    std::string mem_key = make_mem_key(book_path, sig, target_w, target_h, preserve_aspect, contrast);
    if (auto existing = mem_.find(mem_key); existing != mem_.end()) {
        touch_lru_locked(mem_key);
        if (pinned_.insert(mem_key).second && existing->second.is_large && large_unpinned_count_ > 0) {
            --large_unpinned_count_;
        }
        return &existing->second.cov->dsc;
    }
    const lv_image_dsc_t* ptr = &cov->dsc;
    const bool is_large =
        static_cast<size_t>(cov->width) * static_cast<size_t>(cov->height) > 200000u;
    lru_.push_front(mem_key);
    mem_.emplace(mem_key, LruEntry{std::move(cov), lru_.begin(), is_large});
    pinned_.insert(mem_key);
    evict_if_needed_locked();
    return ptr;
}

}  // namespace avocado
