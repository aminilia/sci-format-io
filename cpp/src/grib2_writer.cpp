#include "grib2_writer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

#ifdef HAVE_AEC
#include <libaec.h>
#endif

#ifdef HAVE_PNG
#include <png.h>
#endif

#ifdef HAVE_OPENJPEG
#include <openjpeg.h>
#endif

namespace grib2 {

namespace {

void put_u8(std::vector<std::uint8_t>& buf, std::uint8_t v) {
    buf.push_back(v);
}

void put_u16_be(std::vector<std::uint8_t>& buf, std::uint16_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void put_u32_be(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void put_u64_be(std::vector<std::uint8_t>& buf, std::uint64_t v) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        buf.push_back(static_cast<std::uint8_t>((v >> shift) & 0xFFu));
    }
}

// WMO GRIB2 signed integers use sign-magnitude encoding (MSB = sign bit).
void put_grib_i16_be(std::vector<std::uint8_t>& buf, std::int16_t v) {
    std::uint16_t enc = (v < 0)
                            ? static_cast<std::uint16_t>(0x8000u | static_cast<std::uint16_t>(-v))
                            : static_cast<std::uint16_t>(v);
    put_u16_be(buf, enc);
}

void put_grib_i32_be(std::vector<std::uint8_t>& buf, std::int32_t v) {
    std::uint32_t enc = (v < 0)
                            ? static_cast<std::uint32_t>(0x80000000u | static_cast<std::uint32_t>(-static_cast<std::int64_t>(v)))
                            : static_cast<std::uint32_t>(v);
    put_u32_be(buf, enc);
}

void put_f32_be(std::vector<std::uint8_t>& buf, float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    put_u32_be(buf, bits);
}

double normalize_lon_360(double lon) {
    double r = std::fmod(lon, 360.0);
    if (r < 0.0) r += 360.0;
    return r;
}

std::int32_t deg_to_microdeg_signed(double deg) {
    return static_cast<std::int32_t>(std::llround(deg * 1.0e6));
}

std::uint32_t deg_to_microdeg_unsigned(double deg) {
    return static_cast<std::uint32_t>(std::llround(std::fabs(deg) * 1.0e6));
}

class BitWriter {
public:
    explicit BitWriter(std::size_t expected_bytes) {
        bytes_.reserve(expected_bytes);
    }

    void write_bits(std::uint32_t value, std::uint8_t nbits) {
        for (int b = static_cast<int>(nbits) - 1; b >= 0; --b) {
            cur_ = static_cast<std::uint8_t>((cur_ << 1) | ((value >> b) & 1u));
            ++bit_count_;
            if (bit_count_ == 8) {
                bytes_.push_back(cur_);
                cur_ = 0;
                bit_count_ = 0;
            }
        }
    }

