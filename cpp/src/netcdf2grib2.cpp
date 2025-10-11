#include "grib2_writer.hpp"

#include <netcdf.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void check_nc(int status, const std::string& ctx) {
    if (status != NC_NOERR) {
        throw std::runtime_error(ctx + ": " + nc_strerror(status));
    }
}

void map_var_to_grib2_param(const std::string& name, grib2::ProductMeta& meta) {
    meta.discipline = 0; // Meteorological
    if (name == "temperature" || name == "t" || name == "t2m" || name == "temp") {
        meta.param_category = 0; // Temperature
        meta.param_number = 0;   // Temperature
        meta.surface_type = 1;
    } else if (name == "pressure" || name == "pres" || name == "sp" || name == "msl") {
        meta.param_category = 3; // Mass
        meta.param_number = 0;   // Pressure
        meta.surface_type = 1;
    } else if (name == "u" || name == "u10" || name == "u_wind") {
        meta.param_category = 2; // Momentum
        meta.param_number = 2;   // U-component of wind
        meta.surface_type = 103;
    } else if (name == "v" || name == "v10" || name == "v_wind") {
        meta.param_category = 2; // Momentum
        meta.param_number = 3;   // V-component of wind
        meta.surface_type = 103;
    } else if (name == "precip" || name == "tp" || name == "rain") {
        meta.param_category = 1; // Moisture
        meta.param_number = 8;   // Total precipitation
        meta.surface_type = 1;
    } else {
        // Generic meteorological parameter
        meta.param_category = 0;
        meta.param_number = 0;
        meta.surface_type = 1;
    }
}

bool read_1d_coord(int ncid, const char* name, std::vector<double>& out) {
    int varid = -1;
    if (nc_inq_varid(ncid, name, &varid) != NC_NOERR) return false;
    int ndims = 0;
    int dimids[NC_MAX_VAR_DIMS] = {};
    check_nc(nc_inq_varndims(ncid, varid, &ndims), "nc_inq_varndims");
    if (ndims != 1) return false;
    check_nc(nc_inq_vardimid(ncid, varid, dimids), "nc_inq_vardimid");
    std::size_t len = 0;
    check_nc(nc_inq_dimlen(ncid, dimids[0], &len), "nc_inq_dimlen");
    out.resize(len);
    check_nc(nc_get_var_double(ncid, varid, out.data()), "nc_get_var_double");
    return true;
}

