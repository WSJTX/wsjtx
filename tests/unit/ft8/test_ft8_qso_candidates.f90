program test_ft8_qso_candidates
  use iso_fortran_env, only: int64
  use ft8_coarse_cache, only: coarse_cache_lookup,coarse_cache_store
  use ft8_mod1, only: nfawide,nfbwide,lagcc,lagccbail
  use ft8_mtd_residual, only: mtd_prepare,mtd_publish_worker,mtd_capture_generation,mtd_finish, &
       mtd_worker_residual,mtd_worker_sync_spectra,mtd_residual_samples,mtd_max_subtractions_per_worker
  implicit none

  integer, parameter :: sync_bins=1920,sync_spectra=372
  integer, parameter :: low=-40,high=60,qso_frequency=1501
  integer, parameter :: bins(4)=[481,480,482,490],peak_times(4)=[30,25,36,20]
  real, parameter :: strengths(4)=[3.,1.2,4.,1.7]
  logical(1), parameter :: cq_flags(4)=[.false._1,.true._1,.true._1,.false._1]
  real, parameter :: peaks(4,4)=reshape([3.125*bins,0.04*(peak_times-1),strengths, &
       merge(2.,0.,cq_flags)],[4,4],order=[2,1])
  real, parameter :: virtual_peaks(4,2)=reshape([real :: real(qso_frequency),5.,0.,0., &
       real(qso_frequency),-5.,0.,0.],[4,2])
  interface
     subroutine sync8var(residual,s,nfa,nfb,syncmin,nfqso,candidate,ncand,jzb,jzt,ipass, &
          lqsothread,ncandthin,ndtcenter,progress_generation)
       import mtd_residual_samples,mtd_max_subtractions_per_worker,sync_bins,sync_spectra
       real, target, intent(in) :: residual(mtd_residual_samples)
       real, intent(out) :: s(sync_bins,sync_spectra)
       integer, intent(in) :: nfa,nfb,nfqso,jzb,jzt,ipass,ncandthin,ndtcenter,progress_generation
       logical(1), intent(in) :: lqsothread
       real :: candidate(4,mtd_max_subtractions_per_worker),syncmin
       integer :: ncand
     end subroutine sync8var
  end interface
  integer :: fields(7),peak_time(sync_bins)
  integer(int64) :: epoch,generation
  real :: red(sync_bins)
  real, allocatable :: audio(:)
  logical(1) :: cq(sync_bins)
  logical :: hit

  nfawide=1400
  nfbwide=1600
  lagcc=.false.
  lagccbail=.false.
  allocate(audio(mtd_residual_samples),source=0.)
  call mtd_prepare(audio,1)
  call mtd_publish_worker(1)
  call mtd_capture_generation(1,epoch,generation)
  fields=[1,low,high,nfawide,nfbwide,0,0]

  ! The cached spectrum has two QSO peaks and a stronger nearby peak at a different DT.
  red=0.
  peak_time=0
  cq=.false.
  red(bins)=strengths
  peak_time(bins)=peak_times
  cq(bins)=cq_flags
  call coarse_cache_lookup(epoch,generation,fields,red,peak_time,cq,hit)
  if(hit) error stop 'expected an empty coarse cache'
  call coarse_cache_store(epoch,generation,fields,minval(bins),maxval(bins),red,peak_time,cq)

  call assert_candidates(qso_frequency,.true._1,100, &
       reshape([peaks(:,1:2),virtual_peaks,peaks(:,3:4)],[4,6]))
  call assert_candidates(qso_frequency,.false._1,100,peaks)
  call assert_candidates(qso_frequency,.true._1,0,reshape([peaks(:,1:2),virtual_peaks],[4,4]))
  call assert_candidates(1600,.false._1,100,peaks(:,[3,1,4]))
  call mtd_finish(audio)

contains

  subroutine assert_candidates(frequency,qso_thread,thinning,expected)
    integer, intent(in) :: frequency,thinning
    logical(1), intent(in) :: qso_thread
    real, intent(in) :: expected(:,:)
    real :: candidate(4,mtd_max_subtractions_per_worker)
    integer :: n

    call sync8var(mtd_worker_residual(:,1),mtd_worker_sync_spectra(:,:,1),nfawide,nfbwide,1.3,frequency, &
         candidate,n,low,high,1,qso_thread,thinning,0,0)
    if(n.ne.size(expected,2)) then
       print *, 'Expected candidate count',size(expected,2),'got',n
       error stop 'unexpected number of FT8 candidates'
    endif
    if(any(candidate(:,:n).ne.expected)) error stop 'unexpected FT8 candidate values or order'
  end subroutine assert_candidates
end program test_ft8_qso_candidates
