program test_ft8_cq_sync
  use iso_fortran_env, only: int64
  use ieee_arithmetic, only: ieee_is_finite
  use omp_lib, only: omp_get_thread_num
  use ft8_mod1, only: facx,windowx,lagcc,lagccbail,nfawide,nfbwide
  use ft8_coarse_sync, only: cooperative_first_pass
  use ft8_mtd_residual, only: mtd_max_subtractions_per_worker
  implicit none
  interface
    subroutine sync8var(residual,s,nfa,nfb,syncmin,nfqso,candidate,ncand,jzb,jzt,ipass, &
         lqsothread,ncandthin,ndtcenter,progress_generation)
      import mtd_max_subtractions_per_worker
      real, target, intent(in) :: residual(180000)
      real, intent(out) :: s(1920,372)
      real :: syncmin,candidate(4,mtd_max_subtractions_per_worker)
      integer, intent(in) :: nfa,nfb,nfqso,jzb,jzt,ipass,ncandthin,ndtcenter,progress_generation
      integer :: ncand
      logical(1), intent(in) :: lqsothread
    end subroutine
  end interface
  real, save, target :: audio(180000)
  real, save :: spectra(1920,372)
  real :: candidate(4,mtd_max_subtractions_per_worker),red(1920),scores(0:2)
  integer :: symbol,first,bin,freq,ncand,peak(1920),npatience,nthreads
  logical(1) :: cq(1920)
  logical :: handled,failed
  complex :: unused(1)
  common /patience/ npatience,nthreads

  ! Two impulses a quarter FFT apart give repeating magnitudes 2, sqrt(2), 0, sqrt(2).
  ! For both sqrt(2) bins the 17-bin sum is 8 + 9*sqrt(2). Subtract twice
  ! the tone magnitude and the upper neighbor (0 or 2). The lower of these
  ! scores is the 40th percentile of the four search bins.
  real, parameter :: background=8.+7.*sqrt(2.),expected=background/(background-2.)
  npatience=1
  nthreads=1
  facx=1.
  windowx=0.
  lagcc=.false.
  lagccbail=.false.
  nfawide=1000
  nfbwide=1009
  failed=.false.
  do symbol=7,15
    scores=-1.
    audio=0.
    first=(12+4*symbol-1)*480+241
    audio(first)=1.
    audio(first+960)=1.
    ! Tone 0 in the first eight CQ symbols, tone 1 in the ninth.
    bin=merge(323,321,symbol.lt.15)
    freq=nint(bin*3.125)
    call sync8var(audio,spectra,freq,freq,0.,0,candidate,ncand,0,0,1,.false._1,100,0,0)
    if(ncand.ne.1.or.candidate(4,1).ne.2.) error stop 'missing scalar CQ candidate'
    scores(0)=candidate(3,1)
    !$omp parallel num_threads(2) private(red,peak,cq,handled)
    call cooperative_first_pass(audio,0,0,1_int64,0_int64,[1,0,0,nfawide,nfbwide,0,0], &
         red,peak,cq,.true.,handled,0,2)
    if(.not.handled) error stop 'cooperative sync unavailable'
    if(.not.cq(bin)) error stop 'missing cooperative CQ candidate'
    scores(omp_get_thread_num()+1)=red(bin)
    !$omp end parallel
    if(any(.not.ieee_is_finite(scores)).or.any(abs(scores-expected).gt.1.e-5)) then
      print *, 'CQ symbol, expected, scalar, cooperative scores:',symbol,expected,scores
      failed=.true.
    endif
  enddo
  call four2a(unused,-1,1,1,1)
  if(failed) error stop 'CQ baseline did not exclude the adjacent frequency bin'
end program test_ft8_cq_sync
