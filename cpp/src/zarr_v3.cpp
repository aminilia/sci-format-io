#include "zarr_v3.hpp"

#include <cstring>
#include <fstream>
#include <stdexcept>
#include <utility>

#ifdef HAVE_ZLIB
#include <zlib.h>
#endif

namespace zarr {

std::string dtype_name(DataType dt) {
    switch (dt) {
        case DataType::Int8:    return "int8";
        case DataType::UInt8:   return "uint8";
        case DataType::Int16:   return "int16";
        case DataType::UInt16:  return "uint16";
        case DataType::Int32:   return "int32";
        case DataType::UInt32:  return "uint32";
        case DataType::Int64:   return "int64";
        case DataType::UInt64:  return "uint64";
        case DataType::Float32: return "float32";
        case DataType::Float64: return "float64";
    }
    throw std::runtime_error("Unknown DataType");
}

std::size_t dtype_size(DataType dt) {
    switch (dt) {
        case DataType::Int8:
        case DataType::UInt8:   return 1;
        case DataType::Int16:
        case DataType::UInt16:  return 2;
        case DataType::Int32:
        case DataType::UInt32:
        case DataType::Float32: return 4;
        case DataType::Int64:
        case DataType::UInt64:
        case DataType::Float64: return 8;
    }
    throw std::runtime_error("Unknown DataType");
}

bool is_host_little_endian() {
    const std::uint16_t val = 1;
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&val);
    return bytes[0] == 1;
}

#ifdef HAVE_ZLIB
static std::vector<std::uint8_t> compress_gzip(const void* data,
                                               std::size_t size,
                                               int level) {
    z_stream zs{};
    if (deflateInit2(&zs, level, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw std::runtime_error("zlib deflateInit2 failed");
    }

    zs.next_in = const_cast<Bytef*>(static_cast<const Bytef*>(data));
    zs.avail_in = static_cast<uInt>(size);

    std::vector<std::uint8_t> out;
    out.resize(deflateBound(&zs, static_cast<uLong>(size)) + 32);

    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(out.size());

    int ret = deflate(&zs, Z_FINISH);
    if (ret != Z_STREAM_END) {
        deflateEnd(&zs);
        throw std::runtime_error("zlib deflate failed with code " + std::to_string(ret));
    }

    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}
#endif

static void write_text_file(const std::filesystem::path& path, const std::string& text) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("Failed to open file for writing: " + path.string());
    }
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    ofs.put('\n');
    if (!ofs) {
        throw std::runtime_error("Failed while writing file: " + path.string());
    }
}

ZarrV3Store::ZarrV3Store(std::filesystem::path root_path)
    : root_(std::move(root_path)) {}

void ZarrV3Store::write_root_group(const JsonValue& attributes) const {
    std::filesystem::create_directories(root_);

    JsonValue meta = JsonValue::make_object();
    meta.set("zarr_format", JsonValue::make_int(3));
    meta.set("node_type", JsonValue::make_string("group"));
    meta.set("attributes", attributes);

    write_text_file(root_ / "zarr.json", meta.dump(2));
}

