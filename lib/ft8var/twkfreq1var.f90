module ft8var_frequency_rotation
  implicit none
  private
  public :: prepare_fine_frequency_rotation,apply_fine_frequency_rotation

  ! The 0.5 Hz and 0.25 Hz searches share a quarter-Hz grid out to +/-2.5 Hz.
  real, parameter, public :: fine_step_hz=0.25
  integer, parameter :: nsamples=3200
  complex, save :: rotation(0:nsamples-1,-10:10)

contains

  subroutine prepare_fine_frequency_rotation(twopi)
    real, intent(in) :: twopi
    real :: phase
    complex :: phasor,increment
    integer :: step,i

    do step=lbound(rotation,2),ubound(rotation,2)
       phase=-step*fine_step_hz*(twopi/200.0)
       increment=cmplx(cos(phase),sin(phase))
       phasor=cmplx(1.0,0.0)
       do i=0,nsamples-1
          ! Sample zero includes the first phase increment.
          phasor=phasor*increment
          rotation(i,step)=phasor
       enddo
    enddo
  end subroutine prepare_fine_frequency_rotation

  subroutine apply_fine_frequency_rotation(signal,step)
    complex, intent(inout) :: signal(0:nsamples-1)
    integer, intent(in) :: step

    signal=rotation(:,step)*signal
  end subroutine apply_fine_frequency_rotation

end module ft8var_frequency_rotation
