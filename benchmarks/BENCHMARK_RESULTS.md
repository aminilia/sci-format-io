### Benchmark Configuration
- Grid: `time=24`, `lat=181`, `lon=360` (`1,563,840` points/variable)
- Variables: `temperature` (`float32`), `pressure` (`float64`) — **17.90 MB** uncompressed payload
- Zarr v3 chunk size: `64` along each axis; GRIB2 decoded via **ECMWF ecCodes**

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

### Cross-Language Binary Parity
- **Zarr v3 chunks (C++ vs Fortran)**: `PASS` — 100% byte-for-byte identical across all `18` `temperature` chunks.
- **GRIB2 Simple 16-bit (C++ vs Fortran)**: `PASS` — identical SHA-256 (`9139a8d7d2a4bc30...`).
- **GRIB2 Simple 24-bit (C++ vs Fortran)**: `PASS` — identical SHA-256 (`4d3abcff483ac2e5...`).
- **GRIB2 CCSDS/AEC 16-bit (C++ vs Fortran)**: `PASS` — identical SHA-256 (`06d1fdaeaaeef758...`).