void ZarrV3Store::create_array(const ArraySpec& spec) const {
    const auto arr_dir = root_ / spec.name;
    std::filesystem::create_directories(arr_dir);

    JsonValue meta = JsonValue::make_object();
    meta.set("zarr_format", JsonValue::make_int(3));
    meta.set("node_type", JsonValue::make_string("array"));

    JsonValue shape_arr = JsonValue::make_array();
    for (std::size_t s : spec.shape) {
        shape_arr.push_back(JsonValue::make_uint(s));
    }
    meta.set("shape", std::move(shape_arr));

    meta.set("data_type", JsonValue::make_string(dtype_name(spec.dtype)));

    JsonValue chunk_shape_arr = JsonValue::make_array();
    for (std::size_t cs : spec.chunk_shape) {
        chunk_shape_arr.push_back(JsonValue::make_uint(cs));
    }
    JsonValue chunk_grid_cfg = JsonValue::make_object();
    chunk_grid_cfg.set("chunk_shape", std::move(chunk_shape_arr));
    JsonValue chunk_grid = JsonValue::make_object();
    chunk_grid.set("name", JsonValue::make_string("regular"));
    chunk_grid.set("configuration", std::move(chunk_grid_cfg));
    meta.set("chunk_grid", std::move(chunk_grid));

    JsonValue key_cfg = JsonValue::make_object();
    key_cfg.set("separator", JsonValue::make_string("/"));
    JsonValue key_enc = JsonValue::make_object();
    key_enc.set("name", JsonValue::make_string("default"));
    key_enc.set("configuration", std::move(key_cfg));
    meta.set("chunk_key_encoding", std::move(key_enc));

    meta.set("fill_value", spec.fill_value);

    JsonValue codecs = JsonValue::make_array();
    JsonValue bytes_codec = JsonValue::make_object();
    bytes_codec.set("name", JsonValue::make_string("bytes"));
    if (dtype_size(spec.dtype) > 1) {
        JsonValue bytes_cfg = JsonValue::make_object();
        bytes_cfg.set("endian", JsonValue::make_string(is_host_little_endian() ? "little" : "big"));
        bytes_codec.set("configuration", std::move(bytes_cfg));
    }
    codecs.push_back(std::move(bytes_codec));

    if (spec.use_gzip) {
#ifdef HAVE_ZLIB
        JsonValue gzip_cfg = JsonValue::make_object();
        gzip_cfg.set("level", JsonValue::make_int(spec.gzip_level));
        JsonValue gzip_codec = JsonValue::make_object();
        gzip_codec.set("name", JsonValue::make_string("gzip"));
        gzip_codec.set("configuration", std::move(gzip_cfg));
        codecs.push_back(std::move(gzip_codec));
#else
        throw std::runtime_error("gzip codec requested, but binary was built without zlib support");
#endif
    }
    meta.set("codecs", std::move(codecs));

    if (!spec.dimension_names.empty() || spec.shape.empty()) {
        JsonValue dim_names = JsonValue::make_array();
        for (const auto& d : spec.dimension_names) {
            dim_names.push_back(JsonValue::make_string(d));
        }
        meta.set("dimension_names", std::move(dim_names));
    }

    meta.set("attributes", spec.attributes);

    write_text_file(arr_dir / "zarr.json", meta.dump(2));
}

void ZarrV3Store::write_chunk(const ArraySpec& spec,
                              const std::vector<std::size_t>& chunk_indices,
                              const void* raw_data,
                              std::size_t byte_size) const {
    std::filesystem::path chunk_path = root_ / spec.name / "c";
    for (std::size_t idx : chunk_indices) {
        chunk_path /= std::to_string(idx);
    }

    if (chunk_path.has_parent_path() && !std::filesystem::exists(chunk_path.parent_path())) {
        std::filesystem::create_directories(chunk_path.parent_path());
    }

    std::ofstream ofs(chunk_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        throw std::runtime_error("Failed to open chunk file: " + chunk_path.string());
    }

    if (spec.use_gzip) {
#ifdef HAVE_ZLIB
        auto compressed = compress_gzip(raw_data, byte_size, spec.gzip_level);
        ofs.write(reinterpret_cast<const char*>(compressed.data()),
                  static_cast<std::streamsize>(compressed.size()));
#else
        throw std::runtime_error("gzip codec requested, but binary was built without zlib support");
#endif
    } else {
        ofs.write(static_cast<const char*>(raw_data),
                  static_cast<std::streamsize>(byte_size));
    }

    if (!ofs) {
        throw std::runtime_error("Failed writing chunk file: " + chunk_path.string());
    }
}

void fill_buffer_with_value(std::vector<std::uint8_t>& buffer,
                            const std::vector<std::uint8_t>& fill_bytes,
                            std::size_t num_elements) {
    const std::size_t elem_size = fill_bytes.size();
    buffer.resize(num_elements * elem_size);
    for (std::size_t i = 0; i < num_elements; ++i) {
        std::memcpy(buffer.data() + i * elem_size, fill_bytes.data(), elem_size);
    }
}

} // namespace zarr