    std::vector<std::uint8_t> finish() {
        if (bit_count_ > 0) {
            cur_ = static_cast<std::uint8_t>(cur_ << (8 - bit_count_));
            bytes_.push_back(cur_);
            cur_ = 0;
            bit_count_ = 0;
        }
        return std::move(bytes_);
    }

private:
    std::vector<std::uint8_t> bytes_;
    std::uint8_t cur_ = 0;
    int bit_count_ = 0;
};

#ifdef HAVE_AEC
std::vector<std::uint8_t> encode_ccsds(const std::vector<std::uint32_t>& qvals,
                                       std::uint8_t bpv,
                                       std::uint8_t flags,
                                       std::uint8_t block_size,
                                       std::uint16_t rsi) {
    const std::size_t sample_bytes = (bpv <= 8) ? 1 : ((bpv <= 16) ? 2 : 3);
    std::vector<std::uint8_t> in_buf(qvals.size() * sample_bytes);

    if (sample_bytes == 1) {
        for (std::size_t i = 0; i < qvals.size(); ++i) {
            in_buf[i] = static_cast<std::uint8_t>(qvals[i] & 0xFFu);
        }
    } else if (sample_bytes == 2) {
        for (std::size_t i = 0; i < qvals.size(); ++i) {
            in_buf[2 * i]     = static_cast<std::uint8_t>((qvals[i] >> 8) & 0xFFu);
            in_buf[2 * i + 1] = static_cast<std::uint8_t>(qvals[i] & 0xFFu);
        }
    } else {
        for (std::size_t i = 0; i < qvals.size(); ++i) {
            in_buf[3 * i]     = static_cast<std::uint8_t>((qvals[i] >> 16) & 0xFFu);
            in_buf[3 * i + 1] = static_cast<std::uint8_t>((qvals[i] >> 8) & 0xFFu);
            in_buf[3 * i + 2] = static_cast<std::uint8_t>(qvals[i] & 0xFFu);
        }
    }

    // Worst-case compressed buffer (uncompressed + overhead)
    std::vector<std::uint8_t> out_buf(in_buf.size() * 2 + 1024);

    aec_stream strm{};
    strm.bits_per_sample = bpv;
    strm.block_size = block_size;
    strm.rsi = rsi;
    strm.flags = flags;
    strm.next_in = in_buf.data();
    strm.avail_in = in_buf.size();
    strm.next_out = out_buf.data();
    strm.avail_out = out_buf.size();

    if (aec_buffer_encode(&strm) != AEC_OK) {
        throw std::runtime_error("libaec aec_buffer_encode failed");
    }

    out_buf.resize(strm.total_out);
    return out_buf;
}
#endif

#ifdef HAVE_PNG
void png_write_cb(png_structp png_ptr, png_bytep data, png_size_t length) {
    auto* vec = static_cast<std::vector<std::uint8_t>*>(png_get_io_ptr(png_ptr));
    vec->insert(vec->end(), data, data + length);
}

void png_flush_cb(png_structp) {}

std::vector<std::uint8_t> encode_png(const std::vector<std::uint32_t>& qvals,
                                     std::uint32_t width,
                                     std::uint32_t height,
                                     std::uint8_t bpv) {
    const int color_type = (bpv <= 16) ? PNG_COLOR_TYPE_GRAY : PNG_COLOR_TYPE_RGB;
    const int bit_depth = (bpv <= 8) ? 8 : ((bpv <= 16) ? 16 : 8);
    const std::size_t bytes_per_pixel = (bpv <= 8) ? 1 : ((bpv <= 16) ? 2 : 3);

    std::vector<std::uint8_t> raw(static_cast<std::size_t>(width) * height * bytes_per_pixel);
    if (bytes_per_pixel == 1) {
        for (std::size_t i = 0; i < qvals.size(); ++i) {
            raw[i] = static_cast<std::uint8_t>(qvals[i] & 0xFFu);
        }
    } else if (bytes_per_pixel == 2) {
        for (std::size_t i = 0; i < qvals.size(); ++i) {
            raw[2 * i]     = static_cast<std::uint8_t>((qvals[i] >> 8) & 0xFFu);
            raw[2 * i + 1] = static_cast<std::uint8_t>(qvals[i] & 0xFFu);
        }
    } else {
        for (std::size_t i = 0; i < qvals.size(); ++i) {
            raw[3 * i]     = static_cast<std::uint8_t>((qvals[i] >> 16) & 0xFFu);
            raw[3 * i + 1] = static_cast<std::uint8_t>((qvals[i] >> 8) & 0xFFu);
            raw[3 * i + 2] = static_cast<std::uint8_t>(qvals[i] & 0xFFu);
        }
    }

    png_structp png_ptr = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png_ptr) throw std::runtime_error("png_create_write_struct failed");
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) {
        png_destroy_write_struct(&png_ptr, nullptr);
        throw std::runtime_error("png_create_info_struct failed");
    }

    std::vector<std::uint8_t> out;
    if (setjmp(png_jmpbuf(png_ptr))) {
        png_destroy_write_struct(&png_ptr, &info_ptr);
        throw std::runtime_error("libpng encoding error");
    }

    png_set_write_fn(png_ptr, &out, png_write_cb, png_flush_cb);
    png_set_IHDR(png_ptr, info_ptr, width, height, bit_depth, color_type,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);

    std::vector<png_bytep> rows(height);
    const std::size_t row_stride = static_cast<std::size_t>(width) * bytes_per_pixel;
    for (std::uint32_t y = 0; y < height; ++y) {
        rows[y] = raw.data() + static_cast<std::size_t>(y) * row_stride;
    }

