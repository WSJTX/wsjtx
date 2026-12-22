module jt9_input_validation
  use, intrinsic :: ieee_arithmetic, only: ieee_is_finite
  implicit none

  private
  public :: parse_integer, parse_real, parse_fixed_text, parse_wav_filename_nutc
  public :: submode_limit, adjust_wav_nutc

contains

  pure integer function submode_limit(mode, period_seconds) result(limit)
    use q65_decode, only: q65_max_submode
    integer, intent(in) :: mode
    integer, intent(in), optional :: period_seconds
    integer :: q65_limit

    ! Modes that ignore submode retain the CLI token range.
    limit = 7
    select case (mode)
    case (4)
      limit = 6
    case (65)
      limit = 2
    case (66)
      limit = 5
      if (present(period_seconds)) then
        q65_limit = q65_max_submode(period_seconds)
        if (q65_limit >= 0) limit = q65_limit
      end if
    end select
  end function submode_limit

  subroutine parse_fixed_text(text, text_length, value, ok)
    character(len=*), intent(in) :: text
    integer, intent(in) :: text_length
    character(len=*), intent(out) :: value
    logical, intent(out) :: ok

    character(len=*), parameter :: whitespace = ' ' // achar(9) // achar(10) // &
         achar(11) // achar(12) // achar(13)
    integer :: first, last

    value = ' '
    ok = .false.
    if (text_length < 0 .or. text_length > len(text)) return

    first = verify(text(:text_length), whitespace)
    if (first == 0) then
      ok = .true.
      return
    end if
    last = verify(text(:text_length), whitespace, back=.true.)
    if (last - first + 1 > len(value)) return
    if (scan(text(first:last), whitespace) /= 0) return

    value = text(first:last)
    ok = .true.
  end subroutine parse_fixed_text

  subroutine parse_integer(text, value, ok)
    character(len=*), intent(in) :: text
    integer, intent(out) :: value
    logical, intent(out) :: ok

    integer :: ios

    value = 0
    if (.not. is_integer_token(text)) then
      ok = .false.
      return
    end if
    read(text, *, iostat=ios) value
    ok = ios == 0
  end subroutine parse_integer

  subroutine parse_real(text, value, ok)
    character(len=*), intent(in) :: text
    real(kind=8), intent(out) :: value
    logical, intent(out) :: ok

    integer :: ios

    value = 0.d0
    if (.not. is_real_token(text)) then
      ok = .false.
      return
    end if
    read(text, *, iostat=ios) value
    ok = ios == 0 .and. ieee_is_finite(value)
  end subroutine parse_real

  pure logical function is_integer_token(text)
    character(len=*), intent(in) :: text

    integer :: first

    first = 1
    if (len(text) > 0) then
      if (text(1:1) == '+' .or. text(1:1) == '-') first = 2
    end if
    is_integer_token = first <= len(text) .and. &
         verify(text(first:), '0123456789') == 0
  end function is_integer_token

  pure logical function is_real_token(text)
    character(len=*), intent(in) :: text

    integer :: digits, i, length

    is_real_token = .false.
    length = len(text)
    if (length == 0) return

    i = 1
    if (text(i:i) == '+' .or. text(i:i) == '-') i = i + 1
    if (i > length) return

    digits = 0
    do while (i <= length)
      if (text(i:i) < '0' .or. text(i:i) > '9') exit
      digits = digits + 1
      i = i + 1
    end do
    if (i <= length) then
      if (text(i:i) == '.') then
        i = i + 1
        do while (i <= length)
          if (text(i:i) < '0' .or. text(i:i) > '9') exit
          digits = digits + 1
          i = i + 1
        end do
      end if
    end if
    if (digits == 0) return

    if (i <= length) then
      if (text(i:i) /= 'e' .and. text(i:i) /= 'E') return
      i = i + 1
      if (i <= length) then
        if (text(i:i) == '+' .or. text(i:i) == '-') i = i + 1
      end if
      if (i > length) return
      digits = 0
      do while (i <= length)
        if (text(i:i) < '0' .or. text(i:i) > '9') return
        digits = digits + 1
        i = i + 1
      end do
      if (digits == 0) return
    end if

    is_real_token = i > length
  end function is_real_token

  pure integer function adjust_wav_nutc(mode, utc, has_seconds) result(adjusted)
    integer, intent(in) :: mode, utc
    logical, intent(in) :: has_seconds

    adjusted = utc
    if (mode == 4 .and. has_seconds) adjusted = utc / 100
    if ((mode == 66 .or. mode == 240 .or. mode == 241 .or. mode == 242) .and. .not. has_seconds) &
         adjusted = 100 * utc
  end function adjust_wav_nutc

  subroutine parse_wav_filename_nutc(filename, nutc, includes_seconds)
    character(len=*), intent(in) :: filename
    integer, intent(out) :: nutc
    logical, optional, intent(out) :: includes_seconds

    integer :: dot, ios, length
    character(len=:), allocatable :: stem

    nutc = 0
    if (present(includes_seconds)) includes_seconds = .false.
    length = len_trim(filename)
    if (length == 0) return

    dot = index(filename(:length), '.', back=.true.)
    if (dot == 0) return
    if (.not. is_wav_extension(filename(dot:length))) return

    stem = filename(:dot - 1)
    if (len(stem) >= 6) then
      if (all_digits(stem(len(stem) - 5:))) then
        read(stem(len(stem) - 5:), *, iostat=ios) nutc
        if (ios == 0) then
          if (present(includes_seconds)) includes_seconds = .true.
          return
        end if
      end if
    end if
    if (len(stem) >= 5) then
      if (stem(len(stem) - 4:len(stem) - 4) == '_' .and. &
           all_digits(stem(len(stem) - 3:))) then
        read(stem(len(stem) - 3:), *, iostat=ios) nutc
        if (ios == 0) return
      end if
    end if
    nutc = 0
  end subroutine parse_wav_filename_nutc

  pure logical function is_wav_extension(extension)
    character(len=*), intent(in) :: extension

    is_wav_extension = len(extension) == 4 .and. &
         (extension == '.wav' .or. extension == '.WAV')
  end function is_wav_extension

  pure logical function all_digits(text)
    character(len=*), intent(in) :: text

    integer :: i

    all_digits = len(text) > 0
    do i = 1, len(text)
      if (text(i:i) < '0' .or. text(i:i) > '9') then
        all_digits = .false.
        return
      end if
    end do
  end function all_digits

end module jt9_input_validation
