! SPDX-License-Identifier: GPL-3.0-or-later
!
! Unit tests for the bit-packed WSPR ordered-statistics decoder (osdwspr):
! codeword recovery, distance/hard-error invariants, depth monotonicity,
! exact magnitude ties, AP masking, depth clamping, and non-finite inputs.
program test_osdwspr_packed
  use iso_fortran_env, only: int64
  use, intrinsic :: ieee_arithmetic, only: ieee_value, ieee_positive_inf, &
       ieee_negative_inf, ieee_quiet_nan
  implicit none

  integer, parameter :: N = 162, K = 50, L = 32
  integer(kind=1), parameter :: gg(64) = [ &
       1_1,1_1,0_1,1_1,0_1,1_1,0_1,0_1,1_1,0_1,0_1,0_1,1_1,1_1,0_1,0_1, &
       1_1,0_1,1_1,0_1,0_1,1_1,0_1,1_1,1_1,1_1,0_1,1_1,1_1,0_1,0_1,0_1, &
       0_1,1_1,0_1,0_1,0_1,0_1,0_1,0_1,1_1,0_1,0_1,1_1,1_1,1_1,1_1,0_1, &
       0_1,0_1,1_1,0_1,0_1,1_1,0_1,0_1,1_1,0_1,1_1,1_1,1_1,1_1,1_1,1_1 ]
  integer(kind=1) :: gen(K, N), msg(K), cw_true(N), cw(N), cw0(N), apmask(N)
  real :: ss(N), dmin, d0, d_prev, u
  integer :: head(0:65535), dummy_head(0:0)
  integer :: i, depth, nhard, nh0
  integer(int64) :: state
  external :: osdwspr

  state = 20270101_int64
  gen = 0_1
  gen(1, 1:2*L) = gg
  do i = 2, K
     gen(i, :) = cshift(gen(i - 1, :), -2)
  end do

  msg = 0_1
  do i = 1, K
     call next_uniform(u)
     if (u > 0.5) msg(i) = 1_1
  end do
  cw_true = 0_1
  do i = 1, K
     if (msg(i) == 1_1) cw_true = ieor(cw_true, gen(i, :))
  end do

  ! Codeword recovery, distance invariants, and depth monotonicity with ties.
  apmask = 0_1
  call make_ss(cw_true, 2.2, 1.4, ss)
  ss(10) = sign(abs(ss(5)), ss(10))
  ss(24) = sign(abs(ss(5)), ss(24))
  d_prev = huge(1.0)
  do depth = 0, 5
     if (depth < 3) then
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, dummy_head)
     else
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     end if
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr recovery')
     if (dmin > d_prev + 1.0e-5) then
        print '(a,i0)', 'FAIL osdwspr distance increased at depth ', depth
        error stop 1
     end if
     d_prev = dmin
     if (depth >= 2 .and. any(cw /= cw_true)) then
        print '(a,i0)', 'FAIL osdwspr did not recover codeword at depth ', depth
        error stop 1
     end if
  end do

  ! Negative depth matches depth 0; out-of-range depth > 5 matches depth 5.
  call make_ss(cw_true, 0.0, 2.0, ss)
  call osdwspr(ss, apmask, 0, cw0, nh0, d0, dummy_head)
  call osdwspr(ss, apmask, -1, cw, nhard, dmin, dummy_head)
  if (nhard /= nh0 .or. dmin /= d0 .or. any(cw /= cw0)) then
     print '(a)', 'FAIL osdwspr negative depth did not match depth 0'
     error stop 1
  end if
  call osdwspr(ss, apmask, 5, cw0, nh0, d0, head)
  call osdwspr(ss, apmask, 99, cw, nhard, dmin, head)
  if (nhard /= nh0 .or. dmin /= d0 .or. any(cw /= cw0)) then
     print '(a)', 'FAIL osdwspr depth > 5 did not clamp to depth 5'
     error stop 1
  end if

  ! Verify AP masking actually constrains decoder search across depths 1..5
  ! (including depth 5's separate bucket-probe path). Give the 50 odd columns
  ! (which form a full-rank triangular basis since gg(1)=1) the highest
  ! reliability, then flip one of them so unmasked depth 1 strictly improves
  ! over depth 0, while an all-ones mask preserves the exact depth-0 output.
  apmask = 0_1
  do i = 1, N
     if (mod(i, 2) == 1 .and. i <= 2*K - 1) then
        ss(i) = 127.0 * (2.0 * real(cw_true(i)) - 1.0) * (2.0 + 0.001 * real(N - i))
     else
        ss(i) = 127.0 * (2.0 * real(cw_true(i)) - 1.0) * (1.0 + 0.001 * real(N - i))
     end if
  end do
  ss(1) = -ss(1)
  call osdwspr(ss, apmask, 0, cw0, nh0, d0, dummy_head)
  call osdwspr(ss, apmask, 1, cw, nhard, dmin, dummy_head)
  if (.not. (dmin < d0) .or. all(cw == cw0)) then
     print '(a)', 'FAIL osdwspr apmask fixture did not improve at unmasked depth 1'
     error stop 1
  end if
  apmask = 1_1
  do depth = 1, 5
     if (depth < 3) then
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, dummy_head)
     else
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     end if
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr apmask all-ones')
     if (nhard /= nh0 .or. dmin /= d0 .or. any(cw /= cw0)) then
        print '(a,i0)', 'FAIL osdwspr all-ones apmask altered output at depth ', depth
        error stop 1
     end if
  end do

  ! Exercise single bit-63 mismatches in packed 64-bit words (columns 64 and 128
  ! in reliability order, and parity bit 64 at column 114) to catch signed int64
  ! overflow under UBSan.
  apmask = 0_1
  do i = 1, N
     ss(i) = 127.0 * (2.0 * real(cw_true(i)) - 1.0) * real(N + 1 - i) / real(N)
  end do
  ss(64) = -ss(64)
  ss(114) = -ss(114)
  ss(128) = -ss(128)
  do depth = 0, 5
     if (depth < 3) then
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, dummy_head)
     else
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     end if
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr bit63')
  end do

  ! Non-finite inputs (NaN, +Inf, -Inf) must complete cleanly without crashing.
  apmask = 0_1
  call make_ss(cw_true, 1.5, 1.0, ss)
  ss(1) = ieee_value(1.0, ieee_quiet_nan)
  ss(2) = ieee_value(1.0, ieee_positive_inf)
  ss(3) = ieee_value(1.0, ieee_negative_inf)
  call osdwspr(ss, apmask, 3, cw, nhard, dmin, head)
  if (any(cw /= 0_1 .and. cw /= 1_1)) then
     print '(a)', 'FAIL osdwspr produced non-binary codeword on non-finite input'
     error stop 1
  end if

  print '(a)', 'WSPR bit-packed OSD tests passed'