    png_set_rows(png_ptr, info_ptr, rows.data());
    png_write_png(png_ptr, info_ptr, PNG_TRANSFORM_IDENTITY, nullptr);
    png_destroy_write_struct(&png_ptr, &info_ptr);
    return out;
}
#endif

#ifdef HAVE_OPENJPEG
struct OpjMemBuf {
    std::vector<std::uint8_t> data;
    std::size_t pos = 0;
};

OPJ_SIZE_T opj_write_cb(void* p_buffer, OPJ_SIZE_T p_nb_bytes, void* p_user_data) {
    auto* mem = static_cast<OpjMemBuf*>(p_user_data);
    const auto* src = static_cast<const std::uint8_t*>(p_buffer);
    if (mem->pos + p_nb_bytes > mem->data.size()) {
        mem->data.resize(mem->pos + p_nb_bytes);
    }
    std::memcpy(mem->data.data() + mem->pos, src, p_nb_bytes);
    mem->pos += p_nb_bytes;
    return p_nb_bytes;
}

OPJ_OFF_T opj_skip_cb(OPJ_OFF_T p_nb_bytes, void* p_user_data) {
    auto* mem = static_cast<OpjMemBuf*>(p_user_data);
    if (p_nb_bytes < 0 && static_cast<std::size_t>(-p_nb_bytes) > mem->pos) return -1;
    mem->pos = static_cast<std::size_t>(static_cast<OPJ_OFF_T>(mem->pos) + p_nb_bytes);
    if (mem->pos > mem->data.size()) mem->data.resize(mem->pos, 0);
    return p_nb_bytes;
}

OPJ_BOOL opj_seek_cb(OPJ_OFF_T p_nb_bytes, void* p_user_data) {
    auto* mem = static_cast<OpjMemBuf*>(p_user_data);
    if (p_nb_bytes < 0) return OPJ_FALSE;
    mem->pos = static_cast<std::size_t>(p_nb_bytes);
    if (mem->pos > mem->data.size()) mem->data.resize(mem->pos, 0);
    return OPJ_TRUE;
}

std::vector<std::uint8_t> encode_jpeg2000(const std::vector<std::uint32_t>& qvals,
                                          std::uint32_t width,
                                          std::uint32_t height,
                                          std::uint8_t bpv) {
    opj_cparameters_t params;
    opj_set_default_encoder_parameters(&params);
    params.tcp_numlayers = 1;
    params.tcp_rates[0] = 0.0f; // Lossless
    params.cp_disto_alloc = 1;
    params.irreversible = 0;    // 5-3 reversible wavelet
    params.numresolution = (width < 32 || height < 32) ? 1 : 6;

    opj_image_cmptparm_t cmpt{};
    cmpt.dx = 1;
    cmpt.dy = 1;
    cmpt.w = width;
    cmpt.h = height;
    cmpt.x0 = 0;
    cmpt.y0 = 0;
    cmpt.prec = bpv;
    cmpt.sgnd = 0;

    opj_image_t* image = opj_image_create(1, &cmpt, OPJ_CLRSPC_GRAY);
    if (!image) throw std::runtime_error("opj_image_create failed");
    image->x0 = 0;
    image->y0 = 0;
    image->x1 = width;
    image->y1 = height;

    for (std::size_t i = 0; i < qvals.size(); ++i) {
        image->comps[0].data[i] = static_cast<OPJ_INT32>(qvals[i]);
    }

    opj_codec_t* codec = opj_create_compress(OPJ_CODEC_J2K);
    if (!codec) {
        opj_image_destroy(image);
        throw std::runtime_error("opj_create_compress failed");
    }

    if (!opj_setup_encoder(codec, &params, image)) {
        opj_destroy_codec(codec);
        opj_image_destroy(image);
        throw std::runtime_error("opj_setup_encoder failed");
    }

    OpjMemBuf mem;
    mem.data.reserve(qvals.size() * 2);

    opj_stream_t* stream = opj_stream_default_create(OPJ_FALSE);
    opj_stream_set_user_data(stream, &mem, nullptr);
    opj_stream_set_write_function(stream, opj_write_cb);
    opj_stream_set_skip_function(stream, opj_skip_cb);
    opj_stream_set_seek_function(stream, opj_seek_cb);

    bool ok = opj_start_compress(codec, image, stream) &&
              opj_encode(codec, stream) &&
              opj_end_compress(codec, stream);

    opj_stream_destroy(stream);
    opj_destroy_codec(codec);
    opj_image_destroy(image);

    if (!ok) {
        throw std::runtime_error("OpenJPEG lossless J2K encoding failed");
    }
    return mem.data;
}
#endif

} // namespace

