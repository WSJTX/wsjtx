! SPDX-License-Identifier: GPL-3.0-or-later
!
! Unit tests for the bit-packed FST4 ordered-statistics decoder (osd240_101):
! codeword recovery across effective lengths k=77/91/101 (including 5050 pairs),
! pinned reference-decoder golden outputs for noisy/tied inputs, AP-masked
! bucket winners, depth-6 (nord=4, two-word nt=95 screening) and upper-depth
! clamping, forced non-systematic basis at depth >= 4, bit-63 mismatch coverage,
! workspace reuse parity, CRC/distance invariants, and non-finite inputs.
program test_osd240_101_packed
  use iso_fortran_env, only: int64
  use, intrinsic :: ieee_arithmetic, only: ieee_is_nan, ieee_value, &
       ieee_positive_inf, ieee_negative_inf, ieee_quiet_nan
  use fst4_osd_workspace, only: fst4_osd_workspace_type
  use osd240_101_module, only: osd240_101_owned
  implicit none

  integer, parameter :: N = 240
  integer, parameter :: ks(3) = [77, 91, 101]
  ! Pinned reference outputs from the original (unpacked) osd240_101 decoder
  ! for exact binary IEEE-754 LLRs with injected magnitude ties, indexed (depth+1, ik).
  integer, parameter :: g_nh(6, 3) = reshape([ &
       95,  95,  95,  65,  55,  55, &
      -83, -77, -59, -63, -63, -51, &
      -81, -81, -81, -49, -43, -47  ], [6, 3])
  real, parameter :: g_dmin(6, 3) = reshape([ &
      100.8750, 100.8750, 100.8750, 65.8750, 61.6250, 60.6250, &
       79.2500,  67.5000,  53.0000, 50.2500, 50.2500, 47.0000, &
       77.2500,  77.2500,  77.2500, 47.6250, 46.8750, 45.5000  ], [6, 3])
  integer(int64), parameter :: g_msg_h(6, 3) = reshape([ &
      544362438352_int64, 544362438352_int64, 544362438352_int64, &
      538337291919_int64, 427545862259_int64,  51839330707_int64, &
      957163124516_int64, 923987051256_int64, 749692683485_int64, &
      201516779568_int64, 201516779568_int64, 727795370825_int64, &
      397564869391_int64, 397564869391_int64, 397564869391_int64, &
      705211860716_int64, 954098564307_int64, 152100067853_int64  ], [6, 3])
  integer(int64), parameter :: g_cw_h(6, 3) = reshape([ &
       33214790598_int64,  33214790598_int64,  33214790598_int64, &
      616322520740_int64,  34336508297_int64,  73459524951_int64, &
      516796397631_int64, 445276920630_int64,  90672207146_int64, &
      131304133670_int64, 131304133670_int64, 819455581335_int64, &
      324163411750_int64, 324163411750_int64, 324163411750_int64, &
      419298716230_int64, 155956961513_int64, 949949365789_int64  ], [6, 3])
  ! Pinned reference outputs for odd-column AP mask at k=91, depths 0..5.
  integer, parameter :: g_ap_nh(6) = [-83, -77, -67, -63, -63, -63]
  real, parameter :: g_ap_dmin(6) = [79.2500, 67.5000, 62.2500, 50.2500, 50.2500, 50.2500]
  integer(int64), parameter :: g_ap_msg_h(6) = [ &
      957163124516_int64, 923987051256_int64, 923556575299_int64, &
      201516779568_int64, 201516779568_int64, 201516779568_int64 ]
  integer(int64), parameter :: g_ap_cw_h(6) = [ &
      516796397631_int64, 445276920630_int64, 397666936265_int64, &
      131304133670_int64, 131304133670_int64, 131304133670_int64 ]
  ! Pinned reference outputs for forced non-systematic basis (k=77, missed pivot), depths 0..5.
  integer, parameter :: g_ns_nh(6) = [85, 75, 67, 93, 3, 3]
  real, parameter :: g_ns_dmin(6) = [908.3750, 758.5000, 635.5000, 577.8750, 66.0000, 66.0000]
  integer(int64), parameter :: g_ns_msg_h(6) = [ &
      786995917164_int64, 402160277384_int64, 501129990296_int64, &
      524117287973_int64, 282095260044_int64, 282095260044_int64 ]
  integer(int64), parameter :: g_ns_cw_h(6) = [ &
      697501311717_int64, 700194578771_int64, 280554566689_int64, &
      545220866846_int64, 712168527998_int64, 712168527998_int64 ]

  type(fst4_osd_workspace_type), target :: work, fresh
  integer(kind=1) :: msg_true(101), cw_true(N), apmask(N)
  integer(kind=1) :: msg_ref(101), cw_ref(N), row1(N)
  integer(kind=1) :: msg0(101), cw0(N), msg1(101), msg2(101), cw1(N), cw2(N)
  real :: llr(N), d0, d1, d2, d_prev, u
  integer :: ik, k, depth, i, ncrc24, nh0, nh1, nh2, nbadcrc
  integer :: nzero, p_zero, p_one, nflip, b63_cols(5), ib
  character(len=24) :: c24
  integer(int64) :: state, st_ref

  state = 20270101_int64
  msg_true = 0_1
  do i = 1, 77
     call next_uniform(u)
     if (u > 0.5) msg_true(i) = 1_1
  end do
  call get_crc24(msg_true, 101, ncrc24)
  write(c24, '(b24.24)') ncrc24
  read(c24, '(24i1)') msg_true(78:101)
  call encode240_101(msg_true, cw_true)

  do ik = 1, size(ks)
     k = ks(ik)
     apmask = 0_1
     call make_llr(cw_true, 2.5, 1.3, llr)
     llr(12) = sign(abs(llr(7)), llr(12))
     llr(33) = sign(abs(llr(7)), llr(33))

     d_prev = huge(1.0)
     do depth = 0, 4
        call osd240_101_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
        call osd240_101_owned(fresh, llr, k, apmask, depth, msg2, cw2, nh2, d2)
        call fresh%destroy()
        if (nh1 /= nh2 .or. d1 /= d2 .or. any(cw1 /= cw2) .or. any(msg1 /= msg2)) then
           print '(a,i0,a,i0)', 'FAIL osd240_101 reuse parity k=', k, ' depth=', depth
           error stop 1
        end if
        call check_metrics(llr, cw1, nh1, d1, 'osd240_101 recovery')
        if (d1 > d_prev + 1.0e-5) then
           print '(a,i0,a,i0)', 'FAIL osd240_101 distance increased k=', k, ' depth=', depth
           error stop 1
        end if
        d_prev = d1
        if (depth >= 2) then
           if (nh1 < 0 .or. any(cw1 /= cw_true) .or. any(msg1 /= msg_true)) then
              print '(a,i0,a,i0)', 'FAIL osd240_101 recovery k=', k, ' depth=', depth
              error stop 1
           end if
        end if
     end do

     ! Verify CRC sign convention on noisy LLRs.
     apmask = 0_1
     apmask(1:10) = 1_1
     call make_llr(cw_true, 0.0, 2.0, llr)
     call osd240_101_owned(work, llr, k, apmask, 3, msg1, cw1, nh1, d1)
     call check_metrics(llr, cw1, nh1, d1, 'osd240_101 apmask')
     call get_crc24(msg1, 101, nbadcrc)
     if ((nbadcrc == 0) .neqv. (nh1 >= 0)) then
        print '(a)', 'FAIL osd240_101 CRC sign mismatch'
        error stop 1
     end if
  end do

  ! Build deterministic reference codeword for pinned original-decoder golden checks.
  st_ref = 246813579_int64
  msg_ref = 0_1
  do i = 1, 77
     st_ref = modulo(48271_int64 * st_ref, 2147483647_int64)
     if (mod(st_ref, 2_int64) == 1_int64) msg_ref(i) = 1_1
  end do
  call get_crc24(msg_ref, 101, ncrc24)
  write(c24, '(b24.24)') ncrc24
  read(c24, '(24i1)') msg_ref(78:101)
  call encode240_101(msg_ref, cw_ref)

  ! 1) Pinned noisy + exact-tie golden checks across k=77/91/101 and depths 0..5.
  apmask = 0_1
  do ik = 1, size(ks)
     k = ks(ik)
     call make_exact_llr(cw_ref, 20000_int64 + int(k, int64) * 131_int64, 5, 24, llr)
     llr(12) = sign(abs(llr(7)), llr(12))
     llr(33) = sign(abs(llr(7)), llr(33))
     llr(120) = sign(abs(llr(70)), llr(120))
     do depth = 0, 5
        call osd240_101_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
        call check_metrics(llr, cw1, nh1, d1, 'osd240_101 golden')
        if (nh1 /= g_nh(depth + 1, ik) .or. &
            .not. (abs(d1 - g_dmin(depth + 1, ik)) <= 1.0e-4 * max(1.0, g_dmin(depth + 1, ik))) .or. &
            hash_bits(msg1, 101) /= g_msg_h(depth + 1, ik) .or. &
            hash_bits(cw1, N) /= g_cw_h(depth + 1, ik)) then
           print '(a,i0,a,i0)', 'FAIL osd240_101 golden mismatch k=', k, ' depth=', depth
           error stop 1
        end if
     end do
  end do

  ! 2) AP-masked golden checks at k=91:
  !    (a) odd-column apmask constrains bucket winners and matches original decoder;
  !    (b) all-ones apmask blocks all flips across depths 1..5 (preserving depth-0 output).
  k = 91
  call make_exact_llr(cw_ref, 20000_int64 + int(k, int64) * 131_int64, 5, 24, llr)
  llr(12) = sign(abs(llr(7)), llr(12))
  llr(33) = sign(abs(llr(7)), llr(33))
  llr(120) = sign(abs(llr(70)), llr(120))
  apmask = 0_1
  apmask(1:N:2) = 1_1
  do depth = 0, 5
     call osd240_101_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
     call check_metrics(llr, cw1, nh1, d1, 'osd240_101 odd apmask')
     if (nh1 /= g_ap_nh(depth + 1) .or. &
         .not. (abs(d1 - g_ap_dmin(depth + 1)) <= 1.0e-4 * max(1.0, g_ap_dmin(depth + 1))) .or. &
         hash_bits(msg1, 101) /= g_ap_msg_h(depth + 1) .or. &
         hash_bits(cw1, N) /= g_ap_cw_h(depth + 1)) then
        print '(a,i0)', 'FAIL osd240_101 odd apmask mismatch depth=', depth
        error stop 1
     end if
  end do
  apmask = 1_1
  call osd240_101_owned(work, llr, k, apmask, 0, msg0, cw0, nh0, d0)
  do depth = 1, 5
     call osd240_101_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
     if (nh1 /= nh0 .or. d1 /= d0 .or. any(msg1 /= msg0) .or. any(cw1 /= cw0)) then
        print '(a,i0)', 'FAIL osd240_101 all-ones apmask altered depth-0 output at depth=', depth
        error stop 1
     end if
  end do

  ! 3) Depth 6 (nord=4, two-word nt=95 screening) with parity errors in bits 65..95
  !    (columns 142..153) plus upper-depth clamping (ndeep=99 == ndeep=6).
  apmask = 0_1
  do i = 1, N
     llr(i) = real(241 - i) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
  end do
  llr(74:77) = -llr(74:77)
  llr(142:149) = -llr(142:149)
  call osd240_101_owned(work, llr, 77, apmask, 6, msg1, cw1, nh1, d1)
  call check_metrics(llr, cw1, nh1, d1, 'osd240_101 depth6 pass')
  if (nh1 /= 12 .or. .not. (abs(d1 - 178.2500) <= 1.0e-4) .or. &
      any(msg1 /= msg_ref) .or. any(cw1 /= cw_ref)) then
     print '(a)', 'FAIL osd240_101 depth6 nt=95 pass recovery'
     error stop 1
  end if
  call osd240_101_owned(work, llr, 77, apmask, 99, msg2, cw2, nh2, d2)
  if (nh1 /= nh2 .or. d1 /= d2 .or. any(msg1 /= msg2) .or. any(cw1 /= cw2)) then
     print '(a)', 'FAIL osd240_101 depth > 6 clamping mismatch'
     error stop 1
  end if

  ! 12 parity errors in bits 65..95 -> rejected by two-word nt_mask2 screening!
  do i = 1, N
     llr(i) = real(241 - i) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
  end do
  llr(74:77) = -llr(74:77)
  llr(142:153) = -llr(142:153)
  call osd240_101_owned(work, llr, 77, apmask, 6, msg1, cw1, nh1, d1)
  call check_metrics(llr, cw1, nh1, d1, 'osd240_101 depth6 nt_mask2 reject')
  if (nh1 /= 60 .or. .not. (abs(d1 - 588.0000) <= 1.0e-3) .or. &
      hash_bits(msg1, 101) /= 794899365743_int64 .or. &
      hash_bits(cw1, N) /= 149668804154_int64) then
     print '(a)', 'FAIL osd240_101 depth6 nt=95 reject golden mismatch'
     error stop 1
  end if

  ! 4) Forced non-systematic basis (row 1 has 150 zeros > k+20=97 -> missed pivot)
  !    pinned against original decoder across depths 0..5 (depth >= 4 recovers cw_ref).
  msg0 = 0_1
  msg0(1) = 1_1
  call get_crc24(msg0, 101, ncrc24)
  write(c24, '(b24.24)') ncrc24
  read(c24, '(24i1)') msg0(78:101)
  call encode240_101(msg0, row1)
  nzero = count(row1 == 0_1)
  p_zero = 240
  p_one = 240 - nzero
  do i = 1, N
     if (row1(i) == 0_1) then
        llr(i) = real(p_zero) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
        p_zero = p_zero - 1
     else
        llr(i) = real(p_one) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
        p_one = p_one - 1
     end if
  end do
  nflip = 0
  do i = 1, N
     if (row1(i) == 0_1) then
        nflip = nflip + 1
        if (nflip == 60 .or. nflip == 65 .or. nflip == 70) llr(i) = -llr(i)
     end if
  end do
  apmask = 0_1
  do depth = 0, 5
     call osd240_101_owned(work, llr, 77, apmask, depth, msg1, cw1, nh1, d1)
     call check_metrics(llr, cw1, nh1, d1, 'osd240_101 non-systematic')
     if (nh1 /= g_ns_nh(depth + 1) .or. &
         .not. (abs(d1 - g_ns_dmin(depth + 1)) <= 1.0e-4 * max(1.0, g_ns_dmin(depth + 1))) .or. &
         hash_bits(msg1, 101) /= g_ns_msg_h(depth + 1) .or. &
         hash_bits(cw1, N) /= g_ns_cw_h(depth + 1)) then
        print '(a,i0)', 'FAIL osd240_101 non-systematic mismatch depth=', depth
        error stop 1
     end if
  end do

  ! 5) Single bit-63 mismatches in full-codeword and parity words (INT64_MIN)
  !    to exercise pc64, dist_par_full, dist240_full, and dist240_bounded without UB.
  b63_cols = [64, 128, 192, 141, 205]
  apmask = 0_1
  do ib = 1, size(b63_cols)
     do i = 1, N
        llr(i) = real(241 - i) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
     end do
     llr(b63_cols(ib)) = -llr(b63_cols(ib))
     do depth = 0, 5
        call osd240_101_owned(work, llr, 77, apmask, depth, msg1, cw1, nh1, d1)
        call check_metrics(llr, cw1, nh1, d1, 'osd240_101 bit63')
        if (depth >= 1 .or. b63_cols(ib) > 77) then
           if (nh1 /= 1 .or. any(cw1 /= cw_ref) .or. any(msg1 /= msg_ref)) then
              print '(a,i0,a,i0)', 'FAIL osd240_101 bit63 col=', b63_cols(ib), ' depth=', depth
              error stop 1
           end if
        end if
     end do
  end do

  ! Negative depth matches depth 0.
  apmask = 0_1
  call make_llr(cw_true, 0.0, 2.0, llr)
  call osd240_101_owned(work, llr, 91, apmask, 0, msg1, cw1, nh1, d1)
  call osd240_101_owned(work, llr, 91, apmask, -1, msg2, cw2, nh2, d2)
  if (nh1 /= nh2 .or. d1 /= d2 .or. any(cw1 /= cw2) .or. any(msg1 /= msg2)) then
     print '(a)', 'FAIL osd240_101 negative depth mismatch'
     error stop 1
  end if

  ! Non-finite inputs must preserve reference dense sum(nxor*absrx) behavior:
  ! matched -Inf or NaN yields dmin=NaN and the exact order-0 candidate.
  apmask = 0_1
  llr = -1.0
  llr(1) = ieee_value(1.0, ieee_negative_inf)
  call osd240_101_owned(work, llr, 91, apmask, 3, msg1, cw1, nh1, d1)
  if (.not. ieee_is_nan(d1) .or. nh1 /= 0 .or. &
      hash_bits(msg1, 101) /= 966839476800_int64 .or. &
      hash_bits(cw1, N) /= 136558766172_int64) then
     print '(a)', 'FAIL osd240_101 non-finite -Inf did not match reference'
     error stop 1
  end if

  llr = -1.0
  llr(1) = ieee_value(1.0, ieee_quiet_nan)
  call osd240_101_owned(work, llr, 91, apmask, 3, msg1, cw1, nh1, d1)
  if (.not. ieee_is_nan(d1) .or. nh1 /= 0 .or. &
      hash_bits(msg1, 101) /= 966839476800_int64 .or. &
      hash_bits(cw1, N) /= 136558766172_int64) then
     print '(a)', 'FAIL osd240_101 non-finite NaN did not match reference'
     error stop 1
  end if

  llr = -1.0
  llr(1) = ieee_value(1.0, ieee_quiet_nan)
  llr(2) = ieee_value(1.0, ieee_positive_inf)
  llr(3) = ieee_value(1.0, ieee_negative_inf)
  llr(4) = 2.0
  call osd240_101_owned(work, llr, 91, apmask, 3, msg1, cw1, nh1, d1)
  if (.not. ieee_is_nan(d1) .or. nh1 /= -86 .or. &
      hash_bits(msg1, 101) /= 514146886235_int64 .or. &
      hash_bits(cw1, N) /= 79374903123_int64) then
     print '(a)', 'FAIL osd240_101 mixed non-finite did not match reference'
     error stop 1
  end if

  call work%destroy()
  print '(a)', 'FST4 bit-packed OSD tests passed'

