module grib2_writer_mod
    use, intrinsic :: iso_fortran_env, only: int8, int16, int32, int64, real32, real64, error_unit
    use, intrinsic :: iso_c_binding, only: c_ptr, c_null_ptr, c_size_t, c_int, c_loc
    use, intrinsic :: ieee_arithmetic, only: ieee_is_nan
    implicit none
    private

    public :: GRIB2_PACKING_SIMPLE, GRIB2_PACKING_CCSDS
    public :: grib2_grid_t
    public :: grib2_product_t
    public :: grib2_file_t
    public :: grib2_open, grib2_write_message, grib2_close

    integer, parameter :: GRIB2_PACKING_SIMPLE = 0
    integer, parameter :: GRIB2_PACKING_CCSDS  = 42

    type, bind(C) :: aec_stream_t
        type(c_ptr) :: next_in = c_null_ptr
        integer(c_size_t) :: avail_in = 0_c_size_t
        integer(c_size_t) :: total_in = 0_c_size_t
        type(c_ptr) :: next_out = c_null_ptr
        integer(c_size_t) :: avail_out = 0_c_size_t
        integer(c_size_t) :: total_out = 0_c_size_t
        integer(c_int) :: bits_per_sample = 0_c_int
        integer(c_int) :: block_size = 0_c_int
        integer(c_int) :: rsi = 0_c_int
        integer(c_int) :: flags = 0_c_int
        type(c_ptr) :: state = c_null_ptr
    end type aec_stream_t

    interface
        function aec_buffer_encode(strm) bind(C, name='aec_buffer_encode') result(res)
            import :: aec_stream_t, c_int
            type(aec_stream_t), intent(inout) :: strm
            integer(c_int) :: res
        end function aec_buffer_encode
    end interface

    type :: grib2_grid_t
        integer(int32) :: ni = 0
        integer(int32) :: nj = 0
        real(real64) :: la1 = 0.0_real64
        real(real64) :: lo1 = 0.0_real64
        real(real64) :: la2 = 0.0_real64
        real(real64) :: lo2 = 0.0_real64
        real(real64) :: di = 0.0_real64
        real(real64) :: dj = 0.0_real64
        logical :: scan_pos_j = .true.
    end type grib2_grid_t

    type :: grib2_product_t
        integer :: discipline = 0
        integer :: param_category = 0
        integer :: param_number = 0
        integer :: year = 2026
        integer :: month = 1
        integer :: day = 1
        integer :: hour = 0
        integer :: minute = 0
        integer :: second = 0
        integer(int32) :: forecast_hours = 0
        integer :: surface_type = 1
        integer :: bits_per_value = 16
        integer :: packing = GRIB2_PACKING_SIMPLE
    end type grib2_product_t

    type :: grib2_file_t
        integer :: unit_num = -1
        integer(int64) :: msg_count = 0_int64
        integer(int64) :: total_bytes = 0_int64
    end type grib2_file_t

