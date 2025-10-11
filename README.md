# sci-format-io

Standalone **C++17** and **Fortran 2008** scientific I/O converters that read **NetCDF-4** datasets and write **Zarr v3** (`zarr_format: 3`) and **WMO GRIB2** (Edition 2) files directly from scratch — paired with an automated **read/write/storage efficiency benchmark** and **cross-language verification & validation suite** (verified against `zarr-python` v3 and ECMWF `ecCodes`).

## Features

- **Standalone Zarr v3 Writers (`netcdf2zarr_cpp`, `netcdf2zarr_f90`)**:
  - Full Zarr v3 spec compliance (`zarr_format: 3`, root group + per-variable `zarr.json`, `dimension_names`, preserved attributes, `fill_value`, `bytes` codec + optional `gzip` in C++).
  - **OpenMP parallel chunk compression & writing** (`--threads N`) across independent chunk files, delivering a **3.0× speedup** on gzip-compressed Zarr v3 writes.
  - Handles 0-D scalars (`<var>/c`) through N-D arrays (`<var>/c/<i0>/<i1>/...`) with automatic N-D edge-chunk fill-value padding.
  - Fortran implementation reverses NetCDF-Fortran dimension order and writes via native `access='stream'` unformatted I/O for **100% byte-for-byte chunk parity** with C++.
- **Standalone WMO GRIB2 Writers (`netcdf2grib2_cpp`, `netcdf2grib2_f90`)**:
  - Direct binary WMO GRIB Edition 2 encoder implementing Sections 0, 1, 3 (Template 3.0 Lat/Lon), 4 (Template 4.0 Forecast), 5 (multi-codec compression), 6 (Bit-Map for `_FillValue`/NaN), 7 (packed data), and 8 (`7777`).
  - Supports **4 WMO GRIB2 compression formats**:
    - **Simple Packing** (Template `5.0`, 1–24 bits) — C++ & Fortran
    - **CCSDS / AEC** (Template `5.42`, via `libaec`) — C++ & Fortran (`iso_c_binding`)
    - **PNG Packing** (Template `5.41`, via `libpng`) — C++
    - **JPEG 2000 Lossless** (Template `5.40`, via `libopenjp2`) — C++
  - C++ and Fortran produce **exact SHA-256 byte-for-byte identical GRIB2 files** for both Simple and CCSDS packing, validated with **ECMWF ecCodes**.
- **Full Verification, Validation & Benchmark Suite**:
  - Validates lossless accuracy (`Max Abs Err = 0.0`, `RMSE = 0.0`) for NetCDF-4, Zarr v3, and Raw Binary.
  - Validates GRIB2 quantization accuracy against theoretical simple-packing bounds ($0.5 \cdot 2^E$), missing-value bitmaps, and ECMWF `ecCodes` decoding.
  - Benchmarks sequential write, storage size & compression ratio, full read, 2-D horizontal slice read, and 1-D single-point time-series read across all four formats.

## Project Structure

```text
sci-format-io/
├── CMakeLists.txt
├── cpp/
│   ├── CMakeLists.txt
│   └── src/
│       ├── json_writer.hpp         # Dependency-free JSON serializer
│       ├── zarr_v3.{hpp,cpp}       # Zarr v3 store/group/array/chunk writer
│       ├── main.cpp                # CLI: netcdf2zarr_cpp
│       ├── grib2_writer.{hpp,cpp}  # Dependency-free WMO GRIB2 binary encoder
│       └── netcdf2grib2.cpp        # CLI: netcdf2grib2_cpp
├── fortran/
│   ├── CMakeLists.txt
│   └── src/
│       ├── json_writer_mod.f90     # Dependency-free JSON helper module
│       ├── zarr_v3_mod.f90         # Zarr v3 writer (Fortran stream I/O)
│       ├── netcdf2zarr.f90         # CLI: netcdf2zarr_f90
│       ├── grib2_writer_mod.f90    # Dependency-free WMO GRIB2 binary encoder
│       └── netcdf2grib2.f90        # CLI: netcdf2grib2_f90
├── tests/
│   ├── generate_test_nc.py         # Multi-dimensional NetCDF-4 test generator
│   ├── verify_zarr.py              # Zarr v3 validation via zarr-python 3.x
│   └── verify_grib2.py             # GRIB2 validation via decoder + ECMWF ecCodes
├── benchmarks/
│   ├── run_benchmark.py            # End-to-end read/write/storage/accuracy benchmark
│   └── BENCHMARK_RESULTS.md        # Latest measured benchmark report
└── .github/workflows/ci.yml        # Automated build, validation, and benchmark CI
```

## Prerequisites

### Ubuntu / Debian / WSL
```bash
sudo apt-get update
sudo apt-get install -y g++ gfortran cmake pkg-config libnetcdf-dev libnetcdff-dev \
    zlib1g-dev libaec-dev libpng-dev libopenjp2-7-dev libeccodes-tools libeccodes-dev
```

### macOS (Homebrew)
```bash
brew install gcc cmake pkg-config netcdf netcdf-fortran eccodes
```