contains

  subroutine next_uniform(u_out)
    real, intent(out) :: u_out
    state = modulo(48271_int64 * state, 2147483647_int64)
    u_out = (real(state) + 1.0) / 2147483649.0
  end subroutine next_uniform

  subroutine make_llr(cw, amp, noise, llr_out)
    integer(kind=1), intent(in) :: cw(N)
    real, intent(in) :: amp, noise
    real, intent(out) :: llr_out(N)
    integer :: j
    real :: u1, u2, g
    do j = 1, N
       call next_uniform(u1)
       call next_uniform(u2)
       g = sqrt(-2.0 * log(u1)) * cos(6.2831853 * u2)
       llr_out(j) = amp * (2.0 * real(cw(j)) - 1.0) + noise * g
    end do
  end subroutine make_llr

  subroutine make_exact_llr(cw, seed, amp_q, noise_q, llr_out)
    integer(kind=1), intent(in) :: cw(N)
    integer(int64), intent(in) :: seed
    integer, intent(in) :: amp_q, noise_q
    real, intent(out) :: llr_out(N)
    integer(int64) :: s
    integer :: j, n_int, v_int
    s = seed
    do j = 1, N
       s = modulo(48271_int64 * s, 2147483647_int64)
       n_int = int(modulo(s, int(2 * noise_q + 1, int64))) - noise_q
       v_int = amp_q * (2 * int(cw(j)) - 1) + n_int
       if (v_int == 0) v_int = 1
       llr_out(j) = real(v_int) * 0.125
    end do
  end subroutine make_exact_llr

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

  subroutine check_metrics(llr_in, cw, nhard, dmin, label)
    real, intent(in) :: llr_in(N), dmin
    integer(kind=1), intent(in) :: cw(N)
    integer, intent(in) :: nhard
    character(len=*), intent(in) :: label
    logical :: mismatch(N)
    real :: expected_d
    integer :: expected_h

    mismatch = (cw == 1_1) .neqv. (llr_in >= 0.0)
    expected_h = count(mismatch)
    expected_d = sum(abs(llr_in), mask=mismatch)
    if (abs(nhard) /= expected_h) then
       print '(a,i0,a,i0)', 'FAIL '//trim(label)//' hard errors: got ', abs(nhard), ' expected ', expected_h
       error stop 1
    end if
    if (.not. (abs(dmin - expected_d) <= 1.0e-4 * max(1.0, expected_d))) then
       print *, 'FAIL '//trim(label)//' distance: got ', dmin, ' expected ', expected_d
       error stop 1
    end if
  end subroutine check_metrics

end program test_osd240_101_packed
