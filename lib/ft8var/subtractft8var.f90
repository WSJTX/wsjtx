subroutine subtractft8var(residual,itone,f0,dt,delta,cref)

! Subtract an ft8 signal
!
! Measured signal  : dd(t)    = a(t)cos(2*pi*f0*t+theta(t))
! Reference signal : cref(t)  = exp( j*(2*pi*f0*t+phi(t)) )
! Complex amp      : cfilt(t) = LPF[ dd(t)*CONJG(cref(t)) ]
! Subtract         : dd(t)    = dd(t) - 2*REAL{cref*cfilt}
!
! delta(i) returns what was added to residual at frame sample i, and zero where
! the frame lies outside the buffer.  cref is the caller's scratch for the
! reference waveform, so concurrent callers each pass their own.

  use ft8_mod1, only : NFILT1,endcorr
  use ft8_mtd_residual, only : mtd_start_sample
! NMAX=15*12000,NFRAME=1920*79
  parameter (NMAX=180000,NFRAME=151680)
  complex*16 erot(0:NFILT1-1)
  real sumw
  real*8 twopi8
  logical first
  real, intent(inout) :: residual(NMAX)
  real, intent(out) :: delta(NFRAME)
  complex, intent(out) :: cref(NFRAME)
  integer, intent(in) :: itone(79)
  real, intent(in) :: f0,dt
  data first/.true./
  save erot,sumw,first
  !$omp threadprivate(erot,sumw,first)

  if(first) then
     pi=4.0*atan(1.0)
! sumw must equal the one cwfilter uses for endcorr
     sumw=0.0
     do j=-NFILT1/2,NFILT1/2
        sumw=sumw+cos(pi*j/NFILT1)**2
     enddo
     twopi8=8.0d0*atan(1.0d0)
     do k=0,NFILT1-1
        erot(k)=dcmplx(cos(twopi8*k/NFILT1),sin(twopi8*k/NFILT1))
     enddo
     first=.false.
  endif

  nstart=mtd_start_sample(dt)
  call gen_ft8wavevar(itone,79,1920,2.0,12000.0,f0,cref,xjunk,1,NFRAME)
  call lowpass(delta,nframe)
! The filter reads residual until the last sample leaves its window.
  do i=max(1,2-nstart),min(nframe,NMAX+1-nstart)
     residual(nstart+i-1)=residual(nstart+i-1)+delta(i)
  enddo
  return

contains

  complex function cin(k)
! The signal times the conjugate reference, zero outside the frame and the buffer.
    integer k,id
    id=nstart-1+k
    if(k.ge.1 .and. k.le.nframe .and. id.ge.1 .and. id.le.NMAX) then
       cin=residual(id)*conjg(cref(k))
    else
       cin=0.0
    endif
  end function cin

  subroutine lowpass(correction,n)
! correction(i) = -2*REAL(cfilt(i)*cref(i)) inside the buffer, 0 outside, where
! cfilt(i) = sum(j=-NFILT1/2:NFILT1/2) window(j)/sumw * cin(i+1+j), with cin=0
! outside 1..n (the assumption endcorr is built on), times endcorr within
! NFILT1/2+1 samples of either end of the frame.  The window,
! cos(pi*j/NFILT1)**2 = (1+cos(2*pi*j/NFILT1))/2, is a constant plus one cosine,
! so the sum is sa/2 + (conjg(e)*sc + e*sb)/4, where e=erot(mod(i+1,NFILT1))
! and sa, sb, sc are the running sums of cin, cin*conjg(erot) and cin*erot over
! the window; each output slides them by one sample.  The sums are double
! precision so that adding and removing about 150000 samples does not drift.
! The window is centred on sample i+1, not i.  The tables are the same in every
! thread but are built per thread so that no thread depends on another's first call.
    integer n
    real correction(n)
    complex c
    complex*16 sa,sb,sc,t,u
    integer i,k,h,id
    h=NFILT1/2
    sa=0; sb=0; sc=0
    do k=1,min(n,2+h)                       !window for i=1 is k=2-h..2+h
       t=cin(k)
       sa=sa+t
       sb=sb+t*conjg(erot(modulo(k,NFILT1)))
       sc=sc+t*erot(modulo(k,NFILT1))
    enddo
    do i=1,n
       u=0.25d0*(conjg(erot(modulo(i+1,NFILT1)))*sc + erot(modulo(i+1,NFILT1))*sb)
       c=(0.5d0*sa+u)/sumw
       if(i.le.h+1) c=c*endcorr(i)
       if(i.ge.n-h) c=c*endcorr(n+1-i)
       id=nstart-1+i
       if(id.ge.1 .and. id.le.NMAX) then
          correction(i)=-2*REAL(c*cref(i))
       else
          correction(i)=0.0
       endif
       k=i+2+h                              !enters for the next sample
       if(k.le.n) then
          t=cin(k)
          sa=sa+t
          sb=sb+t*conjg(erot(modulo(k,NFILT1)))
          sc=sc+t*erot(modulo(k,NFILT1))
       endif
       k=i+1-h                              !leaves
       if(k.ge.1) then
          t=cin(k)
          sa=sa-t
          sb=sb-t*conjg(erot(modulo(k,NFILT1)))
          sc=sc-t*erot(modulo(k,NFILT1))
       endif
    enddo
  end subroutine lowpass

end subroutine subtractft8var