## Building

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

This builds four standalone executables:
- `build/cpp/netcdf2zarr_cpp`
- `build/cpp/netcdf2grib2_cpp`
- `build/fortran/netcdf2zarr_f90`
- `build/fortran/netcdf2grib2_f90`

## Usage

### NetCDF-4 → Zarr v3
```bash
# Uses all available OpenMP threads by default; pass --threads N to control concurrency
./build/cpp/netcdf2zarr_cpp input.nc output_cpp.zarr --chunk-size 64
./build/cpp/netcdf2zarr_cpp input.nc output_cpp_gzip.zarr --chunk-size 64 --gzip 5 --threads 8
./build/fortran/netcdf2zarr_f90 input.nc output_f90.zarr --chunk-size 64 --threads 4
```

### NetCDF-4 → WMO GRIB2
```bash
# C++ supports simple (5.0), ccsds (5.42), png (5.41), and jpeg2000 (5.40)
./build/cpp/netcdf2grib2_cpp input.nc output_simple.grib2 --bits 16 --packing simple
./build/cpp/netcdf2grib2_cpp input.nc output_ccsds.grib2 --bits 16 --packing ccsds
./build/cpp/netcdf2grib2_cpp input.nc output_png.grib2 --bits 16 --packing png
./build/cpp/netcdf2grib2_cpp input.nc output_j2k.grib2 --bits 16 --packing jpeg2000

# Fortran supports simple (5.0) and ccsds (5.42) via iso_c_binding
./build/fortran/netcdf2grib2_f90 input.nc output_f90_simple.grib2 --bits 16 --packing simple
./build/fortran/netcdf2grib2_f90 input.nc output_f90_ccsds.grib2 --bits 16 --packing ccsds
```

## Verification & Benchmarking

```bash
# Unit verification (Zarr v3 + GRIB2 + ECMWF ecCodes + SHA-256 parity)
python3 tests/generate_test_nc.py test_input.nc
./build/cpp/netcdf2zarr_cpp test_input.nc out_cpp.zarr --chunk-size 4
./build/cpp/netcdf2zarr_cpp test_input.nc out_cpp_gzip.zarr --chunk-size 4 --gzip 5
./build/fortran/netcdf2zarr_f90 test_input.nc out_f90.zarr --chunk-size 4
./build/cpp/netcdf2grib2_cpp test_input.nc out_cpp.grib2 --bits 16
./build/fortran/netcdf2grib2_f90 test_input.nc out_f90.grib2 --bits 16
python3 tests/verify_zarr.py test_input.nc out_cpp.zarr out_cpp_gzip.zarr out_f90.zarr
python3 tests/verify_grib2.py test_input.nc out_cpp.grib2 out_f90.grib2 --check-parity

# Full efficiency benchmark (24 x 181 x 360 global grid)
python3 benchmarks/run_benchmark.py --build-dir build --work-dir bench_out --report benchmarks/BENCHMARK_RESULTS.md
```

## Measured Benchmark & Validation Results

![Scientific I/O Performance & Storage Comparison](benchmarks/figures/format_comparison.png)

![GRIB2 Compression Tradeoffs & OpenMP Parallel Zarr v3 Scaling](benchmarks/figures/openmp_and_codecs.png)

Measured on Linux (WSL2 ext4, GCC/GFortran 15.2.0, `-O3`) for a `24 × 181 × 360` global grid (`1,563,840` points/variable, `temperature` `float32` + `pressure` `float64`, **17.90 MB** uncompressed payload, Zarr chunk size `64`, GRIB2 decoded via **ECMWF ecCodes**):

