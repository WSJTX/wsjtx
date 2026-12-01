! SPDX-License-Identifier: GPL-3.0-or-later
program test_four2a_input
  use, intrinsic :: ieee_arithmetic, only: ieee_is_finite
  implicit none
  integer, parameter :: nfft = 96, nh = nfft/2
  real, parameter :: tolerance = 64*epsilon(1.0)
  complex :: samples(0:nfft-1), input(0:nfft-1), expected(0:nfft-1)
  complex :: packed(0:nh), real_expected(0:nh)
  real :: real_samples(0:nfft+1), real_input(0:nfft-1)
  integer :: npatience, nthreads, pass, k, shift
  real(8) :: angle
  complex :: phase
  character(len=4), parameter :: stage(2) = ['cold', 'warm']
  common /patience/ npatience,nthreads
  equivalence (packed,real_samples)

  npatience = 2  ! FFTW_MEASURE can overwrite the input on a plan miss.
  nthreads = 1
  call sfftw_forget_wisdom()

  do pass = 1, 2
     shift = 3*pass + 1
     input = 0
     input(0) = cmplx(0.5,-0.25)
     input(shift) = cmplx(-0.25,0.75)
     real_input = 0
     real_input(0) = 0.5
     real_input(shift) = -0.75
     do k = 0, nfft-1
        angle = -8.0d0*atan(1.0d0)*k*shift/nfft
        phase = cmplx(cos(angle),sin(angle))
        expected(k) = input(0) + input(shift)*phase
        if (k <= nh) real_expected(k) = real_input(0) + real_input(shift)*phase
     end do

     samples = input
     call four2a(samples,nfft,1,-1,1)
     call check(stage(pass)//' complex forward',samples,expected)
     call four2a(samples,nfft,1,1,1)
     call check(stage(pass)//' complex inverse',samples/nfft,input)

     real_samples(0:nfft-1) = real_input
     real_samples(nfft:) = 0
     call four2a(packed,nfft,1,-1,0)
     call check(stage(pass)//' real forward',packed,real_expected)
     call four2a(packed,nfft,1,1,-1)
     call check(stage(pass)//' real inverse',cmplx(real_samples(0:nfft-1)/nfft),cmplx(real_input))
  end do

  call four2a(samples,-1,1,0,0)
  call sfftw_forget_wisdom()

contains

  subroutine check(label,actual,reference)
    character(len=*), intent(in) :: label
    complex, intent(in) :: actual(:), reference(:)

    if (.not. all(ieee_is_finite(real(actual)) .and. ieee_is_finite(aimag(actual)))) error stop label
    if (maxval(abs(actual-reference)) > tolerance) error stop label
  end subroutine check
end program test_four2a_input
