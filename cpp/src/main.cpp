#include "json_writer.hpp"
#include "zarr_v3.hpp"

#include <netcdf.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef HAVE_OPENMP
#include <omp.h>
#endif

namespace {

void check_nc(int status, const std::string& context) {
    if (status != NC_NOERR) {
        throw std::runtime_error(context + ": " + nc_strerror(status));
    }
}

bool map_nc_type(nc_type xtype, zarr::DataType& out) {
    switch (xtype) {
        case NC_BYTE:   out = zarr::DataType::Int8;    return true;
        case NC_UBYTE:  out = zarr::DataType::UInt8;   return true;
        case NC_CHAR:   out = zarr::DataType::UInt8;   return true;
        case NC_SHORT:  out = zarr::DataType::Int16;   return true;
        case NC_USHORT: out = zarr::DataType::UInt16;  return true;
        case NC_INT:    out = zarr::DataType::Int32;   return true;
        case NC_UINT:   out = zarr::DataType::UInt32;  return true;
        case NC_INT64:  out = zarr::DataType::Int64;   return true;
        case NC_UINT64: out = zarr::DataType::UInt64;  return true;
        case NC_FLOAT:  out = zarr::DataType::Float32; return true;
        case NC_DOUBLE: out = zarr::DataType::Float64; return true;
        default:        return false;
    }
}

template <typename T>
zarr::JsonValue read_numeric_att(int ncid, int varid, const char* name, std::size_t len, bool is_unsigned, bool is_float) {
    std::vector<T> vals(len);
    int status = NC_NOERR;
    if constexpr (std::is_same_v<T, signed char>) {
        status = nc_get_att_schar(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, unsigned char>) {
        status = nc_get_att_uchar(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, short>) {
        status = nc_get_att_short(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, unsigned short>) {
        status = nc_get_att_ushort(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, int>) {
        status = nc_get_att_int(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, unsigned int>) {
        status = nc_get_att_uint(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, long long>) {
        status = nc_get_att_longlong(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, unsigned long long>) {
        status = nc_get_att_ulonglong(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, float>) {
        status = nc_get_att_float(ncid, varid, name, vals.data());
    } else if constexpr (std::is_same_v<T, double>) {
        status = nc_get_att_double(ncid, varid, name, vals.data());
    }
    check_nc(status, std::string("nc_get_att(") + name + ")");

    auto to_json = [&](T v) -> zarr::JsonValue {
        if (is_float) return zarr::JsonValue::make_double(static_cast<double>(v));
        if (is_unsigned) return zarr::JsonValue::make_uint(static_cast<std::uint64_t>(v));
        return zarr::JsonValue::make_int(static_cast<std::int64_t>(v));
    };

    if (len == 1) {
        return to_json(vals[0]);
    }
    zarr::JsonValue arr = zarr::JsonValue::make_array();
    for (T v : vals) {
        arr.push_back(to_json(v));
    }
    return arr;
}

zarr::JsonValue read_attributes(int ncid, int varid, bool skip_fill_value) {
    int natts = 0;
    if (varid == NC_GLOBAL) {
        check_nc(nc_inq_natts(ncid, &natts), "nc_inq_natts");
    } else {
        check_nc(nc_inq_varnatts(ncid, varid, &natts), "nc_inq_varnatts");
    }

    zarr::JsonValue obj = zarr::JsonValue::make_object();
    for (int i = 0; i < natts; ++i) {
        char att_name[NC_MAX_NAME + 1] = {};
        check_nc(nc_inq_attname(ncid, varid, i, att_name), "nc_inq_attname");
        if (skip_fill_value && std::strcmp(att_name, "_FillValue") == 0) {
            continue;
        }

        nc_type att_type = 0;
        std::size_t att_len = 0;
        check_nc(nc_inq_att(ncid, varid, att_name, &att_type, &att_len), "nc_inq_att");

        if (att_len == 0) {
            obj.set(att_name, zarr::JsonValue::make_string(""));
            continue;
        }

        switch (att_type) {
            case NC_CHAR: {
                std::string s(att_len, '\0');
                check_nc(nc_get_att_text(ncid, varid, att_name, s.data()), "nc_get_att_text");
                while (!s.empty() && s.back() == '\0') s.pop_back();
                obj.set(att_name, zarr::JsonValue::make_string(std::move(s)));
                break;
            }
            case NC_STRING: {
                std::vector<char*> strs(att_len, nullptr);
                check_nc(nc_get_att_string(ncid, varid, att_name, strs.data()), "nc_get_att_string");
                if (att_len == 1) {
                    obj.set(att_name, zarr::JsonValue::make_string(strs[0] ? strs[0] : ""));
                } else {
                    zarr::JsonValue arr = zarr::JsonValue::make_array();
                    for (char* p : strs) arr.push_back(zarr::JsonValue::make_string(p ? p : ""));
                    obj.set(att_name, std::move(arr));
                }
                nc_free_string(att_len, strs.data());
                break;
            }
            case NC_BYTE:
                obj.set(att_name, read_numeric_att<signed char>(ncid, varid, att_name, att_len, false, false));
                break;
            case NC_UBYTE:
                obj.set(att_name, read_numeric_att<unsigned char>(ncid, varid, att_name, att_len, true, false));
                break;
            case NC_SHORT:
                obj.set(att_name, read_numeric_att<short>(ncid, varid, att_name, att_len, false, false));
                break;
            case NC_USHORT:
                obj.set(att_name, read_numeric_att<unsigned short>(ncid, varid, att_name, att_len, true, false));
                break;
            case NC_INT:
                obj.set(att_name, read_numeric_att<int>(ncid, varid, att_name, att_len, false, false));
                break;
            case NC_UINT:
                obj.set(att_name, read_numeric_att<unsigned int>(ncid, varid, att_name, att_len, true, false));
                break;
            case NC_INT64:
                obj.set(att_name, read_numeric_att<long long>(ncid, varid, att_name, att_len, false, false));
                break;
            case NC_UINT64:
                obj.set(att_name, read_numeric_att<unsigned long long>(ncid, varid, att_name, att_len, true, false));
                break;
            case NC_FLOAT:
                obj.set(att_name, read_numeric_att<float>(ncid, varid, att_name, att_len, false, true));
                break;
            case NC_DOUBLE:
                obj.set(att_name, read_numeric_att<double>(ncid, varid, att_name, att_len, false, true));
                break;
            default:
                break;
        }
    }
    return obj;
}

template <typename T>
void set_fill_from_typed(T val, zarr::ArraySpec& spec, bool is_unsigned, bool is_float) {
    spec.fill_bytes.resize(sizeof(T));
    std::memcpy(spec.fill_bytes.data(), &val, sizeof(T));
    if (is_float) {
        spec.fill_value = zarr::JsonValue::make_double(static_cast<double>(val));
    } else if (is_unsigned) {
        spec.fill_value = zarr::JsonValue::make_uint(static_cast<std::uint64_t>(val));
    } else {
        spec.fill_value = zarr::JsonValue::make_int(static_cast<std::int64_t>(val));
    }
}

void populate_fill_value(int ncid, int varid, zarr::ArraySpec& spec) {
    nc_type att_type = 0;
    std::size_t att_len = 0;
    const bool has_fill = (nc_inq_att(ncid, varid, "_FillValue", &att_type, &att_len) == NC_NOERR && att_len == 1);

    switch (spec.dtype) {
        case zarr::DataType::Int8: {
            signed char v = 0;
            if (has_fill) check_nc(nc_get_att_schar(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, false, false);
            break;
        }
        case zarr::DataType::UInt8: {
            unsigned char v = 0;
            if (has_fill) check_nc(nc_get_att_uchar(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, true, false);
            break;
        }
        case zarr::DataType::Int16: {
            short v = 0;
            if (has_fill) check_nc(nc_get_att_short(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, false, false);
            break;
        }
        case zarr::DataType::UInt16: {
            unsigned short v = 0;
            if (has_fill) check_nc(nc_get_att_ushort(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, true, false);
            break;
        }
        case zarr::DataType::Int32: {
            int v = 0;
            if (has_fill) check_nc(nc_get_att_int(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, false, false);
            break;
        }
        case zarr::DataType::UInt32: {
            unsigned int v = 0;
            if (has_fill) check_nc(nc_get_att_uint(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, true, false);
            break;
        }
        case zarr::DataType::Int64: {
            long long v = 0;
            if (has_fill) check_nc(nc_get_att_longlong(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, false, false);
            break;
        }
        case zarr::DataType::UInt64: {
            unsigned long long v = 0;
            if (has_fill) check_nc(nc_get_att_ulonglong(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, true, false);
            break;
        }
        case zarr::DataType::Float32: {
            float v = 0.0f;
            if (has_fill) check_nc(nc_get_att_float(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, false, true);
            break;
        }
        case zarr::DataType::Float64: {
            double v = 0.0;
            if (has_fill) check_nc(nc_get_att_double(ncid, varid, "_FillValue", &v), "get _FillValue");
            set_fill_from_typed(v, spec, false, true);
            break;
        }
    }
}

// Copy an N-dimensional sub-array of shape `count` into a padded buffer of shape `chunk_shape`.
void copy_nd_subarray(const std::uint8_t* src,
                      std::uint8_t* dst,
                      const std::vector<std::size_t>& count,
                      const std::vector<std::size_t>& chunk_shape,
                      std::size_t elem_size) {
    const std::size_t ndims = count.size();
    if (ndims == 0) {
        std::memcpy(dst, src, elem_size);
        return;
    }

    std::size_t total_src_elems = 1;
    for (std::size_t c : count) total_src_elems *= c;
    if (total_src_elems == 0) return;

    const std::size_t inner_bytes = count.back() * elem_size;
    const std::size_t outer_rows = total_src_elems / count.back();

    std::vector<std::size_t> dst_strides(ndims, 1);
    for (std::size_t d = ndims - 1; d > 0; --d) {
        dst_strides[d - 1] = dst_strides[d] * chunk_shape[d];
    }

    std::vector<std::size_t> coords(ndims - 1, 0);
    for (std::size_t row = 0; row < outer_rows; ++row) {
        std::size_t dst_elem_offset = 0;
        for (std::size_t d = 0; d + 1 < ndims; ++d) {
            dst_elem_offset += coords[d] * dst_strides[d];
        }
        std::memcpy(dst + dst_elem_offset * elem_size,
                    src + row * inner_bytes,
                    inner_bytes);

        // Increment multi-index over dimensions [0 .. ndims-2]
        for (std::size_t d = ndims - 1; d > 0; --d) {
            coords[d - 1]++;
            if (coords[d - 1] < count[d - 1]) break;
            coords[d - 1] = 0;
        }
    }
}

void print_usage(const char* prog) {
    std::cerr << "Usage: " << prog << " <input.nc> <output.zarr> [--chunk-size N] [--gzip [LEVEL]] [--threads N]\n"
              << "\n"
              << "Options:\n"
              << "  --chunk-size N   Maximum chunk extent along each dimension (default: NetCDF chunking or 64)\n"
              << "  --gzip [LEVEL]   Enable Zarr v3 gzip codec (requires zlib; default level 5)\n"
              << "  --threads N      Number of OpenMP threads for parallel chunk writing (default: all cores)\n";
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }

    std::string input_path;
    std::string output_path;
    std::size_t max_chunk_size = 0;
    bool use_gzip = false;
    int gzip_level = 5;
    int num_threads = 0;

    int positional = 0;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        } else if (arg == "--chunk-size") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --chunk-size requires an integer argument\n";
                return 1;
            }
            max_chunk_size = static_cast<std::size_t>(std::stoull(argv[++i]));
            if (max_chunk_size == 0) {
                std::cerr << "Error: --chunk-size must be >= 1\n";
                return 1;
            }
        } else if (arg == "--threads") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --threads requires a positive integer\n";
                return 1;
            }
            num_threads = std::stoi(argv[++i]);
            if (num_threads < 1) {
                std::cerr << "Error: --threads must be >= 1\n";
                return 1;
            }
        } else if (arg == "--gzip") {
            use_gzip = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
            #ifdef HAVE_OPENMP
    if (num_threads > 0) {
        omp_set_num_threads(num_threads);
    }
#else
    (void)num_threads;
#endif

    try {
                    int lvl = std::stoi(argv[i + 1]);
                    if (lvl >= 0 && lvl <= 9) {
                        gzip_level = lvl;
                        ++i;
                    }
                } catch (...) {
                    // Not a numeric level; leave as positional or flag
                }
            }
        } else if (positional == 0) {
            input_path = arg;
            ++positional;
        } else if (positional == 1) {
            output_path = arg;
            ++positional;
        } else {
            std::cerr << "Error: unexpected argument: " << arg << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }

    if (input_path.empty() || output_path.empty()) {
        print_usage(argv[0]);
        return 1;
    }

#ifdef HAVE_OPENMP
    if (num_threads > 0) {
        omp_set_num_threads(num_threads);
    }
#else
    (void)num_threads;
#endif

    try {
        int ncid = -1;
        check_nc(nc_open(input_path.c_str(), NC_NOWRITE, &ncid), "nc_open(" + input_path + ")");

        zarr::ZarrV3Store store{std::filesystem::path(output_path)};
        zarr::JsonValue global_attrs = read_attributes(ncid, NC_GLOBAL, false);
        store.write_root_group(global_attrs);

        int nvars = 0;
        check_nc(nc_inq_nvars(ncid, &nvars), "nc_inq_nvars");

        for (int varid = 0; varid < nvars; ++varid) {
            char var_name[NC_MAX_NAME + 1] = {};
            nc_type xtype = 0;
            int ndims = 0;
            int dimids[NC_MAX_VAR_DIMS] = {};
            int natts = 0;
            check_nc(nc_inq_var(ncid, varid, var_name, &xtype, &ndims, dimids, &natts), "nc_inq_var");

            zarr::ArraySpec spec;
            spec.name = var_name;
            spec.use_gzip = use_gzip;
            spec.gzip_level = gzip_level;

            if (!map_nc_type(xtype, spec.dtype)) {
                std::cerr << "Warning: skipping variable '" << spec.name
                          << "' with unsupported NetCDF type " << xtype << "\n";
                continue;
            }

            spec.shape.resize(static_cast<std::size_t>(ndims));
            spec.dimension_names.resize(static_cast<std::size_t>(ndims));
            for (int d = 0; d < ndims; ++d) {
                char dim_name[NC_MAX_NAME + 1] = {};
                std::size_t dim_len = 0;
                check_nc(nc_inq_dim(ncid, dimids[d], dim_name, &dim_len), "nc_inq_dim");
                spec.shape[static_cast<std::size_t>(d)] = dim_len;
                spec.dimension_names[static_cast<std::size_t>(d)] = dim_name;
            }

            // Determine chunk shape
            spec.chunk_shape.resize(static_cast<std::size_t>(ndims));
            if (ndims > 0) {
                int storage = NC_CONTIGUOUS;
                std::vector<std::size_t> nc_chunks(static_cast<std::size_t>(ndims), 0);
                bool has_nc_chunks = (nc_inq_var_chunking(ncid, varid, &storage, nc_chunks.data()) == NC_NOERR &&
                                      storage == NC_CHUNKED);

                for (int d = 0; d < ndims; ++d) {
                    const std::size_t dim_len = spec.shape[static_cast<std::size_t>(d)];
                    if (dim_len == 0) {
                        spec.chunk_shape[static_cast<std::size_t>(d)] = 1;
                    } else if (max_chunk_size > 0) {
                        spec.chunk_shape[static_cast<std::size_t>(d)] = std::min(dim_len, max_chunk_size);
                    } else if (has_nc_chunks && nc_chunks[static_cast<std::size_t>(d)] > 0) {
                        spec.chunk_shape[static_cast<std::size_t>(d)] = std::min(dim_len, nc_chunks[static_cast<std::size_t>(d)]);
                    } else {
                        spec.chunk_shape[static_cast<std::size_t>(d)] = std::min<std::size_t>(dim_len, 64);
                    }
                }
            }

            populate_fill_value(ncid, varid, spec);
            spec.attributes = read_attributes(ncid, varid, true);
            store.create_array(spec);

            const std::size_t elem_size = zarr::dtype_size(spec.dtype);

            // Handle 0-D scalar variable
            if (ndims == 0) {
                std::vector<std::uint8_t> buf(elem_size);
                check_nc(nc_get_var(ncid, varid, buf.data()), "nc_get_var(" + spec.name + ")");
                store.write_chunk(spec, {}, buf.data(), buf.size());
                std::cout << "Wrote 0-D array: " << spec.name
                          << " (" << zarr::dtype_name(spec.dtype) << ")\n";
                continue;
            }

            // Skip writing chunks if any dimension has length 0
            bool empty_array = false;
            std::vector<std::size_t> num_chunks(static_cast<std::size_t>(ndims), 1);
            std::size_t total_chunks = 1;
            std::size_t chunk_elems = 1;
            for (int d = 0; d < ndims; ++d) {
                if (spec.shape[d] == 0) {
                    empty_array = true;
                    break;
                }
                num_chunks[d] = (spec.shape[d] + spec.chunk_shape[d] - 1) / spec.chunk_shape[d];
                total_chunks *= num_chunks[d];
                chunk_elems *= spec.chunk_shape[d];
            }
            if (empty_array) {
                std::cout << "Wrote empty array: " << spec.name << "\n";
                continue;
            }

            // Pre-create all unique chunk parent directories sequentially to avoid filesystem races
            {
                std::set<std::filesystem::path> parent_dirs;
                std::vector<std::size_t> tmp_idx(static_cast<std::size_t>(ndims), 0);
                for (std::size_t c = 0; c < total_chunks; ++c) {
                    std::filesystem::path p = store.root() / spec.name / "c";
                    for (int d = 0; d < ndims - 1; ++d) {
                        p /= std::to_string(tmp_idx[d]);
                    }
                    parent_dirs.insert(std::move(p));
                    for (int d = ndims - 1; d >= 0; --d) {
                        tmp_idx[d]++;
                        if (tmp_idx[d] < num_chunks[d]) break;
                        tmp_idx[d] = 0;
                    }
                }
                for (const auto& dir : parent_dirs) {
                    std::filesystem::create_directories(dir);
                }
            }

            std::exception_ptr first_err = nullptr;
            std::mutex err_mtx;

#ifdef HAVE_OPENMP
            #pragma omp parallel for schedule(dynamic)
#endif
            for (std::int64_t c = 0; c < static_cast<std::int64_t>(total_chunks); ++c) {
                try {
                    // Decode linear chunk index c -> N-D chunk_idx
                    std::vector<std::size_t> chunk_idx(static_cast<std::size_t>(ndims), 0);
                    std::size_t rem = static_cast<std::size_t>(c);
                    for (int d = ndims - 1; d >= 0; --d) {
                        chunk_idx[d] = rem % num_chunks[d];
                        rem /= num_chunks[d];
                    }

                    std::vector<std::size_t> start(static_cast<std::size_t>(ndims), 0);
                    std::vector<std::size_t> count(static_cast<std::size_t>(ndims), 0);
                    bool is_full_chunk = true;
                    std::size_t read_elems = 1;
                    for (int d = 0; d < ndims; ++d) {
                        start[d] = chunk_idx[d] * spec.chunk_shape[d];
                        count[d] = std::min(spec.chunk_shape[d], spec.shape[d] - start[d]);
                        if (count[d] != spec.chunk_shape[d]) is_full_chunk = false;
                        read_elems *= count[d];
                    }

                    std::vector<std::uint8_t> raw_buf(read_elems * elem_size);
#ifdef HAVE_OPENMP
                    #pragma omp critical(netcdf_read)
#endif
                    {
                        check_nc(nc_get_vara(ncid, varid, start.data(), count.data(), raw_buf.data()),
                                 "nc_get_vara(" + spec.name + ")");
                    }

                    if (is_full_chunk) {
                        store.write_chunk(spec, chunk_idx, raw_buf.data(), raw_buf.size());
                    } else {
                        std::vector<std::uint8_t> padded_buf;
                        zarr::fill_buffer_with_value(padded_buf, spec.fill_bytes, chunk_elems);
                        copy_nd_subarray(raw_buf.data(), padded_buf.data(), count, spec.chunk_shape, elem_size);
                        store.write_chunk(spec, chunk_idx, padded_buf.data(), padded_buf.size());
                    }
                } catch (...) {
                    std::lock_guard<std::mutex> lk(err_mtx);
                    if (!first_err) first_err = std::current_exception();
                }
            }

            if (first_err) std::rethrow_exception(first_err);

            std::cout << "Wrote array: " << spec.name
                      << " (" << zarr::dtype_name(spec.dtype) << ", "
                      << total_chunks << " chunk" << (total_chunks == 1 ? "" : "s") << ")\n";
        }

        check_nc(nc_close(ncid), "nc_close");
        std::cout << "Done: " << output_path << "\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }
}
