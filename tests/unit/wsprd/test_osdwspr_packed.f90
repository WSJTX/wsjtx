! SPDX-License-Identifier: GPL-3.0-or-later
!
! Unit tests for the bit-packed WSPR ordered-statistics decoder (osdwspr):
! codeword recovery across depths 0..5, pinned legacy-derived golden outputs
! for difficult noisy/tied inputs and equal-distance candidates, depth-specific
! 3/4/5-error recovery, partial AP masking on pivot and bucket-pair positions,
! bit-63 mismatch coverage, depth clamping, and non-finite LLR equivalence.
program test_osdwspr_packed
  use iso_fortran_env, only: int64
  use, intrinsic :: ieee_arithmetic, only: ieee_is_nan, ieee_value, &
       ieee_positive_inf, ieee_negative_inf, ieee_quiet_nan
  implicit none

  integer, parameter :: N = 162, K = 50, L = 32
  integer(kind=1), parameter :: gg(64) = [ &
       1_1,1_1,0_1,1_1,0_1,1_1,0_1,0_1,1_1,0_1,0_1,0_1,1_1,1_1,0_1,0_1, &
       1_1,0_1,1_1,0_1,0_1,1_1,0_1,1_1,1_1,1_1,0_1,1_1,1_1,0_1,0_1,0_1, &
       0_1,1_1,0_1,0_1,0_1,0_1,0_1,0_1,1_1,0_1,0_1,1_1,1_1,1_1,1_1,0_1, &
       0_1,0_1,1_1,0_1,0_1,1_1,0_1,0_1,1_1,0_1,1_1,1_1,1_1,1_1,1_1,1_1 ]
  ! Legacy-derived golden outputs for difficult noisy + tie input (depths 0..5).
  integer, parameter :: g_noisy_nh(6) = [46, 46, 40, 40, 40, 40]
  real, parameter :: g_noisy_dmin(6) = [48.75000, 48.75000, 43.75000, 39.00000, 39.00000, 39.00000]
  integer(int64), parameter :: g_noisy_cw_h(6) = [ &
       598309803605_int64, 598309803605_int64, 658412826260_int64, &
       961969001650_int64, 961969001650_int64, 961969001650_int64 ]
  ! Legacy-derived golden outputs for uniform-magnitude equal-distance ties (depths 0..3).
  integer, parameter :: g_tie_nh(4) = [53, 53, 47, 47]
  real, parameter :: g_tie_dmin(4) = [53.00000, 53.00000, 47.00000, 47.00000]
  integer(int64), parameter :: g_tie_cw_h(4) = [ &
       292169606557_int64, 292169606557_int64, 333487390381_int64, 333487390381_int64 ]
  ! Legacy-derived golden outputs for 3-error triangular basis (depths 0..3).
  integer, parameter :: g_err3_nh(4) = [37, 33, 29, 3]
  real, parameter :: g_err3_dmin(4) = [41.55469, 38.50781, 36.18750, 7.52344]
  integer(int64), parameter :: g_err3_cw_h(4) = [ &
       211690361386_int64, 266527085063_int64, 799531495090_int64, 592660644029_int64 ]
  ! Legacy-derived golden outputs when partially masking each member of the 3-bit
  ! bucket-pair solution (cols 95, 97, 99) at depths 3..5.
  integer, parameter :: g_mask_cols(3) = [95, 97, 99]
  integer, parameter :: g_mask_nh(3) = [29, 31, 29]
  real, parameter :: g_mask_dmin(3) = [36.18750, 37.48438, 36.18750]
  integer(int64), parameter :: g_mask_cw_h(3) = [ &
       799531495090_int64, 454019320433_int64, 799531495090_int64 ]
  ! Legacy-derived golden outputs for the non-systematic (systematic=.false.)
  ! bit-63 mismatch fixture across depths 0..5 (unmasked) and depths 3..5 with
  ! odd-column AP masking.
  integer, parameter :: g_ns_nh(6) = [61, 61, 41, 35, 33, 31]
  real, parameter :: g_ns_dmin(6) = [22.14062, 22.14062, 13.96875, 13.14844, 11.86719, 10.61719]
  integer(int64), parameter :: g_ns_cw_h(6) = [ &
       294015961350_int64, 294015961350_int64, 133213578944_int64, &
       308878219064_int64, 165354817344_int64, 477124795779_int64 ]
  integer, parameter :: g_ns_ap_nh(3) = [41, 33, 31]
  real, parameter :: g_ns_ap_dmin(3) = [13.96875, 11.86719, 10.61719]
  integer(int64), parameter :: g_ns_ap_cw_h(3) = [ &
       133213578944_int64, 165354817344_int64, 477124795779_int64 ]

  integer(kind=1) :: gen(K, N), msg(K), cw_true(N), cw_ref(N), cw(N), cw0(N), apmask(N)
  real :: ss(N), dmin, d0, d_prev, u
  integer :: head(0:65535), dummy_head(0:0)
  integer :: i, depth, nhard, nh0, ic, col
  integer(int64) :: state, st_ref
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

  ! Deterministic reference codeword for legacy-derived golden checks.
  st_ref = 314159265_int64
  msg = 0_1
  do i = 1, K
     st_ref = modulo(48271_int64 * st_ref, 2147483647_int64)
     if (mod(st_ref, 2_int64) == 1_int64) msg(i) = 1_1
  end do
  cw_ref = 0_1
  do i = 1, K
     if (msg(i) == 1_1) cw_ref = ieor(cw_ref, gen(i, :))
  end do

  ! 1) Difficult noisy + exact-tie golden outputs across depths 0..5.
  apmask = 0_1
  call make_exact_ss(cw_ref, 54321_int64, 3, 24, ss)
  ss(10) = sign(abs(ss(5)), ss(10))
  ss(24) = sign(abs(ss(5)), ss(24))
  ss(70) = sign(abs(ss(40)), ss(70))
  do depth = 0, 5
     if (depth < 3) then
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, dummy_head)
     else
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     end if
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr noisy golden')
     if (nhard /= g_noisy_nh(depth + 1) .or. &
         .not. (abs(dmin - g_noisy_dmin(depth + 1)) <= 1.0e-4 * max(1.0, g_noisy_dmin(depth + 1))) .or. &
         hash_bits(cw, N) /= g_noisy_cw_h(depth + 1)) then
        print '(a,i0)', 'FAIL osdwspr noisy golden mismatch at depth ', depth
        error stop 1
     end if
  end do

  ! 2) Uniform-magnitude equal-distance competing candidates at depths 0..3.
  apmask = 0_1
  do i = 1, N
     ss(i) = 127.0 * (2.0 * real(cw_ref(i)) - 1.0)
  end do
  do i = 1, N, 8
     ss(i) = -ss(i)
  end do
  do depth = 0, 3
     if (depth < 3) then
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, dummy_head)
     else
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     end if
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr equal-tie golden')
     if (nhard /= g_tie_nh(depth + 1) .or. &
         .not. (abs(dmin - g_tie_dmin(depth + 1)) <= 1.0e-4 * max(1.0, g_tie_dmin(depth + 1))) .or. &
         hash_bits(cw, N) /= g_tie_cw_h(depth + 1)) then
        print '(a,i0)', 'FAIL osdwspr equal-tie golden mismatch at depth ', depth
        error stop 1
     end if
  end do

  ! 3) Depth-specific recovery (3 errors -> depth 3, 4 errors -> depth 4,
  !    5 errors -> depth 5) on the full-rank triangular odd-column basis,
  !    plus partial AP masking on each individual pivot / bucket-pair member.
  call make_tri_ss(cw_ref, ss)
  ss(95) = -ss(95)
  ss(97) = -ss(97)
  ss(99) = -ss(99)
  apmask = 0_1
  do depth = 0, 3
     if (depth < 3) then
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, dummy_head)
     else
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     end if
     if (depth == 0) cw0 = cw
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr err3')
     if (nhard /= g_err3_nh(depth + 1) .or. &
         .not. (abs(dmin - g_err3_dmin(depth + 1)) <= 1.0e-4 * max(1.0, g_err3_dmin(depth + 1))) .or. &
         hash_bits(cw, N) /= g_err3_cw_h(depth + 1)) then
        print '(a,i0)', 'FAIL osdwspr err3 mismatch at depth ', depth
        error stop 1
     end if
  end do
  if (any(cw /= cw_ref)) then
     print '(a)', 'FAIL osdwspr err3 did not recover cw_ref at depth 3'
     error stop 1
  end if

  ! Partial masks on each member (cols 95, 97, 99) of the 3-bit bucket-pair
  ! solution across depths 3..5: blocks recovery of cw_ref, matches legacy
  ! output, and preserves the depth-0 value at the masked systematic position.
  do ic = 1, size(g_mask_cols)
     col = g_mask_cols(ic)
     apmask = 0_1
     apmask(col) = 1_1
     do depth = 3, 5
        call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
        call check_metrics(ss, cw, nhard, dmin, 'osdwspr partial apmask')
        if (cw(col) /= cw0(col)) then
           print '(a,i0,a,i0)', 'FAIL osdwspr masked pivot changed col=', col, ' depth=', depth
           error stop 1
        end if
        if (nhard /= g_mask_nh(ic) .or. &
            .not. (abs(dmin - g_mask_dmin(ic)) <= 1.0e-4 * max(1.0, g_mask_dmin(ic))) .or. &
            hash_bits(cw, N) /= g_mask_cw_h(ic)) then
           print '(a,i0,a,i0)', 'FAIL osdwspr partial apmask golden col=', col, ' depth=', depth
           error stop 1
        end if
     end do
  end do

  ! 4 errors -> fails at depth 3, recovers cw_ref at depth 4; masking col 93 blocks recovery.
  call make_tri_ss(cw_ref, ss)
  ss(93) = -ss(93); ss(95) = -ss(95); ss(97) = -ss(97); ss(99) = -ss(99)
  apmask = 0_1
  call osdwspr(ss, apmask, 0, cw0, nh0, d0, dummy_head)
  call osdwspr(ss, apmask, 3, cw, nhard, dmin, head)
  if (nhard /= 30 .or. .not. (abs(dmin - 37.18359) <= 1.0e-3) .or. &
      hash_bits(cw, N) /= 122704841726_int64) then
     print '(a)', 'FAIL osdwspr err4 depth-3 baseline mismatch'
     error stop 1
  end if
  call osdwspr(ss, apmask, 4, cw, nhard, dmin, head)
  call check_metrics(ss, cw, nhard, dmin, 'osdwspr err4 depth4')
  if (nhard /= 4 .or. .not. (abs(dmin - 10.06250) <= 1.0e-4) .or. any(cw /= cw_ref)) then
     print '(a)', 'FAIL osdwspr err4 did not recover cw_ref at depth 4'
     error stop 1
  end if
  apmask(93) = 1_1
  call osdwspr(ss, apmask, 4, cw, nhard, dmin, head)
  if (cw(93) /= cw0(93) .or. all(cw == cw_ref)) then
     print '(a)', 'FAIL osdwspr err4 partial apmask did not block col 93 at depth 4'
     error stop 1
  end if

  ! 5 errors -> fails at depth 4, recovers cw_ref at depth 5; masking col 91 blocks recovery.
  call make_tri_ss(cw_ref, ss)
  ss(91) = -ss(91); ss(93) = -ss(93); ss(95) = -ss(95); ss(97) = -ss(97); ss(99) = -ss(99)
  apmask = 0_1
  call osdwspr(ss, apmask, 0, cw0, nh0, d0, dummy_head)
  call osdwspr(ss, apmask, 4, cw, nhard, dmin, head)
  if (nhard /= 29 .or. .not. (abs(dmin - 34.62891) <= 1.0e-3) .or. &
      hash_bits(cw, N) /= 122704841726_int64) then
     print '(a)', 'FAIL osdwspr err5 depth-4 baseline mismatch'
     error stop 1
  end if
  call osdwspr(ss, apmask, 5, cw, nhard, dmin, head)
  call check_metrics(ss, cw, nhard, dmin, 'osdwspr err5 depth5')
  if (nhard /= 5 .or. .not. (abs(dmin - 12.61719) <= 1.0e-4) .or. any(cw /= cw_ref)) then
     print '(a)', 'FAIL osdwspr err5 did not recover cw_ref at depth 5'
     error stop 1
  end if
  apmask(91) = 1_1
  call osdwspr(ss, apmask, 5, cw, nhard, dmin, head)
  if (cw(91) /= cw0(91) .or. all(cw == cw_ref)) then
     print '(a)', 'FAIL osdwspr err5 partial apmask did not block col 91 at depth 5'
     error stop 1
  end if

  ! All-ones AP mask preserves exact depth-0 output across depths 1..5.
  call make_tri_ss(cw_ref, ss)
  ss(1) = -ss(1)
  apmask = 0_1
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

  ! Negative depth matches depth 0; out-of-range depth > 5 matches depth 5.
  apmask = 0_1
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

  ! Exercise single bit-63 mismatches in packed 64-bit words (columns 64 and 128
  ! in reliability order, and parity bit 64 at column 114) on a strictly
  ! decreasing exact-binary fixture that hits systematic=.false., pinning legacy
  ! expectations across depths 0..5 (unmasked) and depths 3..5 with partial AP mask.
  apmask = 0_1
  do i = 1, N
     ss(i) = 127.0 * (2.0 * real(cw_ref(i)) - 1.0) * real(N + 1 - i) * 0.0078125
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
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr bit63 non-systematic')
     if (nhard /= g_ns_nh(depth + 1) .or. &
         .not. (abs(dmin - g_ns_dmin(depth + 1)) <= 1.0e-4 * max(1.0, g_ns_dmin(depth + 1))) .or. &
         hash_bits(cw, N) /= g_ns_cw_h(depth + 1)) then
        print '(a,i0)', 'FAIL osdwspr non-systematic bit63 mismatch at depth ', depth
        error stop 1
     end if
  end do
  apmask = 0_1
  apmask(1:N:2) = 1_1
  do depth = 3, 5
     call osdwspr(ss, apmask, depth, cw, nhard, dmin, head)
     call check_metrics(ss, cw, nhard, dmin, 'osdwspr bit63 non-systematic apmask')
     if (nhard /= g_ns_ap_nh(depth - 2) .or. &
         .not. (abs(dmin - g_ns_ap_dmin(depth - 2)) <= 1.0e-4 * max(1.0, g_ns_ap_dmin(depth - 2))) .or. &
         hash_bits(cw, N) /= g_ns_ap_cw_h(depth - 2)) then
        print '(a,i0)', 'FAIL osdwspr non-systematic bit63 apmask mismatch at depth ', depth
        error stop 1
     end if
  end do

  ! Non-finite inputs must preserve legacy dense sum(nxor*absrx) behavior:
  ! all -127 with a matched NaN or -Inf produces dmin=NaN and the order-0 codeword.
  apmask = 0_1
  ss = -127.0
  ss(1) = ieee_value(1.0, ieee_quiet_nan)
  call osdwspr(ss, apmask, 3, cw, nhard, dmin, head)
  if (.not. ieee_is_nan(dmin) .or. nhard /= 0 .or. hash_bits(cw, N) /= 11208925808_int64) then
     print '(a)', 'FAIL osdwspr non-finite NaN did not match legacy reference'
     error stop 1
  end if

  ss = -127.0
  ss(1) = ieee_value(1.0, ieee_negative_inf)
  call osdwspr(ss, apmask, 3, cw, nhard, dmin, head)
  if (.not. ieee_is_nan(dmin) .or. nhard /= 0 .or. hash_bits(cw, N) /= 11208925808_int64) then
     print '(a)', 'FAIL osdwspr non-finite -Inf did not match legacy reference'
     error stop 1
  end if

  ss = -127.0
  ss(1) = ieee_value(1.0, ieee_quiet_nan)
  ss(2) = ieee_value(1.0, ieee_positive_inf)
  ss(3) = ieee_value(1.0, ieee_negative_inf)
  call osdwspr(ss, apmask, 3, cw, nhard, dmin, head)
  if (.not. ieee_is_nan(dmin) .or. nhard /= 45 .or. hash_bits(cw, N) /= 939262288548_int64) then
     print '(a)', 'FAIL osdwspr mixed non-finite did not match legacy reference'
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

  subroutine make_exact_ss(cw_in, seed, amp_q, noise_q, ss_out)
    integer(kind=1), intent(in) :: cw_in(N)
    integer(int64), intent(in) :: seed
    integer, intent(in) :: amp_q, noise_q
    real, intent(out) :: ss_out(N)
    integer(int64) :: s
    integer :: j, n_int, v_int
    s = seed
    do j = 1, N
       s = modulo(48271_int64 * s, 2147483647_int64)
       n_int = int(modulo(s, int(2 * noise_q + 1, int64))) - noise_q
       v_int = amp_q * (2 * int(cw_in(j)) - 1) + n_int
       if (v_int == 0) v_int = 1
       ss_out(j) = 127.0 * real(v_int) * 0.125
    end do
  end subroutine make_exact_ss

  subroutine make_tri_ss(cw_in, ss_out)
    integer(kind=1), intent(in) :: cw_in(N)
    real, intent(out) :: ss_out(N)
    integer :: j
    do j = 1, N
       if (mod(j, 2) == 1 .and. j <= 2*K - 1) then
          ss_out(j) = 127.0 * (2.0 * real(cw_in(j)) - 1.0) * (2.0 + 0.0078125 * real(N - j))
       else
          ss_out(j) = 127.0 * (2.0 * real(cw_in(j)) - 1.0) * (1.0 + 0.00390625 * real(N - j))
       end if
    end do
  end subroutine make_tri_ss

  integer(int64) function hash_bits(arr, nlen)
    integer, intent(in) :: nlen
    integer(kind=1), intent(in) :: arr(nlen)
    integer(int64) :: h
    integer :: idx
    h = 1469598103_int64
    do idx = 1, nlen
       h = modulo(h * 131_int64 + int(arr(idx), int64) + 1_int64, 1000000000039_int64)
    end do
    hash_bits = h
  end function hash_bits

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
