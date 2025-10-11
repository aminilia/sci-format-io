program netcdf2zarr
    use, intrinsic :: iso_fortran_env, only: int8, int16, int32, int64, real32, real64, output_unit, error_unit
    use, intrinsic :: iso_c_binding, only: c_loc, c_f_pointer
    !$ use omp_lib
    use netcdf
    use json_writer_mod
    use zarr_v3_mod
    implicit none

    character(len=512) :: input_path, output_path, arg
    integer(int64) :: max_chunk_size
    integer :: nargs, i, pos_count, ios, num_threads
    integer :: ncid, nvars, varid, ndims, xtype, natts
    integer :: dimids_f(NF90_MAX_VAR_DIMS)
    character(len=NF90_MAX_NAME) :: var_name
    character(len=:), allocatable :: global_attrs_json, var_attrs_json

    max_chunk_size = 0_int64
    num_threads = 0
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
        else if (trim(arg) == '--chunk-size') then
            if (i + 1 > nargs) then
                write(error_unit, '(A)') 'Error: --chunk-size requires an integer argument'
                stop 1
            end if
            i = i + 1
            call get_command_argument(i, arg)
            read(arg, *, iostat=ios) max_chunk_size
            if (ios /= 0 .or. max_chunk_size < 1_int64) then
                write(error_unit, '(A)') 'Error: --chunk-size must be a positive integer'
                stop 1
            end if
        else if (trim(arg) == '--threads') then
            if (i + 1 > nargs) then
                write(error_unit, '(A)') 'Error: --threads requires a positive integer'
                stop 1
            end if
            i = i + 1
            call get_command_argument(i, arg)
            read(arg, *, iostat=ios) num_threads
            if (ios /= 0 .or. num_threads < 1) then
                write(error_unit, '(A)') 'Error: --threads must be >= 1'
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

    !$ if (num_threads > 0) call omp_set_num_threads(num_threads)

    call check_nc(nf90_open(trim(input_path), NF90_NOWRITE, ncid), 'nf90_open')

    global_attrs_json = read_attributes_json(ncid, NF90_GLOBAL, .false.)
    call zarr_write_root_group(trim(output_path), global_attrs_json)

    call check_nc(nf90_inquire(ncid, nVariables=nvars), 'nf90_inquire')

    do varid = 1, nvars
        call check_nc(nf90_inquire_variable(ncid, varid, name=var_name, xtype=xtype, &
                                            ndims=ndims, dimids=dimids_f, nAtts=natts), &
                      'nf90_inquire_variable')
        var_attrs_json = read_attributes_json(ncid, varid, .true.)
        call convert_variable(ncid, varid, trim(var_name), xtype, ndims, &
                              dimids_f(1:max(1, ndims)), max_chunk_size, &
                              trim(output_path), var_attrs_json)
    end do

    call check_nc(nf90_close(ncid), 'nf90_close')
    write(output_unit, '(A)') 'Done: ' // trim(output_path)

