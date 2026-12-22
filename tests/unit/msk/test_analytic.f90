! SPDX-License-Identifier: GPL-3.0-or-later
program test_analytic
  implicit none
  external :: analytic

  integer, parameter :: NFFTMAX = 1024 * 1024
  integer, parameter :: NFFT_SMALL = 1024
  real(8), parameter :: FS = 12000.d0
  real(8), parameter :: TWOPI = 8.d0 * atan(1.d0)

  real, allocatable :: d(:), d_big(:)
  complex, allocatable :: c(:), c_big(:)
  complex :: sentinel(16)
  real :: d_sentinel(16)
  real(8) :: pc_zero(5), pc_a(5), pc_b(5)
  integer :: nfail

  nfail = 0
  pc_zero = 0.d0
  pc_a = [0.d0, 0.d0, 1.0d0, -0.5d0, 0.25d0]
  pc_b = [0.d0, 0.d0, -0.75d0, 0.4d0, -0.1d0]

  allocate(d(NFFT_SMALL), c(NFFT_SMALL))

  ! Ordinary FFT size: flat passband tone (2250 Hz, exact bin for power-of-2 nfft)
  call check_passband_tone(d, c, NFFT_SMALL, 2250.d0, pc_zero, .false._1, 1.0e-4, &
       'nfft=1024 beq=.false. passband tone', nfail)

  ! Ordinary FFT size: stopband tone (3000 Hz) must be attenuated to zero
  call check_stopband_tone(d, c, NFFT_SMALL, 3000.d0, pc_zero, .false._1, 1.0e-5, &
       'nfft=1024 beq=.false. stopband tone', nfail)

  ! Ordinary FFT size with phase equalization enabled
  call check_passband_tone(d, c, NFFT_SMALL, 2250.d0, pc_a, .true._1, 1.0e-4, &
       'nfft=1024 beq=.true. passband tone', nfail)

  ! Zero-padded input (npts < nfft), empty input (npts == 0), and minimum nfft == 2
  call check_partial_and_empty(d, c, NFFT_SMALL, pc_zero, nfail)
  d_sentinel(1:2) = [1.0, -1.0]
  sentinel(1:2) = (9.0, -9.0)
  call analytic(d_sentinel(1:2), 2, 2, sentinel(1:2), pc_a, .true._1)
  if (.not. all(abs(sentinel(1:2)) .le. 1.0e-6)) then
     print *, 'FAIL: nfft=2 did not attenuate DC and Nyquist to zero'
     nfail = nfail + 1
  end if

  ! Maximum supported FFT size: exercises the Nyquist bin nh+1 = NFFTMAX/2 + 1
  allocate(d_big(NFFTMAX), c_big(NFFTMAX + 2))

  call check_passband_tone(d_big, c_big, NFFTMAX, 2250.d0, pc_zero, .false._1, 2.0e-3, &
       'nfft=NFFTMAX beq=.false. passband tone', nfail)

  ! Same pc_a as used at nfft=1024: verifies equalizer table updates when nfft changes
  call check_passband_tone(d_big, c_big, NFFTMAX, 2250.d0, pc_a, .true._1, 2.0e-3, &
       'nfft=NFFTMAX beq=.true. passband tone (pc_a)', nfail)

  ! Updated phase coefficients at NFFTMAX
  call check_passband_tone(d_big, c_big, NFFTMAX, 2250.d0, pc_b, .true._1, 2.0e-3, &
       'nfft=NFFTMAX beq=.true. passband tone (pc_b)', nfail)

  ! Defensive guards on invalid nfft / npts
  d_sentinel = 1.0
  c_big = (3.5, -2.5)
  call analytic(d_sentinel, 8, 0, c_big, pc_zero, .false._1)
  call analytic(d_sentinel, 8, -16, c_big, pc_zero, .false._1)
  call analytic(d_sentinel, 8, 1023, c_big, pc_zero, .false._1)
  call analytic(d_sentinel, 8, NFFTMAX + 2, c_big, pc_zero, .true._1)
  if (any(c_big .ne. (3.5, -2.5))) then
     print *, 'FAIL: invalid nfft modified output buffer'
     nfail = nfail + 1
  end if

  c = (7.0, -4.0)
  call analytic(d, -1, NFFT_SMALL, c, pc_zero, .false._1)
  if (any(c .ne. (0.0, 0.0))) then
     print *, 'FAIL: negative npts did not clear output buffer'
     nfail = nfail + 1
  end if

  c = (7.0, -4.0)
  call analytic(d_big, NFFT_SMALL + 1, NFFT_SMALL, c, pc_zero, .false._1)
  if (any(c .ne. (0.0, 0.0))) then
     print *, 'FAIL: npts > nfft did not clear output buffer'
     nfail = nfail + 1
  end if

  deallocate(d, c, d_big, c_big)

  if (nfail .ne. 0) then
     write(*, '(a,i0,a)') 'ANALYTIC TESTS: ', nfail, ' CHECK(S) FAILED'
     error stop 1
  end if
  print '(a)', 'ALL ANALYTIC CHECKS PASSED'

