cmake_minimum_required(VERSION 3.18)
project(sci_format_io_cpp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig QUIET)

# Locate NetCDF-C (try CMake config, pkg-config, then manual find)
find_package(netCDF CONFIG QUIET)
if(NOT netCDF_FOUND AND PkgConfig_FOUND)
    pkg_check_modules(NETCDF QUIET netcdf)
endif()

if(NOT netCDF_FOUND AND NOT NETCDF_FOUND)
    find_path(NETCDF_INCLUDE_DIR NAMES netcdf.h)
    find_library(NETCDF_LIBRARY NAMES netcdf)
    if(NOT NETCDF_INCLUDE_DIR OR NOT NETCDF_LIBRARY)
        message(FATAL_ERROR "Could not find NetCDF-C library (netcdf.h / libnetcdf). Install libnetcdf-dev or set CMAKE_PREFIX_PATH.")
    endif()
endif()

# Optional codecs & OpenMP
find_package(ZLIB QUIET)
find_package(OpenMP QUIET)
find_package(PNG QUIET)
find_path(AEC_INCLUDE_DIR NAMES libaec.h)
find_library(AEC_LIBRARY NAMES aec)
if(PkgConfig_FOUND)
    pkg_check_modules(OPENJPEG QUIET libopenjp2)
endif()

function(configure_netcdf_target target_name)
    target_include_directories(${target_name} PRIVATE src)
    if(netCDF_FOUND)
        if(TARGET netCDF::netcdf)
            target_link_libraries(${target_name} PRIVATE netCDF::netcdf)
        else()
            target_include_directories(${target_name} PRIVATE ${NETCDF_INCLUDE_DIR})
            target_link_libraries(${target_name} PRIVATE ${NETCDF_LIBRARIES})
        endif()
    elseif(NETCDF_FOUND)
        target_include_directories(${target_name} PRIVATE ${NETCDF_INCLUDE_DIRS})
        target_link_directories(${target_name} PRIVATE ${NETCDF_LIBRARY_DIRS})
        target_link_libraries(${target_name} PRIVATE ${NETCDF_LIBRARIES})
    else()
        target_include_directories(${target_name} PRIVATE ${NETCDF_INCLUDE_DIR})
        target_link_libraries(${target_name} PRIVATE ${NETCDF_LIBRARY})
    endif()

    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Target 1: NetCDF -> Zarr v3
add_executable(netcdf2zarr_cpp
    src/zarr_v3.cpp
    src/main.cpp
)
configure_netcdf_target(netcdf2zarr_cpp)
if(ZLIB_FOUND)
    target_compile_definitions(netcdf2zarr_cpp PRIVATE HAVE_ZLIB=1)
    target_link_libraries(netcdf2zarr_cpp PRIVATE ZLIB::ZLIB)
endif()
if(OpenMP_CXX_FOUND)
    target_compile_definitions(netcdf2zarr_cpp PRIVATE HAVE_OPENMP=1)
    target_link_libraries(netcdf2zarr_cpp PRIVATE OpenMP::OpenMP_CXX)
    message(STATUS "Zarr v3 C++ parallel chunk writing enabled (OpenMP)")
endif()

# Target 2: NetCDF -> GRIB2 (standalone WMO Edition 2 writer with multi-codec support)
add_executable(netcdf2grib2_cpp
    src/grib2_writer.cpp
    src/netcdf2grib2.cpp
)
configure_netcdf_target(netcdf2grib2_cpp)

if(AEC_INCLUDE_DIR AND AEC_LIBRARY)
    target_compile_definitions(netcdf2grib2_cpp PRIVATE HAVE_AEC=1)
    target_include_directories(netcdf2grib2_cpp PRIVATE ${AEC_INCLUDE_DIR})
    target_link_libraries(netcdf2grib2_cpp PRIVATE ${AEC_LIBRARY})
    message(STATUS "GRIB2 C++ codec enabled: CCSDS/AEC (Template 5.42)")
endif()

if(PNG_FOUND)
    target_compile_definitions(netcdf2grib2_cpp PRIVATE HAVE_PNG=1)
    target_link_libraries(netcdf2grib2_cpp PRIVATE PNG::PNG)
    message(STATUS "GRIB2 C++ codec enabled: PNG (Template 5.41)")
endif()

if(OPENJPEG_FOUND)
    target_compile_definitions(netcdf2grib2_cpp PRIVATE HAVE_OPENJPEG=1)
    target_include_directories(netcdf2grib2_cpp PRIVATE ${OPENJPEG_INCLUDE_DIRS})
    target_link_directories(netcdf2grib2_cpp PRIVATE ${OPENJPEG_LIBRARY_DIRS})
    target_link_libraries(netcdf2grib2_cpp PRIVATE ${OPENJPEG_LIBRARIES})
    message(STATUS "GRIB2 C++ codec enabled: JPEG 2000 (Template 5.40)")
endif()
