subroutine gen_cw_wave(message,ifreq,wave)

! Generate audio waveform for a short CW message.

  parameter (NMAX=98304)                 !2.048*48000
  character*(*) message
  integer icw(250)                       !Encoded CW message bits
  real*8 dt,twopi,phi,dphi,fsample,tdit,t
  real*4 wave(NMAX)                      !Generated waveform
  real, allocatable :: scratch(:,:)

  wave=0.
  call morse(message,icw,ncw)

  i1=0
  i2=0
  do i=1,ncw
     if(i1.eq.0 .and. icw(i).eq.1) i1=i
     if(icw(i).eq.1) i2=i+1
  enddo
  if(i1.lt.1 .or. i2.gt.200) return
  ncw=i2-i1+1
  icw(1:ncw)=icw(i1:i2)

  fsample=48000.d0
  nspd=2.048d0*fsample/ncw
  wpm=1.2d0*fsample/nspd
  dt=1.d0/fsample                    !Sample interval (s)
  tdit=nspd*dt
  twopi=8.d0*atan(1.d0)
  dphi=twopi*ifreq*dt
  phi=0.
  k=0                                !Start audio at t=0
  t=0.
  allocate(scratch(NMAX,3))
  associate (x => scratch(:,1), y => scratch(:,2), z => scratch(:,3))
    x=0.
    do i=1,NMAX
       t=t+dt
       j=t/tdit + 1
       phi=phi + dphi
       if(phi.gt.twopi) phi=phi-twopi
       xphi=phi
       k=k+1
       x(k)=icw(j)
       z(k)=sin(xphi)
    enddo

    nadd=0.002/dt
    y=0.
    call smo(x,NMAX,y,nadd)
    call smo(y,NMAX,x,nadd)
    call smo(x,NMAX,y,nadd)
    y(NMAX-3*NADD:NMAX)=0.
    fac=0.99999/maxval(abs(y))
    wave=fac*y*z
  end associate
end subroutine gen_cw_wave
