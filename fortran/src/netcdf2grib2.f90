program netcdf2grib2
    use, intrinsic :: iso_fortran_env, only: int32, int64, real64, output_unit, error_unit
    use netcdf
    use grib2_writer_mod
    implicit none

    character(len=512) :: input_path, output_path, arg
    integer :: nargs, i, pos_count, ios, bits_per_value, packing_mode
    integer :: ncid, nvars, varid, ndims, xtype, natts
    integer :: dimids_f(NF90_MAX_VAR_DIMS)
    integer :: dlen1, dlen2, dlen3, t, ntime, att_len, status
    character(len=NF90_MAX_NAME) :: var_name
    real(real64), allocatable :: lat_vals(:), lon_vals(:), time_vals(:), slice_buf(:)
    real(real64) :: fill_val
    logical :: has_lat, has_lon, has_time, has_fill
    type(grib2_grid_t) :: grid
    type(grib2_product_t) :: meta
    type(grib2_file_t) :: gf

    bits_per_value = 16
    packing_mode = GRIB2_PACKING_SIMPLE
    input_path = ''
    output_path = ''
    pos_count = 0

    nargs = command_argument_count()
    if (nargs < 2) then
        call print_usage()
        stop 1
    end if

    i = 1
    do while (i <= nargs)
        call get_command_argument(i, arg)
        if (trim(arg) == '-h' .or. trim(arg) == '--help') then
            call print_usage()
            stop 0
        else if (trim(arg) == '--bits') then
            if (i + 1 > nargs) then
                write(error_unit, '(A)') 'Error: --bits requires an integer argument (1..24)'
                stop 1
            end if
            i = i + 1
            call get_command_argument(i, arg)
            read(arg, *, iostat=ios) bits_per_value
            if (ios /= 0 .or. bits_per_value < 1 .or. bits_per_value > 24) then
                write(error_unit, '(A)') 'Error: --bits must be between 1 and 24'
                stop 1
            end if
        else if (trim(arg) == '--packing') then
            if (i + 1 > nargs) then
                write(error_unit, '(A)') 'Error: --packing requires one of: simple, ccsds'
                stop 1
            end if
            i = i + 1
            call get_command_argument(i, arg)
            if (trim(arg) == 'simple') then
                packing_mode = GRIB2_PACKING_SIMPLE
            else if (trim(arg) == 'ccsds' .or. trim(arg) == 'aec') then
                packing_mode = GRIB2_PACKING_CCSDS
            else
                write(error_unit, '(A)') 'Error: unsupported Fortran --packing mode: ' // trim(arg) // ' (use simple or ccsds)'
                stop 1
            end if
        else if (pos_count == 0) then
            input_path = trim(arg)
            pos_count = 1
        else if (pos_count == 1) then
            output_path = trim(arg)
            pos_count = 2
        else
            write(error_unit, '(A)') 'Error: unexpected argument: ' // trim(arg)
            call print_usage()
            stop 1
        end if
        i = i + 1
    end do

    if (len_trim(input_path) == 0 .or. len_trim(output_path) == 0) then
        call print_usage()
        stop 1
    end if

    call check_nc(nf90_open(trim(input_path), NF90_NOWRITE, ncid), 'nf90_open')

    has_lat = read_1d_coord(ncid, 'lat', lat_vals)
    if (.not. has_lat) has_lat = read_1d_coord(ncid, 'latitude', lat_vals)
    if (.not. has_lat) then
        write(error_unit, '(A)') 'Error: Input NetCDF must contain a 1-D lat or latitude coordinate'
        stop 1
    end if

    has_lon = read_1d_coord(ncid, 'lon', lon_vals)
    if (.not. has_lon) has_lon = read_1d_coord(ncid, 'longitude', lon_vals)
    if (.not. has_lon) then
        write(error_unit, '(A)') 'Error: Input NetCDF must contain a 1-D lon or longitude coordinate'
        stop 1
    end if

    has_time = read_1d_coord(ncid, 'time', time_vals)

    grid%nj = size(lat_vals)
    grid%ni = size(lon_vals)
    grid%la1 = lat_vals(1)
    grid%la2 = lat_vals(grid%nj)
    grid%lo1 = lon_vals(1)
    grid%lo2 = lon_vals(grid%ni)
    if (grid%ni > 1) then
        grid%di = abs(lon_vals(2) - lon_vals(1))
    else
        grid%di = 1.0_real64
    end if
    if (grid%nj > 1) then
        grid%dj = abs(lat_vals(2) - lat_vals(1))
        grid%scan_pos_j = (lat_vals(2) >= lat_vals(1))
    else
        grid%dj = 1.0_real64
        grid%scan_pos_j = .true.
    end if

    call grib2_open(gf, trim(output_path))
    allocate(slice_buf(int(grid%ni, int64) * int(grid%nj, int64)))

    call check_nc(nf90_inquire(ncid, nVariables=nvars), 'nf90_inquire')

    do varid = 1, nvars
        call check_nc(nf90_inquire_variable(ncid, varid, name=var_name, xtype=xtype, &
                                            ndims=ndims, dimids=dimids_f, nAtts=natts), &
                      'nf90_inquire_variable')

        if (ndims < 2 .or. ndims > 3) cycle

        ! In NetCDF-Fortran, dimids_f(1) = lon (ni), dimids_f(2) = lat (nj), dimids_f(3) = time
        call check_nc(nf90_inquire_dimension(ncid, dimids_f(1), len=dlen1), 'inq dim 1')
        call check_nc(nf90_inquire_dimension(ncid, dimids_f(2), len=dlen2), 'inq dim 2')
        if (dlen1 /= grid%ni .or. dlen2 /= grid%nj) cycle

        has_fill = .false.
        fill_val = 0.0_real64
        status = nf90_inquire_attribute(ncid, varid, '_FillValue', len=att_len)
        if (status == NF90_NOERR .and. att_len == 1) then
            if (nf90_get_att(ncid, varid, '_FillValue', fill_val) == NF90_NOERR) then
                has_fill = .true.
            end if
        end if

        call map_var_to_grib2_param(trim(var_name), meta)
        meta%bits_per_value = bits_per_value
        meta%packing = packing_mode

        if (ndims == 2) then
            meta%forecast_hours = 0_int32
            call check_nc(nf90_get_var(ncid, varid, slice_buf, &
                                       start=[1, 1], count=[grid%ni, grid%nj]), &
                          'nf90_get_var(2D)')
            call grib2_write_message(gf, grid, meta, slice_buf, has_fill, fill_val)
            write(output_unit, '(A)') 'Wrote GRIB2 2-D field: ' // trim(var_name) // ' (1 message)'
        else
            call check_nc(nf90_inquire_dimension(ncid, dimids_f(3), len=dlen3), 'inq dim 3')
            ntime = dlen3
            do t = 1, ntime
                call check_nc(nf90_get_var(ncid, varid, slice_buf, &
                                           start=[1, 1, t], count=[grid%ni, grid%nj, 1]), &
                              'nf90_get_var(3D)')
                if (has_time .and. t <= size(time_vals)) then
                    if (time_vals(t) >= 0.0_real64) then
                        meta%forecast_hours = nint(time_vals(t), int32)
                    else
                        meta%forecast_hours = int(t - 1, int32)
                    end if
                else
                    meta%forecast_hours = int(t - 1, int32)
                end if
                call grib2_write_message(gf, grid, meta, slice_buf, has_fill, fill_val)
            end do
            write(output_unit, '(A,I0,A)') 'Wrote GRIB2 3-D field: ' // trim(var_name) // ' (', ntime, ' messages)'
        end if
    end do

    call grib2_close(gf)
    call check_nc(nf90_close(ncid), 'nf90_close')
    write(output_unit, '(A,I0,A,I0,A)') 'Done: ' // trim(output_path) // ' (', &
                                        gf%msg_count, ' messages, ', gf%total_bytes, ' bytes)'

