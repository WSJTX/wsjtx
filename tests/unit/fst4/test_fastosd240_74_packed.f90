! SPDX-License-Identifier: GPL-3.0-or-later
!
! Unit tests for the bit-packed FST4W ordered-statistics decoder (fastosd240_74):
! codeword recovery across effective lengths k=50/63/66/74, depths 0..4,
! pinned reference-decoder golden outputs for noisy/tied inputs and a
! second-basis winner, rem=63 and bit-63 mismatch coverage, workspace reuse
! parity, depth clamping, CRC/distance invariants, and non-finite inputs.
program test_fastosd240_74_packed
  use iso_fortran_env, only: int64
  use, intrinsic :: ieee_arithmetic, only: ieee_is_nan, ieee_value, &
       ieee_positive_inf, ieee_negative_inf, ieee_quiet_nan
  use fst4_osd_workspace, only: fst4_osd_workspace_type
  use fastosd240_74_module, only: fastosd240_74_owned
  implicit none

  integer, parameter :: N = 240
  integer, parameter :: ks(3) = [50, 66, 74]
  integer, parameter :: g_ks(4) = [50, 63, 66, 74]
  ! Pinned reference outputs from the original (unpacked) fastosd240_74 decoder
  ! for exact binary IEEE-754 LLRs with injected magnitude ties, indexed (depth+1, ik).
  integer, parameter :: g_nh(5, 4) = reshape([ &
       97,  81,  79,  79,  73, &
      -89, -89, -75, -71, -65, &
      -83, -75, -69, -65, -67, &
      -88, -68, -68, -56, -56  ], [5, 4])
  real, parameter :: g_dmin(5, 4) = reshape([ &
      113.7500, 98.0000, 92.0000, 87.6250, 83.1250, &
       89.3750, 89.3750, 84.1250, 78.5000, 72.3750, &
       86.5000, 72.1250, 66.7500, 64.7500, 64.3750, &
       76.5000, 56.5000, 56.5000, 48.0000, 48.0000  ], [5, 4])
  integer(int64), parameter :: g_msg_h(5, 4) = reshape([ &
      708147168424_int64, 343345507017_int64, 173623518624_int64, 417688797439_int64, 396872242863_int64, &
      837191570655_int64, 837191570655_int64, 486465450565_int64, 471637331194_int64, 476497191873_int64, &
      865526087877_int64, 284849184294_int64, 742221664752_int64, 293835437767_int64, 214376486257_int64, &
      761568698062_int64, 947421532240_int64, 947421532240_int64, 358785241757_int64, 358785241757_int64  ], [5, 4])
  integer(int64), parameter :: g_cw_h(5, 4) = reshape([ &
      130763217745_int64, 261814786447_int64, 623592063800_int64,  93554469074_int64, 929255943522_int64, &
      990832315203_int64, 990832315203_int64, 910269629228_int64, 658213066494_int64, 772142834750_int64, &
      938490877940_int64, 526958038758_int64, 775488085501_int64, 419516607462_int64, 997719133554_int64, &
      331372633084_int64, 736907361706_int64, 736907361706_int64, 413434965953_int64, 413434965953_int64  ], [5, 4])

  type(fst4_osd_workspace_type), target :: work, fresh
  integer(kind=1) :: msg_true(74), cw_true(N), apmask(N)
  integer(kind=1) :: msg_ref(74), cw_ref(N)
  integer(kind=1) :: msg1(74), msg2(74), cw1(N), cw2(N)
  real :: llr(N), d1, d2, u
  integer :: ik, k, depth, i, ncrc24, nh1, nh2, nbadcrc, b63_cols(3), ib
  character(len=24) :: c24
  integer(int64) :: state, st_ref

  state = 20270101_int64
  apmask = 0_1
  msg_true = 0_1
  do i = 1, 50
     call next_uniform(u)
     if (u > 0.5) msg_true(i) = 1_1
  end do
  call get_crc24(msg_true, 74, ncrc24)
  write(c24, '(b24.24)') ncrc24
  read(c24, '(24i1)') msg_true(51:74)
  call encode240_74(msg_true, cw_true)

  do ik = 1, size(ks)
     k = ks(ik)
     call make_llr(cw_true, 2.5, 1.4, llr)
     llr(10) = sign(abs(llr(5)), llr(10))
     llr(25) = sign(abs(llr(5)), llr(25))
     do depth = 1, 4
        call fastosd240_74_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
        call fastosd240_74_owned(fresh, llr, k, apmask, depth, msg2, cw2, nh2, d2)
        call fresh%destroy()
        if (nh1 /= nh2 .or. d1 /= d2 .or. any(cw1 /= cw2) .or. any(msg1 /= msg2)) then
           print '(a,i0,a,i0)', 'FAIL fastosd240_74 reuse parity k=', k, ' depth=', depth
           error stop 1
        end if
        call check_metrics(llr, cw1, nh1, d1, 'fastosd240_74 recovery')
        if (depth >= 2) then
           if (nh1 < 0 .or. any(cw1 /= cw_true) .or. any(msg1 /= msg_true)) then
              print '(a,i0,a,i0)', 'FAIL fastosd240_74 recovery k=', k, ' depth=', depth
              error stop 1
           end if
        end if
     end do

     ! Pure-noise metric consistency, CRC sign convention, and depth bounds.
     call make_llr(cw_true, 0.0, 2.0, llr)
     do depth = 0, 3
        call fastosd240_74_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
        call check_metrics(llr, cw1, nh1, d1, 'fastosd240_74 noise')
        call get_crc24(msg1, 74, nbadcrc)
        if ((nbadcrc == 0) .neqv. (nh1 >= 0)) then
           print '(a)', 'FAIL fastosd240_74 CRC sign mismatch'
           error stop 1
        end if
     end do
  end do

  ! Pinned original-decoder golden checks for noisy/tied inputs at k=50/63/66/74,
  ! depths 0..4 (k=63 also exercises the rem=63 column-permutation mask path).
  st_ref = 135792468_int64
  msg_ref = 0_1
  do i = 1, 50
     st_ref = modulo(48271_int64 * st_ref, 2147483647_int64)
     if (mod(st_ref, 2_int64) == 1_int64) msg_ref(i) = 1_1
  end do
  call get_crc24(msg_ref, 74, ncrc24)
  write(c24, '(b24.24)') ncrc24
  read(c24, '(24i1)') msg_ref(51:74)
  call encode240_74(msg_ref, cw_ref)

  do ik = 1, size(g_ks)
     k = g_ks(ik)
     call make_exact_llr(cw_ref, 10000_int64 + int(k, int64) * 97_int64, 4, 24, llr)
     llr(10) = sign(abs(llr(5)), llr(10))
     llr(25) = sign(abs(llr(5)), llr(25))
     llr(100) = sign(abs(llr(60)), llr(100))
     do depth = 0, 4
        call fastosd240_74_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
        call check_metrics(llr, cw1, nh1, d1, 'fastosd240_74 golden')
        if (nh1 /= g_nh(depth + 1, ik) .or. &
            .not. (abs(d1 - g_dmin(depth + 1, ik)) <= 1.0e-4 * max(1.0, g_dmin(depth + 1, ik))) .or. &
            hash_bits(msg1, 74) /= g_msg_h(depth + 1, ik) .or. &
            hash_bits(cw1, N) /= g_cw_h(depth + 1, ik)) then
           print '(a,i0,a,i0)', 'FAIL fastosd240_74 golden mismatch k=', k, ' depth=', depth
           error stop 1
        end if
     end do
  end do

  ! Second-basis winner: 3 errors in basis-1 swap window [55..74] (cols 72,73,74)
  ! plus 1 error in [1..54] (col 50). Basis 1 has 4 basis errors (unrecoverable at
  ! depth 1..2, fails CRC24); basis 2 swaps cols 55..74 with 75..94 leaving only
  ! 1 basis error and recovers cw_ref exactly via order-1 search.
  do i = 1, N
     llr(i) = real(241 - i) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
  end do
  llr(50) = -llr(50)
  llr(72) = -llr(72)
  llr(73) = -llr(73)
  llr(74) = -llr(74)
  call fastosd240_74_owned(work, llr, 74, apmask, 0, msg1, cw1, nh1, d1)
  if (nh1 /= -82 .or. .not. (abs(d1 - 846.6250) <= 1.0e-3) .or. &
      hash_bits(cw1, N) /= 824793387043_int64) then
     print '(a)', 'FAIL fastosd240_74 basis2 depth-0 baseline mismatch'
     error stop 1
  end if
  do depth = 1, 2
     call fastosd240_74_owned(work, llr, 74, apmask, depth, msg1, cw1, nh1, d1)
     call check_metrics(llr, cw1, nh1, d1, 'fastosd240_74 basis2 winner')
     if (nh1 /= 4 .or. .not. (abs(d1 - 86.8750) <= 1.0e-4) .or. &
         any(msg1 /= msg_ref) .or. any(cw1 /= cw_ref)) then
        print '(a,i0)', 'FAIL fastosd240_74 basis2 winner depth=', depth
        error stop 1
     end if
  end do

  ! Single bit-63 mismatches (columns 64, 128, 192 -> word bit 63 = INT64_MIN)
  ! across k=63 (rem=63) and k=74 to exercise pc64 and dist240 without int64 UB.
  b63_cols = [64, 128, 192]
  do ib = 1, size(b63_cols)
     do i = 1, N
        llr(i) = real(241 - i) * 0.125 * (2.0 * real(cw_ref(i)) - 1.0)
     end do
     llr(b63_cols(ib)) = -llr(b63_cols(ib))
     do ik = 1, 2
        if (ik == 1) then
           k = 63
        else
           k = 74
        end if
        do depth = 0, 4
           call fastosd240_74_owned(work, llr, k, apmask, depth, msg1, cw1, nh1, d1)
           call check_metrics(llr, cw1, nh1, d1, 'fastosd240_74 bit63')
           if (depth >= 1 .or. b63_cols(ib) > k) then
              if (nh1 /= 1 .or. any(cw1 /= cw_ref) .or. any(msg1 /= msg_ref)) then
                 print '(a,i0,a,i0,a,i0)', 'FAIL fastosd240_74 bit63 col=', b63_cols(ib), &
                      ' k=', k, ' depth=', depth
                 error stop 1
              end if
           end if
        end do
     end do
  end do

  ! Negative depth matches depth 0; depth > 4 clamps to depth 4.
  call make_llr(cw_true, 0.0, 2.0, llr)
  call fastosd240_74_owned(work, llr, 66, apmask, 0, msg1, cw1, nh1, d1)
  call fastosd240_74_owned(work, llr, 66, apmask, -1, msg2, cw2, nh2, d2)
  if (nh1 /= nh2 .or. d1 /= d2 .or. any(cw1 /= cw2) .or. any(msg1 /= msg2)) then
     print '(a)', 'FAIL fastosd240_74 negative depth mismatch'
     error stop 1
  end if
  call fastosd240_74_owned(work, llr, 50, apmask, 4, msg1, cw1, nh1, d1)
  call fastosd240_74_owned(work, llr, 50, apmask, 99, msg2, cw2, nh2, d2)
  if (nh1 /= nh2 .or. d1 /= d2 .or. any(cw1 /= cw2) .or. any(msg1 /= msg2)) then
     print '(a)', 'FAIL fastosd240_74 depth > 4 clamping mismatch'
     error stop 1
  end if

  ! Non-finite inputs must preserve original dense sum(nxor*absrx) behavior:
  ! matched NaN or -Inf produces dmin=NaN and the exact order-0 candidate
  ! (including basis-2 fallback when basis 1 fails CRC).
  llr = -1.0
  llr(1) = ieee_value(1.0, ieee_quiet_nan)
  call fastosd240_74_owned(work, llr, 66, apmask, 2, msg1, cw1, nh1, d1)
  if (.not. ieee_is_nan(d1) .or. nh1 /= 0 .or. &
      hash_bits(msg1, 74) /= 830484256844_int64 .or. &
      hash_bits(cw1, N) /= 136558766172_int64) then
     print '(a)', 'FAIL fastosd240_74 non-finite NaN did not match reference'
     error stop 1
  end if

  llr = -1.0
  llr(1) = ieee_value(1.0, ieee_negative_inf)
  call fastosd240_74_owned(work, llr, 66, apmask, 2, msg1, cw1, nh1, d1)
  if (.not. ieee_is_nan(d1) .or. nh1 /= 0 .or. &
      hash_bits(msg1, 74) /= 830484256844_int64 .or. &
      hash_bits(cw1, N) /= 136558766172_int64) then
     print '(a)', 'FAIL fastosd240_74 non-finite -Inf did not match reference'
     error stop 1
  end if

  llr = -1.0
  llr(1) = ieee_value(1.0, ieee_quiet_nan)
  llr(2) = ieee_value(1.0, ieee_positive_inf)
  llr(3) = ieee_value(1.0, ieee_negative_inf)
  llr(4) = 2.0
  call fastosd240_74_owned(work, llr, 74, apmask, 2, msg1, cw1, nh1, d1)
  if (.not. ieee_is_nan(d1) .or. nh1 /= -80 .or. &
      hash_bits(msg1, 74) /= 900413763837_int64 .or. &
      hash_bits(cw1, N) /= 141272456127_int64) then
     print '(a)', 'FAIL fastosd240_74 mixed non-finite did not match reference'
     error stop 1
  end if

  call work%destroy()
  print '(a)', 'FST4W bit-packed OSD tests passed'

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

end program test_fastosd240_74_packed
