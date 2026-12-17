module four2a_patience
  implicit none
  ! The calling thread's planning patience for four2a; below 0, /patience/'s.
  integer :: patience_override = -1
  !$omp threadprivate(patience_override)
end module four2a_patience

subroutine four2a(a,nfft,ndim,isign,iform)

! IFORM = 1, 0 or -1, as data is
! complex, real, or the first half of a complex array.  Transform
! values are returned in array DATA.  They are complex, real, or
! the first half of a complex array, as IFORM = 1, -1 or 0.

! The transform of a real array (IFORM = 0) dimensioned N(1) by N(2)
! by ... will be returned in the same array, now considered to
! be complex of dimensions N(1)/2+1 by N(2) by ....  Note that if
! IFORM = 0 or -1, N(1) must be even, and enough room must be
! reserved.  The missing values may be obtained by complex conjugation.  

! The reverse transformation of a half complex array dimensioned
! N(1)/2+1 by N(2) by ..., is accomplished by setting IFORM
! to -1.  In the N array, N(1) must be the true N(1), not N(1)/2+1.
! The transform will be real and returned to the input array.

! This version of four2a makes calls to the FFTW library to do the 
! actual computations.

  complex a(*)
  integer*8 fft_plan

  call four2a_get_plan(a,nfft,ndim,isign,iform,fft_plan)
  if(nfft.ge.0) call sfftw_execute(fft_plan)

end subroutine four2a

! Borrow a buffer-bound plan until cache cleanup after all decoding has joined.
! Plans are only appended while decoding runs, and nplan is published after the
! new entry is complete, so a plan already in the table is found without
! taking the lock.
subroutine four2a_get_plan(a,nfft,ndim,isign,iform,fft_plan)
  use fftw_tsan, only: wsjt_tsan_acquire_fftw, wsjt_tsan_release_fftw,      &
       wsjt_tsan_acquire_four2a_setup, wsjt_tsan_release_four2a_setup
  use fftw3
  use four2a_patience, only: patience_override
  parameter (NPMAX=2100)                 !Max number of stored plans
  parameter (NSMALL=16385)               !Max half complex size of "small" FFTs
  complex a(nfft)                        !Array to be transformed
  complex, allocatable :: backup(:)
  integer nn(NPMAX),ns(NPMAX),nf(NPMAX)  !Params of stored plans 
  integer*8 nl(NPMAX),nloc               !More params of plans
  integer*8 plan(NPMAX)                  !Pointers to stored plans
  integer*8, intent(out) :: fft_plan
  logical found_plan
  integer nplan_published
  data nplan/0/                          !Number of stored plans
  common/patience/npatience,nthreads     !Patience and threads for FFTW plans
  save plan,nplan,nn,ns,nf,nl

  fft_plan=0
  if(nfft.lt.0) go to 999

  nloc=loc(a)
  !$omp atomic read seq_cst
  nplan_published=nplan
  do i=1,nplan_published
     if(nfft.eq.nn(i) .and. isign.eq.ns(i) .and.                     &
          iform.eq.nf(i) .and. nloc.eq.nl(i)) then
        fft_plan=plan(i)
        return
     end if
  enddo

  found_plan = .false.
  !$omp critical(four2a_setup)
  call wsjt_tsan_acquire_four2a_setup()
  do i=1,nplan
     if(nfft.eq.nn(i) .and. isign.eq.ns(i) .and.                     &
          iform.eq.nf(i) .and. nloc.eq.nl(i)) then
        found_plan = .true.
        exit
     end if
  enddo

  if(i.ge.NPMAX) stop 'Too many FFTW plans requested.'

  if (.not. found_plan) then
     i=nplan+1

     nn(i)=nfft
     ns(i)=isign
     nf(i)=iform
     nl(i)=nloc

! Planning: FFTW_ESTIMATE, FFTW_ESTIMATE_PATIENT, FFTW_MEASURE, 
!            FFTW_PATIENT,  FFTW_EXHAUSTIVE
     npat=npatience
     if(patience_override.ge.0) npat=patience_override
     nflags=FFTW_ESTIMATE
     if(npat.eq.1) nflags=FFTW_ESTIMATE_PATIENT
     if(npat.eq.2) nflags=FFTW_MEASURE
     if(npat.eq.3) nflags=FFTW_PATIENT
     if(npat.eq.4) nflags=FFTW_EXHAUSTIVE

     if(nfft.le.NSMALL) then
        jz=nfft
        if(iform.le.0) jz=nfft/2+1
        allocate(backup(jz))
        backup(:)=a(1:jz)
     endif

     !$omp critical(fftw) ! serialize non thread-safe FFTW3 calls
     call wsjt_tsan_acquire_fftw()
     if(isign.eq.-1 .and. iform.eq.1) then
        call sfftw_plan_dft_1d(plan(i),nfft,a,a,FFTW_FORWARD,nflags)
     else if(isign.eq.1 .and. iform.eq.1) then
        call sfftw_plan_dft_1d(plan(i),nfft,a,a,FFTW_BACKWARD,nflags)
     else if(isign.eq.-1 .and. iform.eq.0) then
        call sfftw_plan_dft_r2c_1d(plan(i),nfft,a,a,nflags)
     else if(isign.eq.1 .and. iform.eq.-1) then
        call sfftw_plan_dft_c2r_1d(plan(i),nfft,a,a,nflags)
     else
        stop 'Unsupported request in four2a'
     endif
     call wsjt_tsan_release_fftw()
     !$omp end critical(fftw)

     if(allocated(backup)) then
        a(1:size(backup))=backup
        deallocate(backup)
     endif
     !$omp atomic write seq_cst
     nplan=i
  end if
  fft_plan=plan(i)
  call wsjt_tsan_release_four2a_setup()
  !$omp end critical(four2a_setup)
  return

999 continue

  !$omp critical(four2a_setup)
  call wsjt_tsan_acquire_four2a_setup()
  do i=1,nplan
! The test is only to silence a compiler warning:
     if(ndim.ne.-999) then
        !$omp critical(fftw) ! serialize non thread-safe FFTW3 calls
        call wsjt_tsan_acquire_fftw()
        call sfftw_destroy_plan(plan(i))
        call wsjt_tsan_release_fftw()
        !$omp end critical(fftw)
     end if
  enddo
  !$omp atomic write seq_cst
  nplan=0
  call wsjt_tsan_release_four2a_setup()
  !$omp end critical(four2a_setup)

  return
end subroutine four2a_get_plan