| Format / Implementation | Write (ms) | Write (MB/s) | Size (MB) | Ratio | Full Read (ms) | 2-D Slice (ms) | 1-D Time-Series (ms) | Max Abs Err | RMSE | Validation |
| :--- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | :--- |
| Raw Binary (baseline) | 18.7 | 956.5 | 17.90 | 1.00x | 16.8 | 5.22 | 0.08 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| NetCDF4 (uncompressed) | 247.9 | 72.2 | 17.91 | 1.00x | 30.4 | 2.60 | 2.40 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| NetCDF4 (zlib-5) | 753.5 | 23.8 | 11.22 | 1.59x | 93.4 | 14.56 | 13.81 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| Zarr v3 — C++ (raw, 1T) | 103.5 | 173.0 | 20.26 | 0.88x | 52.0 | 20.61 | 5.21 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| Zarr v3 — C++ (raw, OpenMP) | 82.6 | 216.6 | 20.26 | 0.88x | 47.5 | 17.80 | 4.41 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| Zarr v3 — C++ (gzip-5, 1T) | 1089.7 | 16.4 | 14.37 | 1.25x | 126.6 | 46.54 | 10.08 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| Zarr v3 — C++ (gzip-5, OpenMP) | 359.8 | 49.7 | 14.37 | 1.25x | 107.0 | 50.59 | 9.72 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| Zarr v3 — Fortran (raw, 1T) | 140.4 | 127.4 | 20.26 | 0.88x | 37.7 | 19.79 | 4.65 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| Zarr v3 — Fortran (raw, OpenMP) | 182.8 | 97.9 | 20.26 | 0.88x | 38.4 | 21.61 | 4.75 | 0.00e+00 | 0.00e+00 | PASS (exact) |
| GRIB2 Simple 16b — C++ (5.0) | 100.9 | 177.4 | 5.97 | 3.00x | 88.6 | 8.46 | 24.00 | 3.12e-02 | 1.28e-02 | PASS (ecCodes) |
| GRIB2 Simple 16b — Fortran (5.0) | 115.0 | 155.6 | 5.97 | 3.00x | 55.1 | 7.12 | 23.39 | 3.12e-02 | 1.28e-02 | PASS (ecCodes) |
| GRIB2 Simple 24b — C++ (5.0) | 151.0 | 118.5 | 8.96 | 2.00x | 53.8 | 7.98 | 22.67 | 1.22e-04 | 4.99e-05 | PASS (ecCodes) |
| GRIB2 Simple 24b — Fortran (5.0) | 180.2 | 99.3 | 8.96 | 2.00x | 58.2 | 7.71 | 25.81 | 1.22e-04 | 4.99e-05 | PASS (ecCodes) |
| GRIB2 CCSDS/AEC 16b — C++ (5.42) | 88.2 | 202.9 | 3.88 | 4.61x | 96.9 | 8.66 | 42.87 | 3.12e-02 | 1.28e-02 | PASS (ecCodes) |
| GRIB2 CCSDS/AEC 16b — Fortran (5.42) | 83.7 | 213.7 | 3.88 | 4.61x | 90.2 | 7.53 | 43.71 | 3.12e-02 | 1.28e-02 | PASS (ecCodes) |
| GRIB2 PNG 16b — C++ (5.41) | 541.2 | 33.1 | 4.56 | 3.93x | 118.9 | 10.49 | 65.26 | 3.12e-02 | 1.28e-02 | PASS (ecCodes) |
| GRIB2 JPEG2000 16b — C++ (5.40) | 856.9 | 20.9 | 3.65 | 4.90x | 701.3 | 21.15 | 372.02 | 3.12e-02 | 1.28e-02 | PASS (ecCodes) |

**Key Takeaways:**
- **OpenMP Parallel Zarr v3 Speedup**: Parallelizing chunk compression & I/O cuts `Zarr v3 — C++ (gzip-5)` write time from **1089.7 ms → 359.8 ms** (**3.03× speedup**, **2.1× faster** than `NetCDF4 zlib-5`), while `Zarr v3 — C++ (raw)` reaches **216.6 MB/s** (**3.0× faster** than uncompressed NetCDF4).
- **Smallest Storage**: GRIB2 **JPEG 2000 (5.40)** achieves **4.90×** compression (`3.65 MB`), closely followed by **CCSDS/AEC (5.42)** at **4.61×** (`3.88 MB`).
- **Best Compression-to-Speed Ratio**: GRIB2 **CCSDS/AEC (5.42)** is **8–10× faster** to write and read than JPEG 2000 while staying within 6% of its file size (the same reason ECMWF adopted CCSDS for IFS/ERA5).
- **Fastest Time-Series Extraction**: **Zarr v3** reads a 1-D single-point time series in **4.41 ms** vs **372.02 ms** for JPEG 2000 GRIB2 (**84× faster**).
- **Cross-Language & Thread Parity**: 100% byte-for-byte identical across 1-thread vs OpenMP and C++ vs Fortran for Zarr v3 chunks, GRIB2 Simple (16b/24b), and GRIB2 CCSDS/AEC (matching SHA-256 hashes + 48/48 messages verified by ECMWF `ecCodes`).

See full report in [benchmarks/BENCHMARK_RESULTS.md](benchmarks/BENCHMARK_RESULTS.md).

## Read/Write Speed Comparison Across Scientific Formats

| Format | Sequential Write Speed | Sequential Read Speed | Random / Slice Read Speed | File Size / Compression | Best Use Case |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **GRIB2** | Very Fast (append-only 2D slices) | Moderate (CPU-limited by JPEG2000/PNG) | Slow (requires full scan or `.idx` byte-offset file) | Smallest (lossy/lossless bit-packing) | Operational NWP output & real-time data distribution |
| **NetCDF4 (HDF5)** | Moderate (metadata & chunking overhead) | Fast (with optimal chunking) | Fast (native hyperslab slicing) | Moderate (zlib/shuffle compression) | Research archives, post-processed model analysis |
| **Zarr** | Very Fast (parallel chunk writes) | Very Fast (parallel I/O) | Fastest (cloud object-store native) | Moderate (Blosc/Zstd compression) | Cloud analytics, massive multidimensional datasets |
| **Raw Binary** | Fastest (zero encoding overhead) | Fastest (direct memory mapping) | Fast (predictable byte offsets) | Largest (uncompressed) | Scratch files, legacy Fortran model coupling |

## License

This repository is free for everyone, except U.S. government employees, government contractors, members of the U.S. military, and individuals working on behalf of government-funded institutions