contains

    subroutine print_usage()
        write(error_unit, '(A)') 'Usage: netcdf2zarr_f90 <input.nc> <output.zarr> [--chunk-size N] [--threads N]'
        write(error_unit, '(A)') ''
        write(error_unit, '(A)') 'Options:'
        write(error_unit, '(A)') '  --chunk-size N   Maximum chunk extent along each dimension (default: 64)'
        write(error_unit, '(A)') '  --threads N      Number of OpenMP threads for parallel chunk writing (default: all cores)'
    end subroutine print_usage

    subroutine check_nc(status, context)
        integer, intent(in) :: status
        character(len=*), intent(in) :: context
        if (status /= NF90_NOERR) then
            write(error_unit, '(A)') 'NetCDF error in ' // trim(context) // ': ' // trim(nf90_strerror(status))
            error stop 1
        end if
    end subroutine check_nc

    function read_attributes_json(ncid_in, varid_in, skip_fill) result(json)
        integer, intent(in) :: ncid_in, varid_in
        logical, intent(in) :: skip_fill
        character(len=:), allocatable :: json

        integer :: natts_loc, a, att_type, att_len, count_written, status
        character(len=NF90_MAX_NAME) :: att_name
        character(len=:), allocatable :: str_val, val_json
        character(len=1), parameter :: nl = new_line('a')
        integer(int8), allocatable :: i1_vals(:)
        integer(int16), allocatable :: i2_vals(:)
        integer(int32), allocatable :: i4_vals(:)
        integer(int64), allocatable :: i8_vals(:)
        real(real32), allocatable :: r4_vals(:)
        real(real64), allocatable :: r8_vals(:)
        integer :: k, actual_len

        if (varid_in == NF90_GLOBAL) then
            call check_nc(nf90_inquire(ncid_in, nAttributes=natts_loc), 'nf90_inquire(nAttributes)')
        else
            call check_nc(nf90_inquire_variable(ncid_in, varid_in, nAtts=natts_loc), 'nf90_inquire_variable(nAtts)')
        end if

        if (natts_loc == 0) then
            json = '{}'
            return
        end if

        json = '{'
        count_written = 0

        do a = 1, natts_loc
            call check_nc(nf90_inq_attname(ncid_in, varid_in, a, att_name), 'nf90_inq_attname')
            if (skip_fill .and. trim(att_name) == '_FillValue') cycle

            call check_nc(nf90_inquire_attribute(ncid_in, varid_in, trim(att_name), &
                                                 xtype=att_type, len=att_len), 'nf90_inquire_attribute')

            val_json = ''
            if (att_len == 0) then
                val_json = '""'
            else
                select case (att_type)
                case (NF90_CHAR)
                    allocate(character(len=att_len) :: str_val)
                    call check_nc(nf90_get_att(ncid_in, varid_in, trim(att_name), str_val), 'nf90_get_att(char)')
                    actual_len = att_len
                    do while (actual_len > 0)
                        if (iachar(str_val(actual_len:actual_len)) == 0) then
                            actual_len = actual_len - 1
                        else
                            exit
                        end if
                    end do
                    val_json = json_escape(str_val(1:actual_len))
                    deallocate(str_val)

                case (NF90_BYTE)
                    allocate(i1_vals(att_len))
                    call check_nc(nf90_get_att(ncid_in, varid_in, trim(att_name), i1_vals), 'nf90_get_att(i1)')
                    if (att_len == 1) then
                        val_json = int32_to_str(int(i1_vals(1), int32))
                    else
                        val_json = '['
                        do k = 1, att_len
                            if (k > 1) val_json = val_json // ', '
                            val_json = val_json // int32_to_str(int(i1_vals(k), int32))
                        end do
                        val_json = val_json // ']'
                    end if
                    deallocate(i1_vals)

                case (NF90_SHORT)
                    allocate(i2_vals(att_len))
                    call check_nc(nf90_get_att(ncid_in, varid_in, trim(att_name), i2_vals), 'nf90_get_att(i2)')
                    if (att_len == 1) then
                        val_json = int32_to_str(int(i2_vals(1), int32))
                    else
                        val_json = '['
                        do k = 1, att_len
                            if (k > 1) val_json = val_json // ', '
                            val_json = val_json // int32_to_str(int(i2_vals(k), int32))
                        end do
                        val_json = val_json // ']'
                    end if
                    deallocate(i2_vals)

                case (NF90_INT)
                    allocate(i4_vals(att_len))
                    call check_nc(nf90_get_att(ncid_in, varid_in, trim(att_name), i4_vals), 'nf90_get_att(i4)')
                    if (att_len == 1) then
                        val_json = int32_to_str(i4_vals(1))
                    else
                        val_json = '['
                        do k = 1, att_len
                            if (k > 1) val_json = val_json // ', '
                            val_json = val_json // int32_to_str(i4_vals(k))
                        end do
                        val_json = val_json // ']'
                    end if
                    deallocate(i4_vals)

                case (NF90_INT64)
                    allocate(i8_vals(att_len))
                    status = nf90_get_att(ncid_in, varid_in, trim(att_name), i8_vals)
                    call check_nc(status, 'nf90_get_att(i8)')
                    if (att_len == 1) then
                        val_json = int64_to_str(i8_vals(1))
                    else
                        val_json = '['
                        do k = 1, att_len
                            if (k > 1) val_json = val_json // ', '
                            val_json = val_json // int64_to_str(i8_vals(k))
                        end do
                        val_json = val_json // ']'
                    end if
                    deallocate(i8_vals)

                case (NF90_FLOAT)
                    allocate(r4_vals(att_len))
                    call check_nc(nf90_get_att(ncid_in, varid_in, trim(att_name), r4_vals), 'nf90_get_att(r4)')
                    if (att_len == 1) then
                        val_json = real32_to_json(r4_vals(1))
                    else
                        val_json = '['
                        do k = 1, att_len
                            if (k > 1) val_json = val_json // ', '
                            val_json = val_json // real32_to_json(r4_vals(k))
                        end do
                        val_json = val_json // ']'
                    end if
                    deallocate(r4_vals)

                case (NF90_DOUBLE)
                    allocate(r8_vals(att_len))
                    call check_nc(nf90_get_att(ncid_in, varid_in, trim(att_name), r8_vals), 'nf90_get_att(r8)')
                    if (att_len == 1) then
                        val_json = real64_to_json(r8_vals(1))
                    else
                        val_json = '['
                        do k = 1, att_len
                            if (k > 1) val_json = val_json // ', '
                            val_json = val_json // real64_to_json(r8_vals(k))
                        end do
                        val_json = val_json // ']'
                    end if
                    deallocate(r8_vals)

                case default
                    cycle
                end select
            end if

            if (count_written > 0) then
                json = json // ','
            end if
            json = json // nl // '    ' // json_escape(trim(att_name)) // ': ' // val_json
            count_written = count_written + 1
        end do

        if (count_written == 0) then
            json = '{}'
        else
            json = json // nl // '  }'
        end if
    end function read_attributes_json

    subroutine get_fill_info(ncid_in, varid_in, xtype_in, fill_json, fill_bytes)
        integer, intent(in) :: ncid_in, varid_in, xtype_in
        character(len=:), allocatable, intent(out) :: fill_json
        integer(int8), allocatable, intent(out) :: fill_bytes(:)

        integer :: status, att_len
        logical :: has_fill
        integer(int8) :: v_i1
        integer(int16) :: v_i2
        integer(int32) :: v_i4
        integer(int64) :: v_i8
        real(real32) :: v_r4
        real(real64) :: v_r8

        status = nf90_inquire_attribute(ncid_in, varid_in, '_FillValue', len=att_len)
        has_fill = (status == NF90_NOERR .and. att_len == 1)

        select case (xtype_in)
        case (NF90_BYTE)
            v_i1 = 0_int8
            if (has_fill) call check_nc(nf90_get_att(ncid_in, varid_in, '_FillValue', v_i1), 'get _FillValue(i1)')
            allocate(fill_bytes(1))
            fill_bytes = transfer(v_i1, fill_bytes)
            fill_json = int32_to_str(int(v_i1, int32))

        case (NF90_SHORT)
            v_i2 = 0_int16
            if (has_fill) call check_nc(nf90_get_att(ncid_in, varid_in, '_FillValue', v_i2), 'get _FillValue(i2)')
            allocate(fill_bytes(2))
            fill_bytes = transfer(v_i2, fill_bytes)
            fill_json = int32_to_str(int(v_i2, int32))

        case (NF90_INT)
            v_i4 = 0_int32
            if (has_fill) call check_nc(nf90_get_att(ncid_in, varid_in, '_FillValue', v_i4), 'get _FillValue(i4)')
            allocate(fill_bytes(4))
            fill_bytes = transfer(v_i4, fill_bytes)
            fill_json = int32_to_str(v_i4)

        case (NF90_INT64)
            v_i8 = 0_int64
            if (has_fill) call check_nc(nf90_get_att(ncid_in, varid_in, '_FillValue', v_i8), 'get _FillValue(i8)')
            allocate(fill_bytes(8))
            fill_bytes = transfer(v_i8, fill_bytes)
            fill_json = int64_to_str(v_i8)

        case (NF90_FLOAT)
            v_r4 = 0.0_real32
            if (has_fill) call check_nc(nf90_get_att(ncid_in, varid_in, '_FillValue', v_r4), 'get _FillValue(r4)')
            allocate(fill_bytes(4))
            fill_bytes = transfer(v_r4, fill_bytes)
            fill_json = real32_to_json(v_r4)

        case (NF90_DOUBLE)
            v_r8 = 0.0_real64
            if (has_fill) call check_nc(nf90_get_att(ncid_in, varid_in, '_FillValue', v_r8), 'get _FillValue(r8)')
            allocate(fill_bytes(8))
            fill_bytes = transfer(v_r8, fill_bytes)
            fill_json = real64_to_json(v_r8)

        case default
            allocate(fill_bytes(1))
            fill_bytes = 0_int8
            fill_json = '0'
        end select
    end subroutine get_fill_info

    subroutine read_hyperslab_bytes(ncid_in, varid_in, xtype_in, ndims_in, start_f, count_f, n_elems, out_bytes)
        integer, intent(in) :: ncid_in, varid_in, xtype_in, ndims_in
        integer, intent(in) :: start_f(:), count_f(:)
        integer(int64), intent(in) :: n_elems
        integer(int8), allocatable, intent(out) :: out_bytes(:)

        integer(int8), allocatable, target :: buf_i1(:)
        integer(int16), allocatable, target :: buf_i2(:)
        integer(int32), allocatable, target :: buf_i4(:)
        integer(int64), allocatable, target :: buf_i8(:)
        real(real32), allocatable, target :: buf_r4(:)
        real(real64), allocatable, target :: buf_r8(:)
        integer(int8), pointer :: byte_view(:)

        select case (xtype_in)
        case (NF90_BYTE)
            allocate(buf_i1(n_elems))
            if (ndims_in == 0) then
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i1(1)), 'nf90_get_var(0D i1)')
            else
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i1, start=start_f(1:ndims_in), &
                                           count=count_f(1:ndims_in)), 'nf90_get_var(i1)')
            end if
            allocate(out_bytes(n_elems))
            out_bytes = buf_i1
            deallocate(buf_i1)

        case (NF90_SHORT)
            allocate(buf_i2(n_elems))
            if (ndims_in == 0) then
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i2(1)), 'nf90_get_var(0D i2)')
            else
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i2, start=start_f(1:ndims_in), &
                                           count=count_f(1:ndims_in)), 'nf90_get_var(i2)')
            end if
            call c_f_pointer(c_loc(buf_i2(1)), byte_view, [n_elems * 2_int64])
            allocate(out_bytes(n_elems * 2_int64))
            out_bytes = byte_view
            deallocate(buf_i2)

        case (NF90_INT)
            allocate(buf_i4(n_elems))
            if (ndims_in == 0) then
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i4(1)), 'nf90_get_var(0D i4)')
            else
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i4, start=start_f(1:ndims_in), &
                                           count=count_f(1:ndims_in)), 'nf90_get_var(i4)')
            end if
            call c_f_pointer(c_loc(buf_i4(1)), byte_view, [n_elems * 4_int64])
            allocate(out_bytes(n_elems * 4_int64))
            out_bytes = byte_view
            deallocate(buf_i4)

        case (NF90_INT64)
            allocate(buf_i8(n_elems))
            if (ndims_in == 0) then
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i8(1)), 'nf90_get_var(0D i8)')
            else
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_i8, start=start_f(1:ndims_in), &
                                           count=count_f(1:ndims_in)), 'nf90_get_var(i8)')
            end if
            call c_f_pointer(c_loc(buf_i8(1)), byte_view, [n_elems * 8_int64])
            allocate(out_bytes(n_elems * 8_int64))
            out_bytes = byte_view
            deallocate(buf_i8)

        case (NF90_FLOAT)
            allocate(buf_r4(n_elems))
            if (ndims_in == 0) then
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_r4(1)), 'nf90_get_var(0D r4)')
            else
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_r4, start=start_f(1:ndims_in), &
                                           count=count_f(1:ndims_in)), 'nf90_get_var(r4)')
            end if
            call c_f_pointer(c_loc(buf_r4(1)), byte_view, [n_elems * 4_int64])
            allocate(out_bytes(n_elems * 4_int64))
            out_bytes = byte_view
            deallocate(buf_r4)

        case (NF90_DOUBLE)
            allocate(buf_r8(n_elems))
            if (ndims_in == 0) then
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_r8(1)), 'nf90_get_var(0D r8)')
            else
                call check_nc(nf90_get_var(ncid_in, varid_in, buf_r8, start=start_f(1:ndims_in), &
                                           count=count_f(1:ndims_in)), 'nf90_get_var(r8)')
            end if
            call c_f_pointer(c_loc(buf_r8(1)), byte_view, [n_elems * 8_int64])
            allocate(out_bytes(n_elems * 8_int64))
            out_bytes = byte_view
            deallocate(buf_r8)
        end select
    end subroutine read_hyperslab_bytes

    subroutine convert_variable(ncid_in, varid_in, vname, xtype_in, ndims_in, &
                                dimids_f_in, max_chunk, out_root, attrs_json)
        integer, intent(in) :: ncid_in, varid_in, xtype_in, ndims_in
        character(len=*), intent(in) :: vname, out_root, attrs_json
        integer, intent(in) :: dimids_f_in(:)
        integer(int64), intent(in) :: max_chunk

        character(len=16) :: dtype_str
        integer :: elem_bytes, d, d_c, dim_len_i
        integer(int64) :: shape_f(max(1, ndims_in)), shape_c(max(1, ndims_in))
        integer(int64) :: chunk_f(max(1, ndims_in)), chunk_c(max(1, ndims_in))
        integer(int64) :: num_chunks_f(max(1, ndims_in))
        integer(int64) :: chunk_idx_f(max(1, ndims_in)), chunk_idx_c(max(1, ndims_in))
        integer(int64) :: count64_f(max(1, ndims_in))
        integer :: start_f(max(1, ndims_in)), count_f(max(1, ndims_in))
        character(len=NF90_MAX_NAME) :: dim_names_c(max(1, ndims_in)), dname
        character(len=:), allocatable :: fill_json
        integer(int8), allocatable :: fill_bytes(:), raw_bytes(:), padded_bytes(:)
        integer(int64) :: total_chunks, chunk_elems, read_elems, c, e, off, rem, n_parent_dirs
        character(len=:), allocatable :: pdir, mkdir_batch
        logical :: empty_arr, is_full_chunk

        select case (xtype_in)
        case (NF90_BYTE)
            dtype_str = 'int8';    elem_bytes = 1
        case (NF90_SHORT)
            dtype_str = 'int16';   elem_bytes = 2
        case (NF90_INT)
            dtype_str = 'int32';   elem_bytes = 4
        case (NF90_INT64)
            dtype_str = 'int64';   elem_bytes = 8
        case (NF90_FLOAT)
            dtype_str = 'float32'; elem_bytes = 4
        case (NF90_DOUBLE)
            dtype_str = 'float64'; elem_bytes = 8
        case default
            write(error_unit, '(A,I0)') 'Warning: skipping variable "' // trim(vname) // &
                                        '" with unsupported NetCDF type ', xtype_in
            return
        end select

        ! NetCDF-Fortran returns dimensions in Fortran order (fastest-varying first),
        ! which is the reverse of C / Zarr v3 dimension order.
        do d = 1, ndims_in
            call check_nc(nf90_inquire_dimension(ncid_in, dimids_f_in(d), name=dname, len=dim_len_i), &
                          'nf90_inquire_dimension')
            d_c = ndims_in - d + 1
            shape_f(d) = int(dim_len_i, int64)
            shape_c(d_c) = shape_f(d)
            dim_names_c(d_c) = dname

            if (shape_f(d) == 0_int64) then
                chunk_f(d) = 1_int64
            else if (max_chunk > 0_int64) then
                chunk_f(d) = min(shape_f(d), max_chunk)
            else
                chunk_f(d) = min(shape_f(d), 64_int64)
            end if
            chunk_c(d_c) = chunk_f(d)
        end do

        call get_fill_info(ncid_in, varid_in, xtype_in, fill_json, fill_bytes)

        call zarr_write_array_meta(out_root, vname, trim(dtype_str), elem_bytes, &
                                   shape_c, chunk_c, dim_names_c, ndims_in, &
                                   fill_json, attrs_json)

        ! 0-D scalar variable
        if (ndims_in == 0) then
            start_f(1) = 1
            count_f(1) = 1
            call read_hyperslab_bytes(ncid_in, varid_in, xtype_in, 0, start_f, count_f, 1_int64, raw_bytes)
            chunk_idx_c(1) = 0_int64
            call zarr_write_chunk_bytes(out_root, vname, chunk_idx_c, 0, raw_bytes)
            deallocate(raw_bytes)
            write(output_unit, '(A)') 'Wrote 0-D array: ' // trim(vname) // ' (' // trim(dtype_str) // ')'
            return
        end if

        empty_arr = .false.
        total_chunks = 1_int64
        chunk_elems = 1_int64
        do d = 1, ndims_in
            if (shape_f(d) == 0_int64) then
                empty_arr = .true.
                exit
            end if
            num_chunks_f(d) = (shape_f(d) + chunk_f(d) - 1_int64) / chunk_f(d)
            total_chunks = total_chunks * num_chunks_f(d)
            chunk_elems = chunk_elems * chunk_f(d)
        end do

        if (empty_arr) then
            write(output_unit, '(A)') 'Wrote empty array: ' // trim(vname)
            return
        end if

        ! Pre-create all unique chunk parent directories in one batched call
        if (ndims_in == 1) then
            call ensure_dir(trim(out_root) // '/' // trim(vname) // '/c')
        else
            n_parent_dirs = total_chunks / num_chunks_f(1)
            mkdir_batch = ''
            do c = 0_int64, n_parent_dirs - 1_int64
                rem = c
                ! Outer Fortran dims 2..ndims_in correspond to C dims 1..ndims_in-1
                do d = 2, ndims_in
                    chunk_idx_f(d) = mod(rem, num_chunks_f(d))
                    rem = rem / num_chunks_f(d)
                end do
                pdir = trim(out_root) // '/' // trim(vname) // '/c'
                do d = ndims_in, 2, -1
                    pdir = pdir // '/' // int64_to_str(chunk_idx_f(d))
                end do
                if (len(mkdir_batch) > 0) mkdir_batch = mkdir_batch // ' '
                mkdir_batch = mkdir_batch // '"' // pdir // '"'
            end do
            call execute_command_line('mkdir -p ' // mkdir_batch, wait=.true.)
        end if

        !$omp parallel do schedule(dynamic) &
        !$omp   private(c, rem, d, chunk_idx_f, chunk_idx_c, start_f, count_f, count64_f, &
        !$omp           is_full_chunk, read_elems, raw_bytes, padded_bytes, e, off) &
        !$omp   shared(ncid_in, varid_in, xtype_in, ndims_in, num_chunks_f, shape_f, chunk_f, &
        !$omp          chunk_elems, elem_bytes, fill_bytes, out_root, vname, total_chunks)
        do c = 0_int64, total_chunks - 1_int64
            rem = c
            is_full_chunk = .true.
            read_elems = 1_int64
            do d = 1, ndims_in
                chunk_idx_f(d) = mod(rem, num_chunks_f(d))
                rem = rem / num_chunks_f(d)
                start_f(d) = int(chunk_idx_f(d) * chunk_f(d) + 1_int64)
                count64_f(d) = min(chunk_f(d), shape_f(d) - chunk_idx_f(d) * chunk_f(d))
                count_f(d) = int(count64_f(d))
                if (count64_f(d) /= chunk_f(d)) is_full_chunk = .false.
                read_elems = read_elems * count64_f(d)
                chunk_idx_c(ndims_in - d + 1) = chunk_idx_f(d)
            end do

            !$omp critical(nc_read)
            call read_hyperslab_bytes(ncid_in, varid_in, xtype_in, ndims_in, &
                                      start_f, count_f, read_elems, raw_bytes)
            !$omp end critical(nc_read)

            if (is_full_chunk) then
                call zarr_write_chunk_bytes(out_root, vname, chunk_idx_c, ndims_in, raw_bytes, create_parent=.false.)
            else
                allocate(padded_bytes(chunk_elems * int(elem_bytes, int64)))
                do e = 0_int64, chunk_elems - 1_int64
                    off = e * int(elem_bytes, int64)
                    padded_bytes(off + 1_int64 : off + int(elem_bytes, int64)) = fill_bytes(1:elem_bytes)
                end do
                call pad_chunk_fortran(raw_bytes, padded_bytes, count64_f, chunk_f, ndims_in, elem_bytes)
                call zarr_write_chunk_bytes(out_root, vname, chunk_idx_c, ndims_in, padded_bytes, create_parent=.false.)
                deallocate(padded_bytes)
            end if

            deallocate(raw_bytes)
        end do
        !$omp end parallel do

        write(output_unit, '(A,I0,A)') 'Wrote array: ' // trim(vname) // ' (' // trim(dtype_str) // ', ', &
                                       total_chunks, ' chunks)'
    end subroutine convert_variable

end program netcdf2zarr