Grib2Writer::Grib2Writer(const std::string& path)
    : ofs_(path, std::ios::binary | std::ios::trunc) {
    if (!ofs_) {
        throw std::runtime_error("Failed to open GRIB2 output file: " + path);
    }
}

void Grib2Writer::write_message(const GridDef& grid,
                                const ProductMeta& meta,
                                const std::vector<double>& values,
                                bool has_fill,
                                double fill_value) {
    const std::size_t npts = static_cast<std::size_t>(grid.ni) * static_cast<std::size_t>(grid.nj);
    if (values.size() != npts) {
        throw std::runtime_error("GRIB2 field size does not match ni * nj");
    }
    if (meta.bits_per_value < 1 || meta.bits_per_value > 24) {
        throw std::runtime_error("GRIB2 bits_per_value must be in [1, 24]");
    }

    // Identify valid vs missing points and find min/max
    std::vector<std::uint8_t> valid_mask(npts, 1);
    std::size_t n_valid = 0;
    double min_val = std::numeric_limits<double>::infinity();
    double max_val = -std::numeric_limits<double>::infinity();

    for (std::size_t i = 0; i < npts; ++i) {
        const double v = values[i];
        const bool is_missing = std::isnan(v) || (has_fill && v == fill_value);
        if (is_missing) {
            valid_mask[i] = 0;
        } else {
            ++n_valid;
            if (v < min_val) min_val = v;
            if (v > max_val) max_val = v;
        }
    }

    const bool use_bitmap = (n_valid < npts);

    // Reference value R and binary scale factor E: Y = (R + X * 2^E) / 10^D with D = 0
    float ref_val = (n_valid > 0) ? static_cast<float>(min_val) : 0.0f;
    if (n_valid > 0 && static_cast<double>(ref_val) > min_val) {
        ref_val = std::nextafter(ref_val, -std::numeric_limits<float>::infinity());
    }

    const double span = (n_valid > 0) ? (max_val - static_cast<double>(ref_val)) : 0.0;
    std::int16_t binary_scale = 0;
    const std::int16_t decimal_scale = 0;
    std::uint8_t bpv = meta.bits_per_value;

    // For PNG, GRIB2 requires bpv to be 8, 16, or 24
    if (meta.packing == PackingType::PNG && bpv != 8 && bpv != 16 && bpv != 24) {
        bpv = (bpv < 8) ? 8 : ((bpv < 16) ? 16 : 24);
    }

    std::vector<std::uint32_t> qvals;
    if (n_valid == 0 || span <= 0.0) {
        bpv = 0;
        binary_scale = 0;
    } else {
        const std::uint32_t max_int = (1u << bpv) - 1u;
        const double raw_e = std::ceil(std::log2(span / static_cast<double>(max_int)));
        const int clamped_e = std::max(-126, std::min(126, static_cast<int>(raw_e)));
        binary_scale = static_cast<std::int16_t>(clamped_e);
        const double inv_scale = std::ldexp(1.0, -clamped_e);

        qvals.reserve(n_valid);
        for (std::size_t i = 0; i < npts; ++i) {
            if (!valid_mask[i]) continue;
            double scaled = (values[i] - static_cast<double>(ref_val)) * inv_scale;
            long long q = std::llround(scaled);
            if (q < 0) q = 0;
            if (q > static_cast<long long>(max_int)) q = static_cast<long long>(max_int);
            qvals.push_back(static_cast<std::uint32_t>(q));
        }
    }

    // Encode Section 7 payload according to selected compression template
    std::vector<std::uint8_t> packed_data;
    constexpr std::uint8_t kCcsdsFlags = 14;       // AEC_DATA_3BYTE | AEC_DATA_MSB | AEC_DATA_PREPROCESS
    constexpr std::uint8_t kCcsdsBlockSize = 32;
    constexpr std::uint16_t kCcsdsRsi = 128;

    const std::uint32_t img_w = use_bitmap ? static_cast<std::uint32_t>(n_valid) : grid.ni;
    const std::uint32_t img_h = use_bitmap ? 1u : grid.nj;

    if (bpv > 0) {
        switch (meta.packing) {
            case PackingType::Simple: {
                BitWriter bw((n_valid * bpv + 7) / 8);
                for (std::uint32_t q : qvals) bw.write_bits(q, bpv);
                packed_data = bw.finish();
                break;
            }
            case PackingType::CCSDS: {
#ifdef HAVE_AEC
                packed_data = encode_ccsds(qvals, bpv, kCcsdsFlags, kCcsdsBlockSize, kCcsdsRsi);
#else
                throw std::runtime_error("CCSDS packing requested, but binary was built without libaec");
#endif
                break;
            }
            case PackingType::PNG: {
#ifdef HAVE_PNG
                packed_data = encode_png(qvals, img_w, img_h, bpv);
#else
                throw std::runtime_error("PNG packing requested, but binary was built without libpng");
#endif
                break;
            }
            case PackingType::JPEG2000: {
#ifdef HAVE_OPENJPEG
                packed_data = encode_jpeg2000(qvals, img_w, img_h, bpv);
#else
                throw std::runtime_error("JPEG 2000 packing requested, but binary was built without libopenjp2");
#endif
                break;
            }
        }
    }

    // Build Section 6 (Bitmap)
    std::vector<std::uint8_t> sec6;
    if (!use_bitmap) {
        put_u32_be(sec6, 6);
        put_u8(sec6, 6);
        put_u8(sec6, 255);
    } else {
        BitWriter bmap((npts + 7) / 8);
        for (std::size_t i = 0; i < npts; ++i) bmap.write_bits(valid_mask[i], 1);
        auto bmap_bytes = bmap.finish();
        put_u32_be(sec6, static_cast<std::uint32_t>(6 + bmap_bytes.size()));
        put_u8(sec6, 6);
        put_u8(sec6, 0);
        sec6.insert(sec6.end(), bmap_bytes.begin(), bmap_bytes.end());
    }

    // Build Section 1 (Identification, 21 bytes)
    std::vector<std::uint8_t> sec1;
    sec1.reserve(21);
    put_u32_be(sec1, 21);
    put_u8(sec1, 1);
    put_u16_be(sec1, 7);
    put_u16_be(sec1, 0);
    put_u8(sec1, 2);
    put_u8(sec1, 1);
    put_u8(sec1, 1);
    put_u16_be(sec1, meta.year);
    put_u8(sec1, meta.month);
    put_u8(sec1, meta.day);
    put_u8(sec1, meta.hour);
    put_u8(sec1, meta.minute);
    put_u8(sec1, meta.second);
    put_u8(sec1, 0);
    put_u8(sec1, 1);

    // Build Section 3 (Grid Definition, Template 3.0 Lat/Lon, 72 bytes)
    std::vector<std::uint8_t> sec3;
    sec3.reserve(72);
    put_u32_be(sec3, 72);
    put_u8(sec3, 3);
    put_u8(sec3, 0);
    put_u32_be(sec3, static_cast<std::uint32_t>(npts));
    put_u8(sec3, 0);
    put_u8(sec3, 0);
    put_u16_be(sec3, 0);
    put_u8(sec3, 6);
    put_u8(sec3, 0); put_u32_be(sec3, 0);
    put_u8(sec3, 0); put_u32_be(sec3, 0);
    put_u8(sec3, 0); put_u32_be(sec3, 0);
    put_u32_be(sec3, grid.ni);
    put_u32_be(sec3, grid.nj);
    put_u32_be(sec3, 0);
    put_u32_be(sec3, 0);
    put_grib_i32_be(sec3, deg_to_microdeg_signed(grid.la1));
    put_u32_be(sec3, deg_to_microdeg_unsigned(normalize_lon_360(grid.lo1)));
    put_u8(sec3, 0x30);
    put_grib_i32_be(sec3, deg_to_microdeg_signed(grid.la2));
    put_u32_be(sec3, deg_to_microdeg_unsigned(normalize_lon_360(grid.lo2)));
    put_u32_be(sec3, deg_to_microdeg_unsigned(grid.di));
    put_u32_be(sec3, deg_to_microdeg_unsigned(grid.dj));
    put_u8(sec3, grid.scan_pos_j ? 0x40 : 0x00);

    // Build Section 4 (Product Definition, Template 4.0, 34 bytes)
    std::vector<std::uint8_t> sec4;
    sec4.reserve(34);
    put_u32_be(sec4, 34);
    put_u8(sec4, 4);
    put_u16_be(sec4, 0);
    put_u16_be(sec4, 0);
    put_u8(sec4, meta.param_category);
    put_u8(sec4, meta.param_number);
    put_u8(sec4, 2);
    put_u8(sec4, 0);
    put_u8(sec4, 0);
    put_u16_be(sec4, 0);
    put_u8(sec4, 0);
    put_u8(sec4, 1);
    put_u32_be(sec4, meta.forecast_hours);
    put_u8(sec4, meta.surface_type);
    put_u8(sec4, 0);
    put_u32_be(sec4, 0);
    put_u8(sec4, 255);
    put_u8(sec4, 0);
    put_u32_be(sec4, 0);

    // Build Section 5 (Data Representation: Template 5.0 / 5.40 / 5.41 / 5.42)
    std::vector<std::uint8_t> sec5;
    std::uint16_t tmpl = 0;
    std::uint32_t sec5_len = 21;
    if (meta.packing == PackingType::JPEG2000) {
        tmpl = 40;
        sec5_len = 23;
    } else if (meta.packing == PackingType::PNG) {
        tmpl = 41;
        sec5_len = 21;
    } else if (meta.packing == PackingType::CCSDS) {
        tmpl = 42;
        sec5_len = 25;
    }
    sec5.reserve(sec5_len);
    put_u32_be(sec5, sec5_len);
    put_u8(sec5, 5);
    put_u32_be(sec5, static_cast<std::uint32_t>(n_valid));
    put_u16_be(sec5, tmpl);
    put_f32_be(sec5, ref_val);
    put_grib_i16_be(sec5, binary_scale);
    put_grib_i16_be(sec5, decimal_scale);
    put_u8(sec5, bpv);
    put_u8(sec5, 0); // Original field values: Floating point

    if (meta.packing == PackingType::JPEG2000) {
        put_u8(sec5, 0);   // Lossless JPEG 2000
        put_u8(sec5, 255); // Target compression ratio: Missing (lossless)
    } else if (meta.packing == PackingType::CCSDS) {
        put_u8(sec5, kCcsdsFlags);
        put_u8(sec5, kCcsdsBlockSize);
        put_u16_be(sec5, kCcsdsRsi);
    }

    // Build Section 7 (Data Section)
    std::vector<std::uint8_t> sec7;
    sec7.reserve(5 + packed_data.size());
    put_u32_be(sec7, static_cast<std::uint32_t>(5 + packed_data.size()));
    put_u8(sec7, 7);
    sec7.insert(sec7.end(), packed_data.begin(), packed_data.end());

    // Section 0 (Indicator, 16 bytes) + Section 8 (End, 4 bytes)
    const std::uint64_t total_len =
        16 + sec1.size() + sec3.size() + sec4.size() + sec5.size() + sec6.size() + sec7.size() + 4;

    std::vector<std::uint8_t> sec0;
    sec0.reserve(16);
    put_u8(sec0, 'G'); put_u8(sec0, 'R'); put_u8(sec0, 'I'); put_u8(sec0, 'B');
    put_u8(sec0, 0);   put_u8(sec0, 0);
    put_u8(sec0, meta.discipline);
    put_u8(sec0, 2);
    put_u64_be(sec0, total_len);

    const char sec8[4] = {'7', '7', '7', '7'};

    auto write_vec = [&](const std::vector<std::uint8_t>& v) {
        ofs_.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size()));
    };

    write_vec(sec0);
    write_vec(sec1);
    write_vec(sec3);
    write_vec(sec4);
    write_vec(sec5);
    write_vec(sec6);
    write_vec(sec7);
    ofs_.write(sec8, 4);

    if (!ofs_) {
        throw std::runtime_error("Failed writing GRIB2 message");
    }

    ++msg_count_;
    total_bytes_ += total_len;
}

} // namespace grib2