contains

    subroutine print_usage()
        write(error_unit, '(A)') 'Usage: netcdf2grib2_f90 <input.nc> <output.grib2> [--bits N] [--packing MODE]'
        write(error_unit, '(A)') ''
        write(error_unit, '(A)') 'Options:'
        write(error_unit, '(A)') '  --bits N         Bits per value (1..24, default: 16)'
        write(error_unit, '(A)') '  --packing MODE   Compression template: simple (5.0), ccsds (5.42)'
    end subroutine print_usage

    subroutine check_nc(stat, ctx)
        integer, intent(in) :: stat
        character(len=*), intent(in) :: ctx
        if (stat /= NF90_NOERR) then
            write(error_unit, '(A)') 'NetCDF error in ' // trim(ctx) // ': ' // trim(nf90_strerror(stat))
            error stop 1
        end if
    end subroutine check_nc

    logical function read_1d_coord(ncid_in, cname, out_vals)
        integer, intent(in) :: ncid_in
        character(len=*), intent(in) :: cname
        real(real64), allocatable, intent(out) :: out_vals(:)
        integer :: vid, nd, dids(NF90_MAX_VAR_DIMS), dlen, st

        read_1d_coord = .false.
        st = nf90_inq_varid(ncid_in, cname, vid)
        if (st /= NF90_NOERR) return
        call check_nc(nf90_inquire_variable(ncid_in, vid, ndims=nd, dimids=dids), 'inq coord')
        if (nd /= 1) return
        call check_nc(nf90_inquire_dimension(ncid_in, dids(1), len=dlen), 'inq coord len')
        allocate(out_vals(dlen))
        call check_nc(nf90_get_var(ncid_in, vid, out_vals), 'get coord')
        read_1d_coord = .true.
    end function read_1d_coord

    subroutine map_var_to_grib2_param(vname, pmeta)
        character(len=*), intent(in) :: vname
        type(grib2_product_t), intent(out) :: pmeta

        pmeta%discipline = 0
        select case (trim(vname))
        case ('temperature', 't', 't2m', 'temp')
            pmeta%param_category = 0
            pmeta%param_number = 0
            pmeta%surface_type = 1
        case ('pressure', 'pres', 'sp', 'msl')
            pmeta%param_category = 3
            pmeta%param_number = 0
            pmeta%surface_type = 1
        case ('u', 'u10', 'u_wind')
            pmeta%param_category = 2
            pmeta%param_number = 2
            pmeta%surface_type = 103
        case ('v', 'v10', 'v_wind')
            pmeta%param_category = 2
            pmeta%param_number = 3
            pmeta%surface_type = 103
        case ('precip', 'tp', 'rain')
            pmeta%param_category = 1
            pmeta%param_number = 8
            pmeta%surface_type = 1
        case default
            pmeta%param_category = 0
            pmeta%param_number = 0
            pmeta%surface_type = 1
        end select
    end subroutine map_var_to_grib2_param

end program netcdf2grib2
