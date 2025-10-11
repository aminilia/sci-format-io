module json_writer_mod
    use, intrinsic :: iso_fortran_env, only: int8, int16, int32, int64, real32, real64
    use, intrinsic :: ieee_arithmetic, only: ieee_is_nan, ieee_is_finite
    implicit none
    private

    public :: json_escape
    public :: int32_to_str, int64_to_str
    public :: real32_to_json, real64_to_json
    public :: format_int_array, format_str_array

contains

    function json_escape(str) result(out)
        character(len=*), intent(in) :: str
        character(len=:), allocatable :: out
        integer :: i, code, n
        character(len=1) :: ch
        character(len=6) :: hex_esc

        n = len(str)
        out = '"'
        do i = 1, n
            ch = str(i:i)
            code = iachar(ch)
            select case (code)
            case (34) ! "
                out = out // '\"'
            case (92) ! \
                out = out // '\\'
            case (8)  ! \b
                out = out // '\b'
            case (12) ! \f
                out = out // '\f'
            case (10) ! \n
                out = out // '\n'
            case (13) ! \r
                out = out // '\r'
            case (9)  ! \t
                out = out // '\t'
            case (0:7, 11, 14:31)
                write(hex_esc, '("\u", Z4.4)') code
                out = out // hex_esc
            case default
                out = out // ch
            end select
        end do
        out = out // '"'
    end function json_escape

    function int32_to_str(val) result(out)
        integer(int32), intent(in) :: val
        character(len=:), allocatable :: out
        character(len=32) :: buf
        write(buf, '(I0)') val
        out = trim(adjustl(buf))
    end function int32_to_str

    function int64_to_str(val) result(out)
        integer(int64), intent(in) :: val
        character(len=:), allocatable :: out
        character(len=32) :: buf
        write(buf, '(I0)') val
        out = trim(adjustl(buf))
    end function int64_to_str

    function normalize_float_str(raw) result(out)
        character(len=*), intent(in) :: raw
        character(len=:), allocatable :: out
        character(len=64) :: s
        integer :: epos, dotpos, idx

        s = trim(adjustl(raw))
        ! Handle leading '.' like ".5" -> "0.5" or "-.5" -> "-0.5"
        if (s(1:1) == '.') then
            s = '0' // trim(s)
        else if (len_trim(s) >= 2) then
            if (s(1:2) == '-.') then
                s = '-0.' // trim(s(3:))
            end if
        end if

        ! Strip trailing zeros in mantissa if no exponent
        epos = scan(s, 'eEdD')
        dotpos = index(s, '.')
        if (epos == 0 .and. dotpos > 0) then
            idx = len_trim(s)
            do while (idx > dotpos + 1 .and. s(idx:idx) == '0')
                idx = idx - 1
            end do
            s = s(1:idx)
        else if (epos > 0) then
            ! Replace D/d with e
            if (s(epos:epos) == 'D' .or. s(epos:epos) == 'd') then
                s(epos:epos) = 'e'
            end if
        end if

        if (index(s, '.') == 0 .and. scan(s, 'eE') == 0) then
            out = trim(s) // '.0'
        else
            out = trim(s)
        end if
    end function normalize_float_str

    function real32_to_json(val) result(out)
        real(real32), intent(in) :: val
        character(len=:), allocatable :: out
        character(len=64) :: buf

        if (ieee_is_nan(val)) then
            out = '"NaN"'
        else if (.not. ieee_is_finite(val)) then
            if (val > 0.0_real32) then
                out = '"Infinity"'
            else
                out = '"-Infinity"'
            end if
        else
            write(buf, '(G0.8)') val
            out = normalize_float_str(buf)
        end if
    end function real32_to_json

    function real64_to_json(val) result(out)
        real(real64), intent(in) :: val
        character(len=:), allocatable :: out
        character(len=64) :: buf

        if (ieee_is_nan(val)) then
            out = '"NaN"'
        else if (.not. ieee_is_finite(val)) then
            if (val > 0.0_real64) then
                out = '"Infinity"'
            else
                out = '"-Infinity"'
            end if
        else
            write(buf, '(G0.15)') val
            out = normalize_float_str(buf)
        end if
    end function real64_to_json

    function format_int_array(arr) result(out)
        integer(int64), intent(in) :: arr(:)
        character(len=:), allocatable :: out
        integer :: i

        out = '['
        do i = 1, size(arr)
            if (i > 1) out = out // ', '
            out = out // int64_to_str(arr(i))
        end do
        out = out // ']'
    end function format_int_array

    function format_str_array(arr, n) result(out)
        character(len=*), intent(in) :: arr(:)
        integer, intent(in) :: n
        character(len=:), allocatable :: out
        integer :: i

        out = '['
        do i = 1, n
            if (i > 1) out = out // ', '
            out = out // json_escape(trim(arr(i)))
        end do
        out = out // ']'
    end function format_str_array

end module json_writer_mod