contains

  subroutine check_passband_tone(d_in, c_out, nfft, freq_hz, pc, beq, tol, label, fails)
    integer, intent(in) :: nfft
    real, intent(out) :: d_in(nfft)
    complex, intent(out) :: c_out(nfft)
    real(8), intent(in) :: freq_hz, pc(5)
    logical*1, intent(in) :: beq
    real, intent(in) :: tol
    character(len=*), intent(in) :: label
    integer, intent(inout) :: fails

    integer :: k
    real(8) :: omega, fp, pd, phase
    complex :: expected
    real :: err

    omega = TWOPI * freq_hz / FS
    do k = 1, nfft
       d_in(k) = real(cos(omega * real(k - 1, 8)))
    end do

    call analytic(d_in, nfft, nfft, c_out, pc, beq)

    pd = 0.d0
    if (beq) then
       fp = (freq_hz - 1500.d0) / 1000.d0
       pd = fp * fp * (pc(3) + fp * (pc(4) + fp * pc(5)))
    end if

    do k = 1, nfft
       phase = omega * real(k - 1, 8) + pd
       expected = cmplx(real(cos(phase)), real(sin(phase)))
       err = abs(c_out(k) - expected)
       if (.not. (err .le. tol)) then
          write(*, '(a,": sample=",i0," error=",es12.4," tol=",es12.4)') label, k, err, tol
          fails = fails + 1
          return
       end if
    end do
  end subroutine check_passband_tone

  subroutine check_stopband_tone(d_in, c_out, nfft, freq_hz, pc, beq, tol, label, fails)
    integer, intent(in) :: nfft
    real, intent(out) :: d_in(nfft)
    complex, intent(out) :: c_out(nfft)
    real(8), intent(in) :: freq_hz, pc(5)
    logical*1, intent(in) :: beq
    real, intent(in) :: tol
    character(len=*), intent(in) :: label
    integer, intent(inout) :: fails

    integer :: k
    real(8) :: omega

    omega = TWOPI * freq_hz / FS
    do k = 1, nfft
       d_in(k) = real(cos(omega * real(k - 1, 8)))
    end do

    call analytic(d_in, nfft, nfft, c_out, pc, beq)
    if (.not. all(abs(c_out) .le. tol)) then
       write(*, '(a,": max_mag=",es12.4," tol=",es12.4)') label, maxval(abs(c_out)), tol
       fails = fails + 1
    end if
  end subroutine check_stopband_tone

  subroutine check_partial_and_empty(d_in, c_out, nfft, pc, fails)
    integer, intent(in) :: nfft
    real, intent(out) :: d_in(nfft)
    complex, intent(out) :: c_out(nfft)
    real(8), intent(in) :: pc(5)
    integer, intent(inout) :: fails

    integer :: k
    real(8) :: omega
    real :: mid_mag

    omega = TWOPI * 1500.d0 / FS
    d_in = 0.0
    do k = 1, 864
       d_in(k) = real(cos(omega * real(k - 1, 8)))
    end do
    call analytic(d_in, 864, nfft, c_out, pc, .false._1)
    mid_mag = abs(c_out(432))
    if (.not. (abs(mid_mag - 1.0) .lt. 0.05)) then
       write(*, '(a,es12.4)') 'FAIL: npts=864 midpoint magnitude=', mid_mag
       fails = fails + 1
    end if

    c_out = (5.0, -5.0)
    call analytic(d_in, 0, nfft, c_out, pc, .false._1)
    if (.not. all(abs(c_out) .le. 1.0e-6)) then
       write(*, '(a,es12.4)') 'FAIL: npts=0 max_mag=', maxval(abs(c_out))
       fails = fails + 1
    end if
  end subroutine check_partial_and_empty

end program test_analytic
