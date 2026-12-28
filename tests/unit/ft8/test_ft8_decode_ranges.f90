program test_ft8_decode_ranges
  use ft8_decode_ranges, only: max_ft8_decode_ranges, partition_ft8_decode_range
  implicit none

  integer :: requested_ranges

  do requested_ranges=1,max_ft8_decode_ranges
     call assert_partition(200,1000,requested_ranges,requested_ranges)
  enddo

  call assert_empty_partition(4900,1000,12)
  call assert_partition(1000,1000,12,1)
  call assert_partition(999,1000,12,2)
  call assert_partition(4900,5000,12,12)
  call assert_upper_bounds(200,1000,11, &
       [272,345,418,491,564,637,710,783,856,928,1000])
  call assert_upper_bounds(200,1000,12, &
       [266,333,400,467,534,601,668,735,802,868,934,1000])
  call assert_candidate_ranges()

contains

  subroutine assert_candidate_ranges()
    use iso_fortran_env, only: int64
    use ft8_coarse_cache, only: coarse_cache_lookup,coarse_cache_store
    use ft8_mod1, only: nfawide,nfbwide,lagcc,lagccbail
    use ft8_mtd_residual, only: mtd_prepare,mtd_publish_worker,mtd_capture_generation,mtd_finish, &
         mtd_worker_residual,mtd_worker_sync_spectra,mtd_residual_samples,mtd_sync_bins,mtd_sync_spectra, &
         mtd_max_candidates
    interface
       subroutine sync8var(residual,s,nfa,nfb,syncmin,nfqso,candidate,ncand,jzb,jzt,ipass, &
            lqsothread,ncandthin,ndtcenter,progress_generation)
         import mtd_residual_samples,mtd_sync_bins,mtd_sync_spectra,mtd_max_candidates
         real, target, intent(in) :: residual(mtd_residual_samples)
         real, intent(out) :: s(mtd_sync_bins,mtd_sync_spectra)
         integer, intent(in) :: nfa,nfb,nfqso,jzb,jzt,ipass,ncandthin,ndtcenter,progress_generation
         logical(1), intent(in) :: lqsothread
         real :: candidate(4,mtd_max_candidates),syncmin
         integer :: ncand
       end subroutine sync8var
    end interface
    integer, parameter :: first=32,last=633,nfqso=1001
    integer :: lo(max_ft8_decode_ranges),hi(max_ft8_decode_ranges),nranges
    integer :: i,partitions,k,n,expected,fields(7),peak(mtd_sync_bins)
    integer(int64) :: epoch,generation
    real :: red(mtd_sync_bins),candidate(4,mtd_max_candidates)
    real, allocatable :: audio(:)
    logical(1) :: cq(mtd_sync_bins)
    logical :: hit

    ! Cache a peak in each bin. Adjacent peaks differ by 160 ms so none are near duplicates.
    nfawide=100
    nfbwide=1978
    lagcc=.false.
    lagccbail=.false.
    allocate(audio(mtd_residual_samples))
    audio=0.
    call mtd_prepare(audio,1)
    call mtd_publish_worker(1)
    call mtd_capture_generation(1,epoch,generation)
    fields=[1,-62,62,nfawide,nfbwide,0,0]
    call coarse_cache_lookup(epoch,generation,fields,red,peak,cq,hit)
    if(hit) error stop 'expected an empty coarse cache'
    do i=1,mtd_sync_bins
       red(i)=real(i)
       peak(i)=1+4*mod(i,2)
       cq(i)=mod(i,2).eq.0
    enddo
    call coarse_cache_store(epoch,generation,fields,first,last,red,peak,cq)

    ! Keep the QSO outside the search so every peak is ordered by sync.
    do partitions=2,1,-1
       call partition_ft8_decode_range(nfawide,nfbwide,partitions,lo,hi,nranges)
       expected=last
       do i=nranges,1,-1
          call sync8var(mtd_worker_residual(:,1),mtd_worker_sync_spectra(:,:,1),lo(i),hi(i),1.3,0, &
               candidate,n,-62,62,1,.false._1,100,0,0)
          do k=1,n
             if(candidate(1,k).ne.expected*3.125) error stop 'candidate frequency missing or out of order'
             if(candidate(4,k).ne.merge(2.,0.,cq(expected))) error stop 'candidate CQ flag changed'
             expected=expected-1
          enddo
       enddo
       if(expected.ne.first-1) error stop 'coarse candidates lost across decode ranges'
    enddo
    call sync8var(mtd_worker_residual(:,1),mtd_worker_sync_spectra(:,:,1),nfawide,nfbwide,1.3,nfqso, &
         candidate,n,-62,62,1,.true._1,100,0,0)
    if(n.lt.4) error stop 'missing QSO candidates'
    if(any(candidate(1,1:4).ne.[1003.125,1000.,1001.,1001.])) error stop 'QSO priority changed'
    if(any(candidate(2,3:4).ne.[5.,-5.])) error stop 'missing virtual QSO candidates'
    call sync8var(mtd_worker_residual(:,1),mtd_worker_sync_spectra(:,:,1),nfawide,nfbwide,1.3,nfqso, &
         candidate,n,-62,62,1,.true._1,0,0,0)
    if(n.ne.4) error stop 'candidate thinning must retain the four QSO entries'
    call mtd_finish(audio)
  end subroutine assert_candidate_ranges

  subroutine assert_empty_partition(nfa,nfb,requested_ranges)
    integer, intent(in) :: nfa,nfb,requested_ranges
    integer :: range_low(max_ft8_decode_ranges)
    integer :: range_high(max_ft8_decode_ranges)
    integer :: nranges

    call partition_ft8_decode_range(nfa,nfb,requested_ranges,range_low,range_high,nranges)
    if(nranges.ne.0) error stop 'reversed range must produce no partitions'
  end subroutine assert_empty_partition

  subroutine assert_upper_bounds(nfa,nfb,requested_ranges,expected_high)
    integer, intent(in) :: nfa,nfb,requested_ranges
    integer, intent(in) :: expected_high(:)
    integer :: range_low(max_ft8_decode_ranges)
    integer :: range_high(max_ft8_decode_ranges)
    integer :: nranges

    call partition_ft8_decode_range(nfa,nfb,requested_ranges,range_low,range_high,nranges)
    if(nranges.ne.size(expected_high)) error stop 'unexpected exact partition count'
    if(any(range_high(1:nranges).ne.expected_high)) error stop 'unexpected partition boundary'
  end subroutine assert_upper_bounds

  subroutine assert_partition(nfa,nfb,requested_ranges,expected_ranges)
    integer, intent(in) :: nfa,nfb,requested_ranges,expected_ranges
    integer :: i,max_width,min_width,nranges
    integer :: range_low(max_ft8_decode_ranges)
    integer :: range_high(max_ft8_decode_ranges)

    call partition_ft8_decode_range(nfa,nfb,requested_ranges,range_low,range_high,nranges)

    if(nranges.ne.expected_ranges) error stop 'unexpected partition count'
    if(range_low(1).ne.nfa) error stop 'partitioning changed the lower bound'
    if(range_high(nranges).ne.nfb) error stop 'partitioning changed the upper bound'

    do i=1,nranges
       if(range_low(i).gt.range_high(i)) error stop 'partition is reversed'
       if(i.gt.1) then
          if(range_low(i).ne.range_high(i-1)+1) error stop 'partitions are not contiguous'
       endif
    enddo

    min_width=minval(range_high(1:nranges)-range_low(1:nranges)+1)
    max_width=maxval(range_high(1:nranges)-range_low(1:nranges)+1)
    if(max_width-min_width.gt.1) error stop 'partitions are not balanced'
  end subroutine assert_partition

end program test_ft8_decode_ranges
