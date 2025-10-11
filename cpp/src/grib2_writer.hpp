#pragma once

#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace grib2 {

enum class PackingType {
    Simple,   // Template 5.0:  Grid point data - Simple packing
    CCSDS,    // Template 5.42: Grid point data - CCSDS / AEC lossless packing
    PNG,      // Template 5.41: Grid point data - Portable Network Graphics (PNG)
    JPEG2000  // Template 5.40: Grid point data - JPEG 2000 lossless packing
};

struct GridDef {
    std::uint32_t ni = 0;   // Number of points along longitude (i)
    std::uint32_t nj = 0;   // Number of points along latitude (j)
    double la1 = 0.0;       // First latitude in degrees [-90, 90]
    double lo1 = 0.0;       // First longitude in degrees (normalized to [0, 360))
    double la2 = 0.0;       // Last latitude in degrees [-90, 90]
    double lo2 = 0.0;       // Last longitude in degrees (normalized to [0, 360))
    double di = 0.0;        // i-direction increment in degrees (> 0)
    double dj = 0.0;        // j-direction increment in degrees (> 0)
    bool scan_pos_j = true; // true = +j (south to north), false = -j (north to south)
};

struct ProductMeta {
    std::uint8_t discipline = 0;       // 0 = Meteorological
    std::uint8_t param_category = 0;   // e.g. 0 = Temperature, 3 = Mass
    std::uint8_t param_number = 0;     // e.g. 0 = Temperature / Pressure
    std::uint16_t year = 2026;
    std::uint8_t month = 1;
    std::uint8_t day = 1;
    std::uint8_t hour = 0;
    std::uint8_t minute = 0;
    std::uint8_t second = 0;
    std::uint32_t forecast_hours = 0;
    std::uint8_t surface_type = 1;     // 1 = Ground or water surface
    std::uint8_t bits_per_value = 16;  // Quantization bit width (1..24)
    PackingType packing = PackingType::Simple;
};

class Grib2Writer {
public:
    explicit Grib2Writer(const std::string& path);

    // Append one 2-D (nj x ni, row-major) floating-point field as a WMO GRIB2 message.
    // Values matching fill_value (when has_fill is true) or NaN are encoded via Section 6 bitmap.
    void write_message(const GridDef& grid,
                       const ProductMeta& meta,
                       const std::vector<double>& values,
                       bool has_fill = false,
                       double fill_value = 0.0);

    std::uint64_t message_count() const { return msg_count_; }
    std::uint64_t bytes_written() const { return total_bytes_; }

private:
    std::ofstream ofs_;
    std::uint64_t msg_count_ = 0;
    std::uint64_t total_bytes_ = 0;
};

} // namespace grib2
