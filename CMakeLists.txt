cmake_minimum_required(VERSION 3.18)
project(sci-format-io LANGUAGES CXX Fortran)

option(BUILD_CPP "Build standalone C++ NetCDF-to-Zarr v3 and NetCDF-to-GRIB2 converters" ON)
option(BUILD_FORTRAN "Build standalone Fortran NetCDF-to-Zarr v3 and NetCDF-to-GRIB2 converters" ON)

if(BUILD_CPP)
    add_subdirectory(cpp)
endif()

if(BUILD_FORTRAN)
    add_subdirectory(fortran)
endif()