contains

    subroutine grib2_open(gf, path)
        type(grib2_file_t), intent(out) :: gf
        character(len=*), intent(in) :: path
        integer :: ios

        open(newunit=gf%unit_num, file=trim(path), access='stream', form='unformatted', &
             status='replace', action='write', iostat=ios)
        if (ios /= 0) then
            write(error_unit, '(A)') 'Error: failed to open GRIB2 output file: ' // trim(path)
            error stop 1
        end if
        gf%msg_count = 0_int64
        gf%total_bytes = 0_int64
    end subroutine grib2_open

    subroutine grib2_close(gf)
        type(grib2_file_t), intent(inout) :: gf
        if (gf%unit_num /= -1) then
            close(gf%unit_num)
            gf%unit_num = -1
        end if
    end subroutine grib2_close

    pure function to_byte(val) result(b)
        integer(int64), intent(in) :: val
        integer(int8) :: b
        integer(int64) :: u
        u = iand(val, 255_int64)
        if (u >= 128_int64) then
            b = int(u - 256_int64, int8)
        else
            b = int(u, int8)
        end if
    end function to_byte

    subroutine put_u8(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        integer, intent(in) :: v
        pos = pos + 1_int64
        buf(pos) = to_byte(int(v, int64))
    end subroutine put_u8

    subroutine put_u16_be(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        integer, intent(in) :: v
        integer(int64) :: u
        u = int(v, int64)
        buf(pos + 1_int64) = to_byte(ishft(u, -8))
        buf(pos + 2_int64) = to_byte(u)
        pos = pos + 2_int64
    end subroutine put_u16_be

    subroutine put_u32_be(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        integer(int64), intent(in) :: v
        buf(pos + 1_int64) = to_byte(ishft(v, -24))
        buf(pos + 2_int64) = to_byte(ishft(v, -16))
        buf(pos + 3_int64) = to_byte(ishft(v, -8))
        buf(pos + 4_int64) = to_byte(v)
        pos = pos + 4_int64
    end subroutine put_u32_be

    subroutine put_u64_be(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        integer(int64), intent(in) :: v
        integer :: k
        do k = 1, 8
            buf(pos + int(k, int64)) = to_byte(ishft(v, -8 * (8 - k)))
        end do
        pos = pos + 8_int64
    end subroutine put_u64_be

    subroutine put_grib_i16_be(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        integer, intent(in) :: v
        integer(int64) :: enc
        if (v < 0) then
            enc = ior(32768_int64, int(-v, int64))
        else
            enc = int(v, int64)
        end if
        buf(pos + 1_int64) = to_byte(ishft(enc, -8))
        buf(pos + 2_int64) = to_byte(enc)
        pos = pos + 2_int64
    end subroutine put_grib_i16_be

    subroutine put_grib_i32_be(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        integer(int64), intent(in) :: v
        integer(int64) :: enc
        if (v < 0_int64) then
            enc = ior(2147483648_int64, -v)
        else
            enc = v
        end if
        call put_u32_be(buf, pos, enc)
    end subroutine put_grib_i32_be

    subroutine put_f32_be(buf, pos, v)
        integer(int8), intent(inout) :: buf(:)
        integer(int64), intent(inout) :: pos
        real(real32), intent(in) :: v
        integer(int32) :: bits
        integer(int64) :: u
        bits = transfer(v, bits)
        u = iand(int(bits, int64), 4294967295_int64)
        call put_u32_be(buf, pos, u)
    end subroutine put_f32_be

    pure function normalize_lon_360(lon) result(res)
        real(real64), intent(in) :: lon
        real(real64) :: res
        res = modulo(lon, 360.0_real64)
        if (res < 0.0_real64) res = res + 360.0_real64
    end function normalize_lon_360

    subroutine pack_bits_be(vals, n_vals, nbits, out_bytes)
        integer(int64), intent(in) :: vals(:)
        integer(int64), intent(in) :: n_vals
        integer, intent(in) :: nbits
        integer(int8), intent(out) :: out_bytes(:)

        integer(int64) :: i, byte_idx, cur, v
        integer :: b, bit_count

        out_bytes = 0_int8
        byte_idx = 0_int64
        cur = 0_int64
        bit_count = 0

        do i = 1_int64, n_vals
            v = vals(i)
            do b = nbits - 1, 0, -1
                cur = ior(ishft(cur, 1), iand(ishft(v, -b), 1_int64))
                bit_count = bit_count + 1
                if (bit_count == 8) then
                    byte_idx = byte_idx + 1_int64
                    out_bytes(byte_idx) = to_byte(cur)
                    cur = 0_int64
                    bit_count = 0
                end if
            end do
        end do

        if (bit_count > 0) then
            cur = ishft(cur, 8 - bit_count)
            byte_idx = byte_idx + 1_int64
            out_bytes(byte_idx) = to_byte(cur)
        end if
    end subroutine pack_bits_be

    subroutine encode_ccsds_f90(qvals, n_vals, bpv, flags, blk_size, rsi, out_bytes, out_len)
        integer(int64), intent(in) :: qvals(:)
        integer(int64), intent(in) :: n_vals
        integer, intent(in) :: bpv, flags, blk_size, rsi
        integer(int8), allocatable, intent(out) :: out_bytes(:)
        integer(int64), intent(out) :: out_len

        integer(int64) :: sample_bytes, in_len, cap, i
        integer(int8), allocatable, target :: in_buf(:), tmp_out(:)
        type(aec_stream_t) :: strm
        integer(c_int) :: rc

        if (bpv <= 8) then
            sample_bytes = 1_int64
        else if (bpv <= 16) then
            sample_bytes = 2_int64
        else
            sample_bytes = 3_int64
        end if

        in_len = n_vals * sample_bytes
        allocate(in_buf(in_len))

        if (sample_bytes == 1_int64) then
            do i = 1_int64, n_vals
                in_buf(i) = to_byte(qvals(i))
            end do
        else if (sample_bytes == 2_int64) then
            do i = 1_int64, n_vals
                in_buf(2_int64 * i - 1_int64) = to_byte(ishft(qvals(i), -8))
                in_buf(2_int64 * i)           = to_byte(qvals(i))
            end do
        else
            do i = 1_int64, n_vals
                in_buf(3_int64 * i - 2_int64) = to_byte(ishft(qvals(i), -16))
                in_buf(3_int64 * i - 1_int64) = to_byte(ishft(qvals(i), -8))
                in_buf(3_int64 * i)           = to_byte(qvals(i))
            end do
        end if

        cap = in_len * 2_int64 + 1024_int64
        allocate(tmp_out(cap))

        strm%next_in = c_loc(in_buf(1))
        strm%avail_in = int(in_len, c_size_t)
        strm%total_in = 0_c_size_t
        strm%next_out = c_loc(tmp_out(1))
        strm%avail_out = int(cap, c_size_t)
        strm%total_out = 0_c_size_t
        strm%bits_per_sample = int(bpv, c_int)
        strm%block_size = int(blk_size, c_int)
        strm%rsi = int(rsi, c_int)
        strm%flags = int(flags, c_int)
        strm%state = c_null_ptr

        rc = aec_buffer_encode(strm)
        if (rc /= 0_c_int) then
            write(error_unit, '(A,I0)') 'Error: libaec aec_buffer_encode failed with code ', rc
            error stop 1
        end if

        out_len = int(strm%total_out, int64)
        allocate(out_bytes(out_len))
        out_bytes(1:out_len) = tmp_out(1:out_len)

        deallocate(in_buf, tmp_out)
    end subroutine encode_ccsds_f90

    subroutine grib2_write_message(gf, grid, meta, values, has_fill, fill_value)
        type(grib2_file_t), intent(inout) :: gf
        type(grib2_grid_t), intent(in) :: grid
        type(grib2_product_t), intent(in) :: meta
        real(real64), intent(in) :: values(:)
        logical, intent(in) :: has_fill
        real(real64), intent(in) :: fill_value

        integer, parameter :: CCSDS_FLAGS = 14, CCSDS_BLK = 32, CCSDS_RSI = 128

        integer(int64) :: npts, n_valid, i, k, max_int, q
        logical :: use_bitmap, is_missing
        integer(int64), allocatable :: valid_mask(:), quant_vals(:)
        real(real64) :: min_val, max_val, span, inv_scale, raw_e
        real(real32) :: ref_val
        integer :: bpv, binary_scale, clamped_e, scan_mode, ios, tmpl_num
        integer(int64) :: bmap_bytes, sec5_len, sec6_len, data_bytes, sec7_len, total_len, pos
        integer(int8), allocatable :: bmap_packed(:), data_packed(:), msg(:)

        npts = int(grid%ni, int64) * int(grid%nj, int64)
        if (size(values, kind=int64) /= npts) then
            write(error_unit, '(A)') 'Error: GRIB2 field size does not match ni * nj'
            error stop 1
        end if

        allocate(valid_mask(npts))
        valid_mask = 1_int64
        n_valid = 0_int64
        min_val = huge(1.0_real64)
        max_val = -huge(1.0_real64)

        do i = 1_int64, npts
            is_missing = ieee_is_nan(values(i))
            if (.not. is_missing .and. has_fill) then
                if (abs(values(i) - fill_value) <= 0.0_real64) is_missing = .true.
            end if
            if (is_missing) then
                valid_mask(i) = 0_int64
            else
                n_valid = n_valid + 1_int64
                if (values(i) < min_val) min_val = values(i)
                if (values(i) > max_val) max_val = values(i)
            end if
        end do

        use_bitmap = (n_valid < npts)

        if (n_valid > 0_int64) then
            ref_val = real(min_val, real32)
            if (real(ref_val, real64) > min_val) then
                ref_val = nearest(ref_val, -1.0_real32)
            end if
            span = max_val - real(ref_val, real64)
        else
            ref_val = 0.0_real32
            span = 0.0_real64
        end if

        bpv = meta%bits_per_value
        binary_scale = 0
        if (n_valid == 0_int64 .or. span <= 0.0_real64) then
            bpv = 0
            data_bytes = 0_int64
            allocate(data_packed(0))
        else
            max_int = ishft(1_int64, bpv) - 1_int64
            raw_e = log(span / real(max_int, real64)) / log(2.0_real64)
            clamped_e = max(-126, min(126, ceiling(raw_e)))
            binary_scale = clamped_e
            inv_scale = scale(1.0_real64, -clamped_e)

            allocate(quant_vals(n_valid))
            k = 0_int64
            do i = 1_int64, npts
                if (valid_mask(i) == 0_int64) cycle
                k = k + 1_int64
                q = nint((values(i) - real(ref_val, real64)) * inv_scale, int64)
                if (q < 0_int64) q = 0_int64
                if (q > max_int) q = max_int
                quant_vals(k) = q
            end do

            if (meta%packing == GRIB2_PACKING_CCSDS) then
                call encode_ccsds_f90(quant_vals, n_valid, bpv, CCSDS_FLAGS, CCSDS_BLK, CCSDS_RSI, &
                                      data_packed, data_bytes)
            else
                data_bytes = (n_valid * int(bpv, int64) + 7_int64) / 8_int64
                allocate(data_packed(data_bytes))
                call pack_bits_be(quant_vals, n_valid, bpv, data_packed)
            end if
            deallocate(quant_vals)
        end if

        if (meta%packing == GRIB2_PACKING_CCSDS) then
            tmpl_num = 42
            sec5_len = 25_int64
        else
            tmpl_num = 0
            sec5_len = 21_int64
        end if

        if (use_bitmap) then
            bmap_bytes = (npts + 7_int64) / 8_int64
            allocate(bmap_packed(bmap_bytes))
            call pack_bits_be(valid_mask, npts, 1, bmap_packed)
            sec6_len = 6_int64 + bmap_bytes
        else
            bmap_bytes = 0_int64
            sec6_len = 6_int64
        end if

        sec7_len = 5_int64 + data_bytes
        total_len = 16_int64 + 21_int64 + 72_int64 + 34_int64 + sec5_len + sec6_len + sec7_len + 4_int64

        allocate(msg(total_len))
        pos = 0_int64

        ! Section 0: Indicator (16 bytes)
        call put_u8(msg, pos, iachar('G'))
        call put_u8(msg, pos, iachar('R'))
        call put_u8(msg, pos, iachar('I'))
        call put_u8(msg, pos, iachar('B'))
        call put_u8(msg, pos, 0)
        call put_u8(msg, pos, 0)
        call put_u8(msg, pos, meta%discipline)
        call put_u8(msg, pos, 2)
        call put_u64_be(msg, pos, total_len)

        ! Section 1: Identification (21 bytes)
        call put_u32_be(msg, pos, 21_int64)
        call put_u8(msg, pos, 1)
        call put_u16_be(msg, pos, 7)
        call put_u16_be(msg, pos, 0)
        call put_u8(msg, pos, 2)
        call put_u8(msg, pos, 1)
        call put_u8(msg, pos, 1)
        call put_u16_be(msg, pos, meta%year)
        call put_u8(msg, pos, meta%month)
        call put_u8(msg, pos, meta%day)
        call put_u8(msg, pos, meta%hour)
        call put_u8(msg, pos, meta%minute)
        call put_u8(msg, pos, meta%second)
        call put_u8(msg, pos, 0)
        call put_u8(msg, pos, 1)

        ! Section 3: Grid Definition, Template 3.0 Lat/Lon (72 bytes)
        call put_u32_be(msg, pos, 72_int64)
        call put_u8(msg, pos, 3)
        call put_u8(msg, pos, 0)
        call put_u32_be(msg, pos, npts)
        call put_u8(msg, pos, 0)
        call put_u8(msg, pos, 0)
        call put_u16_be(msg, pos, 0)
        call put_u8(msg, pos, 6)
        call put_u8(msg, pos, 0); call put_u32_be(msg, pos, 0_int64)
        call put_u8(msg, pos, 0); call put_u32_be(msg, pos, 0_int64)
        call put_u8(msg, pos, 0); call put_u32_be(msg, pos, 0_int64)
        call put_u32_be(msg, pos, int(grid%ni, int64))
        call put_u32_be(msg, pos, int(grid%nj, int64))
        call put_u32_be(msg, pos, 0_int64)
        call put_u32_be(msg, pos, 0_int64)
        call put_grib_i32_be(msg, pos, nint(grid%la1 * 1.0e6_real64, int64))
        call put_u32_be(msg, pos, nint(normalize_lon_360(grid%lo1) * 1.0e6_real64, int64))
        call put_u8(msg, pos, 48)
        call put_grib_i32_be(msg, pos, nint(grid%la2 * 1.0e6_real64, int64))
        call put_u32_be(msg, pos, nint(normalize_lon_360(grid%lo2) * 1.0e6_real64, int64))
        call put_u32_be(msg, pos, nint(abs(grid%di) * 1.0e6_real64, int64))
        call put_u32_be(msg, pos, nint(abs(grid%dj) * 1.0e6_real64, int64))
        if (grid%scan_pos_j) then
            scan_mode = 64
        else
            scan_mode = 0
        end if
        call put_u8(msg, pos, scan_mode)

        ! Section 4: Product Definition, Template 4.0 (34 bytes)
        call put_u32_be(msg, pos, 34_int64)
        call put_u8(msg, pos, 4)
        call put_u16_be(msg, pos, 0)
        call put_u16_be(msg, pos, 0)
        call put_u8(msg, pos, meta%param_category)
        call put_u8(msg, pos, meta%param_number)
        call put_u8(msg, pos, 2)
        call put_u8(msg, pos, 0)
        call put_u8(msg, pos, 0)
        call put_u16_be(msg, pos, 0)
        call put_u8(msg, pos, 0)
        call put_u8(msg, pos, 1)
        call put_u32_be(msg, pos, int(meta%forecast_hours, int64))
        call put_u8(msg, pos, meta%surface_type)
        call put_u8(msg, pos, 0)
        call put_u32_be(msg, pos, 0_int64)
        call put_u8(msg, pos, 255)
        call put_u8(msg, pos, 0)
        call put_u32_be(msg, pos, 0_int64)

        ! Section 5: Data Representation (Template 5.0 Simple or 5.42 CCSDS)
        call put_u32_be(msg, pos, sec5_len)
        call put_u8(msg, pos, 5)
        call put_u32_be(msg, pos, n_valid)
        call put_u16_be(msg, pos, tmpl_num)
        call put_f32_be(msg, pos, ref_val)
        call put_grib_i16_be(msg, pos, binary_scale)
        call put_grib_i16_be(msg, pos, 0)
        call put_u8(msg, pos, bpv)
        call put_u8(msg, pos, 0)
        if (meta%packing == GRIB2_PACKING_CCSDS) then
            call put_u8(msg, pos, CCSDS_FLAGS)
            call put_u8(msg, pos, CCSDS_BLK)
            call put_u16_be(msg, pos, CCSDS_RSI)
        end if

        ! Section 6: Bit-Map Section
        call put_u32_be(msg, pos, sec6_len)
        call put_u8(msg, pos, 6)
        if (use_bitmap) then
            call put_u8(msg, pos, 0)
            msg(pos + 1_int64 : pos + bmap_bytes) = bmap_packed(1:bmap_bytes)
            pos = pos + bmap_bytes
            deallocate(bmap_packed)
        else
            call put_u8(msg, pos, 255)
        end if

        ! Section 7: Data Section
        call put_u32_be(msg, pos, sec7_len)
        call put_u8(msg, pos, 7)
        if (data_bytes > 0_int64) then
            msg(pos + 1_int64 : pos + data_bytes) = data_packed(1:data_bytes)
            pos = pos + data_bytes
        end if

        ! Section 8: End Section (4 bytes)
        call put_u8(msg, pos, iachar('7'))
        call put_u8(msg, pos, iachar('7'))
        call put_u8(msg, pos, iachar('7'))
        call put_u8(msg, pos, iachar('7'))

        write(gf%unit_num, iostat=ios) msg
        if (ios /= 0) then
            write(error_unit, '(A)') 'Error: failed writing GRIB2 message'
            error stop 1
        end if

        gf%msg_count = gf%msg_count + 1_int64
        gf%total_bytes = gf%total_bytes + total_len

        deallocate(valid_mask, data_packed, msg)
    end subroutine grib2_write_message

end module grib2_writer_mod
