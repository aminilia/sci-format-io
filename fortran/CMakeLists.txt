cmake_minimum_required(VERSION 3.18)
project(sci_format_io_fortran LANGUAGES Fortran)

# Locate NetCDF-Fortran (try pkg-config, nf-config, then manual find)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(NETCDF_FORTRAN QUIET netcdf-fortran)
endif()

if(NOT NETCDF_FORTRAN_FOUND)
    find_program(NF_CONFIG nf-config)
    if(NF_CONFIG)
        execute_process(
            COMMAND ${NF_CONFIG} --includedir
            OUTPUT_VARIABLE NETCDF_FORTRAN_INCLUDE_DIRS
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        execute_process(
            COMMAND ${NF_CONFIG} --flibs
            OUTPUT_VARIABLE NETCDF_FORTRAN_FLIBS_RAW
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        separate_arguments(NETCDF_FORTRAN_FLIBS UNIX_COMMAND "${NETCDF_FORTRAN_FLIBS_RAW}")
    else()
        find_path(NETCDF_FORTRAN_INCLUDE_DIR NAMES netcdf.mod
            PATH_SUFFIXES include include/netcdf
        )
        find_library(NETCDF_FORTRAN_LIBRARY NAMES netcdff)
        find_library(NETCDF_C_LIBRARY NAMES netcdf)
        if(NOT NETCDF_FORTRAN_INCLUDE_DIR OR NOT NETCDF_FORTRAN_LIBRARY)
            message(FATAL_ERROR "Could not find NetCDF-Fortran (netcdf.mod / libnetcdff). Install libnetcdff-dev or set CMAKE_PREFIX_PATH.")
        endif()
    endif()
endif()

function(configure_netcdf_fortran_target target_name)
    if(NETCDF_FORTRAN_FOUND)
        target_include_directories(${target_name} PRIVATE ${NETCDF_FORTRAN_INCLUDE_DIRS})
        target_link_directories(${target_name} PRIVATE ${NETCDF_FORTRAN_LIBRARY_DIRS})
        target_link_libraries(${target_name} PRIVATE ${NETCDF_FORTRAN_LIBRARIES})
    elseif(NF_CONFIG)
        target_include_directories(${target_name} PRIVATE ${NETCDF_FORTRAN_INCLUDE_DIRS})
        target_link_libraries(${target_name} PRIVATE ${NETCDF_FORTRAN_FLIBS})
    else()
        target_include_directories(${target_name} PRIVATE ${NETCDF_FORTRAN_INCLUDE_DIR})
        target_link_libraries(${target_name} PRIVATE ${NETCDF_FORTRAN_LIBRARY})
        if(NETCDF_C_LIBRARY)
            target_link_libraries(${target_name} PRIVATE ${NETCDF_C_LIBRARY})
        endif()
    endif()

    if(CMAKE_Fortran_COMPILER_ID MATCHES "GNU")
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -std=f2008)
    elseif(CMAKE_Fortran_COMPILER_ID MATCHES "Intel")
        target_compile_options(${target_name} PRIVATE -warn all)
    endif()
endfunction()

# Target 1: NetCDF -> Zarr v3
add_executable(netcdf2zarr_f90
    src/json_writer_mod.f90
    src/zarr_v3_mod.f90
    src/netcdf2zarr.f90
)
configure_netcdf_fortran_target(netcdf2zarr_f90)

find_package(OpenMP QUIET)
if(OpenMP_Fortran_FOUND)
    target_link_libraries(netcdf2zarr_f90 PRIVATE OpenMP::OpenMP_Fortran)
    message(STATUS "Zarr v3 Fortran parallel chunk writing enabled (OpenMP)")
endif()

# Target 2: NetCDF -> GRIB2 (standalone WMO Edition 2 writer)
add_executable(netcdf2grib2_f90
    src/grib2_writer_mod.f90
    src/netcdf2grib2.f90
)
configure_netcdf_fortran_target(netcdf2grib2_f90)

find_library(AEC_LIBRARY NAMES aec)
if(AEC_LIBRARY)
    target_link_libraries(netcdf2grib2_f90 PRIVATE ${AEC_LIBRARY})
    message(STATUS "GRIB2 Fortran codec enabled: CCSDS/AEC (Template 5.42)")
endif()
