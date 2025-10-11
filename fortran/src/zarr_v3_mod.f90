module zarr_v3_mod
    use, intrinsic :: iso_fortran_env, only: int8, int16, int64, error_unit
    use json_writer_mod
    implicit none
    private

    public :: ensure_dir
    public :: is_little_endian
    public :: zarr_write_root_group
    public :: zarr_write_array_meta
    public :: zarr_write_chunk_bytes
    public :: pad_chunk_fortran

contains

    logical function is_little_endian()
        integer(int16), parameter :: test_val = 1_int16
        integer(int8) :: bytes(2)
        bytes = transfer(test_val, bytes)
        is_little_endian = (bytes(1) == 1_int8)
    end function is_little_endian

    subroutine ensure_dir(path)
        character(len=*), intent(in) :: path
        character(len=:), allocatable :: cmd
        integer :: exit_stat, cmd_stat

        if (len_trim(path) == 0) return

        ! Create directory tree (POSIX mkdir -p works on Linux, macOS, and WSL/MSYS2)
        cmd = 'mkdir -p "' // trim(path) // '"'
        call execute_command_line(cmd, wait=.true., exitstat=exit_stat, cmdstat=cmd_stat)
        if (cmd_stat /= 0 .or. exit_stat /= 0) then
            write(error_unit, '(A)') 'Error: failed to create directory: ' // trim(path)
            error stop 1
        end if
    end subroutine ensure_dir

    subroutine write_text_file(filepath, content)
        character(len=*), intent(in) :: filepath, content
        integer :: unit_num, ios

        open(newunit=unit_num, file=trim(filepath), status='replace', &
             action='write', form='formatted', iostat=ios)
        if (ios /= 0) then
            write(error_unit, '(A)') 'Error: failed to open file for writing: ' // trim(filepath)
            error stop 1
        end if
        write(unit_num, '(A)') content
        close(unit_num)
    end subroutine write_text_file

    subroutine zarr_write_root_group(root_dir, attrs_json)
        character(len=*), intent(in) :: root_dir
        character(len=*), intent(in) :: attrs_json
        character(len=:), allocatable :: json_text
        character(len=1), parameter :: nl = new_line('a')

        call ensure_dir(root_dir)

        json_text = '{' // nl // &
                    '  "zarr_format": 3,' // nl // &
                    '  "node_type": "group",' // nl // &
                    '  "attributes": ' // trim(attrs_json) // nl // &
                    '}'

        call write_text_file(trim(root_dir) // '/zarr.json', json_text)
    end subroutine zarr_write_root_group

    subroutine zarr_write_array_meta(root_dir, var_name, dtype_str, elem_bytes, &
                                     shape_c, chunk_shape_c, dim_names_c, ndims, &
                                     fill_json, attrs_json)
        character(len=*), intent(in) :: root_dir, var_name, dtype_str
        integer, intent(in) :: elem_bytes, ndims
        integer(int64), intent(in) :: shape_c(:), chunk_shape_c(:)
        character(len=*), intent(in) :: dim_names_c(:)
        character(len=*), intent(in) :: fill_json, attrs_json

        character(len=:), allocatable :: arr_dir, json_text, endian_str, bytes_codec_json
        character(len=1), parameter :: nl = new_line('a')

        arr_dir = trim(root_dir) // '/' // trim(var_name)
        call ensure_dir(arr_dir)

        if (elem_bytes > 1) then
            if (is_little_endian()) then
                endian_str = 'little'
            else
                endian_str = 'big'
            end if
            bytes_codec_json = '    {' // nl // &
                               '      "name": "bytes",' // nl // &
                               '      "configuration": {' // nl // &
                               '        "endian": "' // endian_str // '"' // nl // &
                               '      }' // nl // &
                               '    }'
        else
            bytes_codec_json = '    {' // nl // &
                               '      "name": "bytes"' // nl // &
                               '    }'
        end if

        json_text = '{' // nl // &
            '  "zarr_format": 3,' // nl // &
            '  "node_type": "array",' // nl // &
            '  "shape": ' // format_int_array(shape_c(1:ndims)) // ',' // nl // &
            '  "data_type": ' // json_escape(trim(dtype_str)) // ',' // nl // &
            '  "chunk_grid": {' // nl // &
            '    "name": "regular",' // nl // &
            '    "configuration": {' // nl // &
            '      "chunk_shape": ' // format_int_array(chunk_shape_c(1:ndims)) // nl // &
            '    }' // nl // &
            '  },' // nl // &
            '  "chunk_key_encoding": {' // nl // &
            '    "name": "default",' // nl // &
            '    "configuration": {' // nl // &
            '      "separator": "/"' // nl // &
            '    }' // nl // &
            '  },' // nl // &
            '  "fill_value": ' // trim(fill_json) // ',' // nl // &
            '  "codecs": [' // nl // &
            bytes_codec_json // nl // &
            '  ],' // nl // &
            '  "dimension_names": ' // format_str_array(dim_names_c, ndims) // ',' // nl // &
            '  "attributes": ' // trim(attrs_json) // nl // &
            '}'

        call write_text_file(arr_dir // '/zarr.json', json_text)
    end subroutine zarr_write_array_meta

    subroutine zarr_write_chunk_bytes(root_dir, var_name, chunk_idx_c, ndims, raw_bytes, create_parent)
        character(len=*), intent(in) :: root_dir, var_name
        integer(int64), intent(in) :: chunk_idx_c(:)
        integer, intent(in) :: ndims
        integer(int8), intent(in) :: raw_bytes(:)
        logical, intent(in), optional :: create_parent

        character(len=:), allocatable :: parent_dir, chunk_path
        integer :: d, unit_num, ios
        logical :: do_mkdir

        do_mkdir = .true.
        if (present(create_parent)) do_mkdir = create_parent

        if (ndims == 0) then
            parent_dir = trim(root_dir) // '/' // trim(var_name)
            chunk_path = parent_dir // '/c'
        else
            parent_dir = trim(root_dir) // '/' // trim(var_name) // '/c'
            do d = 1, ndims - 1
                parent_dir = parent_dir // '/' // int64_to_str(chunk_idx_c(d))
            end do
            chunk_path = parent_dir // '/' // int64_to_str(chunk_idx_c(ndims))
        end if

        if (do_mkdir) call ensure_dir(parent_dir)

        open(newunit=unit_num, file=chunk_path, access='stream', form='unformatted', &
             status='replace', action='write', iostat=ios)
        if (ios /= 0) then
            write(error_unit, '(A)') 'Error: failed to open chunk file: ' // chunk_path
            error stop 1
        end if
        write(unit_num, iostat=ios) raw_bytes
        if (ios /= 0) then
            write(error_unit, '(A)') 'Error: failed writing chunk file: ' // chunk_path
            error stop 1
        end if
        close(unit_num)
    end subroutine zarr_write_chunk_bytes

    ! Copy an N-D sub-block (Fortran column-major order: dim 1 is fastest varying)
    ! from src_bytes (shape count_f) into dst_bytes (shape chunk_f, pre-filled with fill_value).
    subroutine pad_chunk_fortran(src_bytes, dst_bytes, count_f, chunk_f, ndims, elem_bytes)
        integer(int8), intent(in) :: src_bytes(:)
        integer(int8), intent(inout) :: dst_bytes(:)
        integer(int64), intent(in) :: count_f(:), chunk_f(:)
        integer, intent(in) :: ndims, elem_bytes

        integer(int64) :: inner_bytes, outer_stripes, total_src_elems
        integer(int64) :: dst_strides(ndims), coords(ndims)
        integer(int64) :: s, dst_elem_off, src_byte_off, dst_byte_off
        integer :: d

        if (ndims == 0) then
            dst_bytes(1:elem_bytes) = src_bytes(1:elem_bytes)
            return
        end if

        total_src_elems = 1_int64
        do d = 1, ndims
            total_src_elems = total_src_elems * count_f(d)
        end do
        if (total_src_elems == 0_int64) return

        inner_bytes = count_f(1) * int(elem_bytes, int64)
        outer_stripes = total_src_elems / count_f(1)

        dst_strides(1) = 1_int64
        do d = 2, ndims
            dst_strides(d) = dst_strides(d - 1) * chunk_f(d - 1)
        end do

        coords = 0_int64
        do s = 0_int64, outer_stripes - 1_int64
            dst_elem_off = 0_int64
            do d = 2, ndims
                dst_elem_off = dst_elem_off + coords(d) * dst_strides(d)
            end do
            src_byte_off = s * inner_bytes
            dst_byte_off = dst_elem_off * int(elem_bytes, int64)

            dst_bytes(dst_byte_off + 1_int64 : dst_byte_off + inner_bytes) = &
                src_bytes(src_byte_off + 1_int64 : src_byte_off + inner_bytes)

            ! Increment multi-index over dimensions [2 .. ndims]
            do d = 2, ndims
                coords(d) = coords(d) + 1_int64
                if (coords(d) < count_f(d)) exit
                coords(d) = 0_int64
            end do
        end do
    end subroutine pad_chunk_fortran

end module zarr_v3_mod