void print_usage(const char* prog) {
    std::cerr << "Usage: " << prog << " <input.nc> <output.grib2> [--bits N] [--packing MODE]\n"
              << "\n"
              << "Options:\n"
              << "  --bits N         Bits per value (1..24, default: 16)\n"
              << "  --packing MODE   Compression template: simple (5.0), ccsds (5.42), png (5.41), jpeg2000 (5.40)\n";
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 3) {
        print_usage(argv[0]);
        return 1;
    }

    std::string input_path;
    std::string output_path;
    std::uint8_t bits_per_value = 16;
    grib2::PackingType packing = grib2::PackingType::Simple;

    int positional = 0;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        } else if (arg == "--bits") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --bits requires an integer argument (1..24)\n";
                return 1;
            }
            int b = std::stoi(argv[++i]);
            if (b < 1 || b > 24) {
                std::cerr << "Error: --bits must be between 1 and 24\n";
                return 1;
            }
            bits_per_value = static_cast<std::uint8_t>(b);
        } else if (arg == "--packing") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --packing requires one of: simple, ccsds, png, jpeg2000\n";
                return 1;
            }
            std::string mode = argv[++i];
            if (mode == "simple") {
                packing = grib2::PackingType::Simple;
            } else if (mode == "ccsds" || mode == "aec") {
                packing = grib2::PackingType::CCSDS;
            } else if (mode == "png") {
                packing = grib2::PackingType::PNG;
            } else if (mode == "jpeg2000" || mode == "j2k" || mode == "jpeg") {
                packing = grib2::PackingType::JPEG2000;
            } else {
                std::cerr << "Error: unknown --packing mode '" << mode
                          << "' (expected: simple, ccsds, png, jpeg2000)\n";
                return 1;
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

    try {
        int ncid = -1;
        check_nc(nc_open(input_path.c_str(), NC_NOWRITE, &ncid), "nc_open");

        std::vector<double> lat_vals, lon_vals, time_vals;
        if (!read_1d_coord(ncid, "lat", lat_vals) && !read_1d_coord(ncid, "latitude", lat_vals)) {
            throw std::runtime_error("Input NetCDF must contain a 1-D 'lat' or 'latitude' coordinate");
        }
        if (!read_1d_coord(ncid, "lon", lon_vals) && !read_1d_coord(ncid, "longitude", lon_vals)) {
            throw std::runtime_error("Input NetCDF must contain a 1-D 'lon' or 'longitude' coordinate");
        }
        read_1d_coord(ncid, "time", time_vals);

        grib2::GridDef grid;
        grid.nj = static_cast<std::uint32_t>(lat_vals.size());
        grid.ni = static_cast<std::uint32_t>(lon_vals.size());
        grid.la1 = lat_vals.front();
        grid.la2 = lat_vals.back();
        grid.lo1 = lon_vals.front();
        grid.lo2 = lon_vals.back();
        grid.di = (lon_vals.size() > 1) ? std::fabs(lon_vals[1] - lon_vals[0]) : 1.0;
        grid.dj = (lat_vals.size() > 1) ? std::fabs(lat_vals[1] - lat_vals[0]) : 1.0;
        grid.scan_pos_j = (lat_vals.size() <= 1) || (lat_vals[1] >= lat_vals[0]);

        grib2::Grib2Writer writer(output_path);

        int nvars = 0;
        check_nc(nc_inq_nvars(ncid, &nvars), "nc_inq_nvars");

        const std::size_t slice_elems = static_cast<std::size_t>(grid.nj) * static_cast<std::size_t>(grid.ni);
        std::vector<double> slice_buf(slice_elems);

        for (int varid = 0; varid < nvars; ++varid) {
            char var_name[NC_MAX_NAME + 1] = {};
            nc_type xtype = 0;
            int ndims = 0;
            int dimids[NC_MAX_VAR_DIMS] = {};
            int natts = 0;
            check_nc(nc_inq_var(ncid, varid, var_name, &xtype, &ndims, dimids, &natts), "nc_inq_var");

            if (ndims < 2 || ndims > 3) continue;

            std::vector<std::string> dnames(static_cast<std::size_t>(ndims));
            std::vector<std::size_t> dshapes(static_cast<std::size_t>(ndims));
            for (int d = 0; d < ndims; ++d) {
                char dn[NC_MAX_NAME + 1] = {};
                check_nc(nc_inq_dim(ncid, dimids[d], dn, &dshapes[d]), "nc_inq_dim");
                dnames[d] = dn;
            }

            // Require last two dims to be (lat, lon)
            const std::size_t lat_idx = static_cast<std::size_t>(ndims - 2);
            const std::size_t lon_idx = static_cast<std::size_t>(ndims - 1);
            if (dshapes[lat_idx] != grid.nj || dshapes[lon_idx] != grid.ni) continue;

            // Check _FillValue
            bool has_fill = false;
            double fill_val = 0.0;
            nc_type att_type = 0;
            std::size_t att_len = 0;
            if (nc_inq_att(ncid, varid, "_FillValue", &att_type, &att_len) == NC_NOERR && att_len == 1) {
                if (nc_get_att_double(ncid, varid, "_FillValue", &fill_val) == NC_NOERR) {
                    has_fill = true;
                }
            }

            grib2::ProductMeta meta;
            map_var_to_grib2_param(var_name, meta);
            meta.bits_per_value = bits_per_value;
            meta.packing = packing;

            if (ndims == 2) {
                meta.forecast_hours = 0;
                check_nc(nc_get_var_double(ncid, varid, slice_buf.data()), "nc_get_var_double(2D)");
                writer.write_message(grid, meta, slice_buf, has_fill, fill_val);
                std::cout << "Wrote GRIB2 2-D field: " << var_name << " (1 message)\n";
            } else {
                const std::size_t ntime = dshapes[0];
                for (std::size_t t = 0; t < ntime; ++t) {
                    std::size_t start[3] = {t, 0, 0};
                    std::size_t count[3] = {1, grid.nj, grid.ni};
                    check_nc(nc_get_vara_double(ncid, varid, start, count, slice_buf.data()),
                             "nc_get_vara_double(3D)");
                    meta.forecast_hours = (t < time_vals.size() && time_vals[t] >= 0.0)
                                              ? static_cast<std::uint32_t>(std::llround(time_vals[t]))
                                              : static_cast<std::uint32_t>(t);
                    writer.write_message(grid, meta, slice_buf, has_fill, fill_val);
                }
                std::cout << "Wrote GRIB2 3-D field: " << var_name << " (" << ntime << " messages)\n";
            }
        }

        check_nc(nc_close(ncid), "nc_close");
        std::cout << "Done: " << output_path << " (" << writer.message_count()
                  << " messages, " << writer.bytes_written() << " bytes)\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }
}
