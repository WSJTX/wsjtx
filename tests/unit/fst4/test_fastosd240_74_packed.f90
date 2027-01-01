! SPDX-License-Identifier: GPL-3.0-or-later
!
! Unit tests for the bit-packed FST4W ordered-statistics decoder (fastosd240_74):
! codeword recovery across effective lengths k=50/66/74, depths 0..4,
! exact magnitude ties, workspace reuse parity, depth clamping, CRC/distance
! invariants, and non-finite inputs.
program test_fastosd240_74_packed
  use iso_fortran_env, only: int64
  use, intrinsic :: ieee_arithmetic, only: ieee_value, ieee_positive_inf, &
       ieee_negative_inf, ieee_quiet_nan
  use fst4_osd_workspace, only: fst4_osd_workspace_type
  use fastosd240_74_module, only: fastosd240_74_owned
  implicit none

  integer, parameter :: N = 240
  integer, parameter :: ks(3) = [50, 66, 74]
  type(fst4_osd_workspace_type), target :: work, fresh
  integer(kind=1) :: msg_true(74), cw_true(N), apmask(N)
  integer(kind=1) :: msg1(74), msg2(74), cw1(N), cw2(N)
  real :: llr(N), d1, d2, u
  integer :: ik, k, depth, i, ncrc24, nh1, nh2, nbadcrc
  character(len=24) :: c24
  integer(int64) :: state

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

  ! Non-finite inputs (NaN, +Inf, -Inf) must complete cleanly without crashing.
  call make_llr(cw_true, 1.5, 1.0, llr)
  llr(1) = ieee_value(1.0, ieee_quiet_nan)
  llr(2) = ieee_value(1.0, ieee_positive_inf)
  llr(3) = ieee_value(1.0, ieee_negative_inf)
  call fastosd240_74_owned(work, llr, 66, apmask, 2, msg1, cw1, nh1, d1)
  if (any(cw1 /= 0_1 .and. cw1 /= 1_1)) then
     print '(a)', 'FAIL fastosd240_74 non-binary codeword on non-finite input'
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
    if (abs(dmin - expected_d) > 1.0e-4 * max(1.0, expected_d)) then
       print *, 'FAIL '//trim(label)//' distance: got ', dmin, ' expected ', expected_d
       error stop 1
    end if
  end subroutine check_metrics

end program test_fastosd240_74_packed
