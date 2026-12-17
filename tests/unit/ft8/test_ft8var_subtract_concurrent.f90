program test_ft8var_subtract_concurrent
! subtractft8var called from several threads at once gives exactly what the
! same calls give one after another, in both the residual and the returned
! delta.  Each thread reuses its own reference scratch, chosen by its thread
! number as the MTD workers do, and builds its own filter tables on its first
! call.
  use omp_lib
  use ft8_mod1, only: endcorr
  implicit none
  interface
    subroutine subtractft8var(residual,itone,f0,dt,delta,cref)
      real, intent(inout) :: residual(180000)
      integer, intent(in) :: itone(79)
      real, intent(in) :: f0,dt
      real, intent(out) :: delta(151680)
      complex, intent(out) :: cref(151680)
    end subroutine subtractft8var
  end interface
  integer, parameter :: NJOB=8,NTHREAD=4,NMAX=180000,NFRAME=151680
  real, allocatable :: serial(:,:),parallel(:,:),source(:)
  real, allocatable :: serial_delta(:,:),parallel_delta(:,:)
  complex, allocatable :: cref(:,:)
  real :: f0(NJOB),dt(NJOB)
  integer :: itone(79),i,j,worker
  integer(8) :: state

  allocate(serial(NMAX,NJOB),parallel(NMAX,NJOB),source(NMAX))
  allocate(serial_delta(NFRAME,NJOB),parallel_delta(NFRAME,NJOB),cref(NFRAME,NTHREAD))
  endcorr=1.0
  state=20261113_8
  do j=1,NMAX
    state=modulo(48271_8*state,2147483647_8)
    source(j)=100.0*(2*real(state)/2147483647.-1)
  enddo
  do i=1,79
    itone(i)=modulo(3*i+i*i/7,8)
  enddo
  do j=1,NJOB
    f0(j)=800.0+250.0*j
    dt(j)=-0.3+0.4*j
    serial(:,j)=source
    parallel(:,j)=source
  enddo

  do j=1,NJOB
    call subtractft8var(serial(:,j),itone,f0(j),dt(j),serial_delta(:,j),cref(:,1))
  enddo
!$omp parallel do num_threads(NTHREAD) schedule(static,1) private(j,worker)
  do j=1,NJOB
    worker=omp_get_thread_num()+1
    call subtractft8var(parallel(:,j),itone,f0(j),dt(j),parallel_delta(:,j), &
         cref(:,worker))
  enddo
!$omp end parallel do

  do j=1,NJOB
    if(any(serial(:,j).ne.parallel(:,j))) error stop 'parallel subtraction differs from serial'
    if(any(serial_delta(:,j).ne.parallel_delta(:,j))) error stop 'parallel delta differs from serial'
    if(all(serial(:,j).eq.source)) error stop 'subtraction changed nothing'
  enddo
  print *,'test_ft8var_subtract_concurrent passed'
end program
