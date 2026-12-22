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

  use ft8_mod1, only : NFILT1,endcorr,window1_sum
  use ft8_mtd_residual, only : mtd_start_sample
! NMAX=15*12000,NFRAME=1920*79
  parameter (NMAX=180000,NFRAME=151680)
  real*8, parameter :: twopi8=8.0d0*atan(1.0d0)
  complex*16, parameter :: erot(0:NFILT1-1)= &
       [(cmplx(cos(twopi8*k/NFILT1),sin(twopi8*k/NFILT1),kind=8),k=0,NFILT1-1)]
  real, intent(inout) :: residual(NMAX)
  real, intent(out) :: delta(NFRAME)
  complex, intent(out) :: cref(NFRAME)
  integer, intent(in) :: itone(79)
  real, intent(in) :: f0,dt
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
! cfilt(i) = sum(j=-h:h) window(j)/window1_sum * cin(i+1+j), h=NFILT1/2, with cin=0
! outside 1..n (the assumption endcorr is built on), times endcorr within h+1
! samples of either end of the frame.  The window is centred on sample i+1, not i.
! With phi(k) = 2*pi*k/NFILT1, window(j) = (1+cos(phi(j)))/2 and
! cos(phi(k)-phi(o)) = cos(phi(k))cos(phi(o)) + sin(phi(k))sin(phi(o)), the sum
! is (sa + cos(phi(o))*sp + sin(phi(o))*sq)/2 for o=i+1, where sa, sp and sq are
! the window's sums of cin(k), cin(k)*cos(phi(k)) and cin(k)*sin(phi(k)).  The
! samples entering and leaving the window lie half a period from o+1 and o, so
! their weights are the negated table entries at o+1 and o.  The sums are
! double precision so that adding and removing about 150000 samples does not
! drift.
    integer n
    real correction(n)
    real*8, parameter :: scale=-1.0d0/window1_sum
    complex*16 sa,sp,sq,t,tin,tout,w
    real*8 co,so,cn,sn,f
    integer i,k,h,o,id
    h=NFILT1/2
    sa=0; sp=0; sq=0
    do k=1,min(n,2+h)                       !window for i=1 is k=2-h..2+h
       t=cin(k)
       sa=sa+t
       sp=sp+t*real(erot(k),8)
       sq=sq+t*aimag(erot(k))
    enddo
    o=2
    co=real(erot(o),8); so=aimag(erot(o))
    do i=1,n
       w=sa+co*sp+so*sq
       id=nstart-1+i
       if(id.ge.1 .and. id.le.NMAX) then
          f=scale
          if(i.le.h+1) f=f*endcorr(i)
          if(i.ge.n-h) f=f*endcorr(n+1-i)
          correction(i)=f*(real(w,8)*real(cref(i))-aimag(w)*aimag(cref(i)))
       else
          correction(i)=0.0
       endif
       o=o+1
       if(o.eq.NFILT1) o=0
       cn=real(erot(o),8); sn=aimag(erot(o))
       tin=cin(i+2+h)
       tout=cin(i+1-h)
       sa=sa+(tin-tout)
       sp=sp+(tout*co-tin*cn)
       sq=sq+(tout*so-tin*sn)
       co=cn; so=sn
    enddo
  end subroutine lowpass

end subroutine subtractft8var