contains

  subroutine next_uniform(u_out)
    real, intent(out) :: u_out
    state = modulo(48271_int64 * state, 2147483647_int64)
    u_out = (real(state) + 1.0) / 2147483649.0
  end subroutine next_uniform

  subroutine make_ss(cw_in, amp, noise, ss_out)
    integer(kind=1), intent(in) :: cw_in(N)
    real, intent(in) :: amp, noise
    real, intent(out) :: ss_out(N)
    integer :: j
    real :: u1, u2, g
    do j = 1, N
       call next_uniform(u1)
       call next_uniform(u2)
       g = sqrt(-2.0 * log(u1)) * cos(6.2831853 * u2)
       ss_out(j) = 127.0 * (amp * (2.0 * real(cw_in(j)) - 1.0) + noise * g)
    end do
  end subroutine make_ss

  subroutine check_metrics(ss_in, cw_in, nh, dm, label)
    real, intent(in) :: ss_in(N), dm
    integer(kind=1), intent(in) :: cw_in(N)
    integer, intent(in) :: nh
    character(len=*), intent(in) :: label
    real :: rx(N), expected_d
    logical :: mismatch(N)
    integer :: expected_h

    rx = ss_in / 127.0
    mismatch = (cw_in == 1_1) .neqv. (rx >= 0.0)
    expected_h = count(mismatch)
    expected_d = sum(abs(rx), mask=mismatch)
    if (nh /= expected_h) then
       print '(a,i0,a,i0)', 'FAIL '//trim(label)//' hard errors: got ', nh, ' expected ', expected_h
       error stop 1
    end if
    if (.not. (abs(dm - expected_d) <= 1.0e-4 * max(1.0, expected_d))) then
       print *, 'FAIL '//trim(label)//' distance: got ', dm, ' expected ', expected_d
       error stop 1
    end if
  end subroutine check_metrics

end program test_osdwspr_packed
