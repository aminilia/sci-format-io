#pragma once

#include "json_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace zarr {

enum class DataType {
    Int8,
    UInt8,
    Int16,
    UInt16,
    Int32,
    UInt32,
    Int64,
    UInt64,
    Float32,
    Float64
};

std::string dtype_name(DataType dt);
std::size_t dtype_size(DataType dt);
bool is_host_little_endian();

struct ArraySpec {
    std::string name;
    DataType dtype = DataType::Float64;
    std::vector<std::size_t> shape;
    std::vector<std::size_t> chunk_shape;
    std::vector<std::string> dimension_names;
    JsonValue fill_value = JsonValue::make_int(0);
    std::vector<std::uint8_t> fill_bytes;
    JsonValue attributes = JsonValue::make_object();
    bool use_gzip = false;
    int gzip_level = 5;
};

class ZarrV3Store {
public:
    explicit ZarrV3Store(std::filesystem::path root_path);

    void write_root_group(const JsonValue& attributes) const;
    void create_array(const ArraySpec& spec) const;
    void write_chunk(const ArraySpec& spec,
                     const std::vector<std::size_t>& chunk_indices,
                     const void* raw_data,
                     std::size_t byte_size) const;

    const std::filesystem::path& root() const { return root_; }

private:
    std::filesystem::path root_;
};

void fill_buffer_with_value(std::vector<std::uint8_t>& buffer,
                            const std::vector<std::uint8_t>& fill_bytes,
                            std::size_t num_elements);

} // namespace zarr
