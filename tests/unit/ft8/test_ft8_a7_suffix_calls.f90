program test_ft8_a7_suffix_calls
! The FT8 a8 candidate list must hold the messages a station actually sends.
! A standard call with a /R or /P suffix is still standard (type 1 for /R,
! type 2 for /P), so getmsg must not turn it into a <hashed> nonstandard form;
! any other suffix (/M) makes the call nonstandard.

  use ft8_a7, only: getmsg
  implicit none
  integer :: nfail

  nfail=0
  call check_calls('DL3WDG')
  call check_calls('DL3WDG/R')
  call check_calls('DL3WDG/P')
  call check_calls('K1ABC/R')
  call check_calls('W3SZ/R')
  call check_compound('K1AB/M')
  call check_compound('W1AW/M')
  call check_compound('K1A/MM')
  call check_compound('K1AB/A')
  call check_compound_mycall()
  call check_nonstandard_mycall_keeps_type4('W1AW/M','K1ABC/P')
  call check_nonstandard_mycall_keeps_type4('W1AW/M','K1ABC/R')
  call check_a8d_carrier('K1ABC/P','K1AB/M')
  call check_a8d_type4('W1AW/M','K1ABC/P','<W1AW/M> K1ABC/P RR73')
  call check_a8d_freetext()

  if(nfail.ne.0) then
     print *, 'FT8 a7 suffix call tests FAILED:',nfail
     error stop 1
  endif
  print *, 'FT8 a7 suffix call tests passed'

contains

  subroutine check_calls(dx)
    character(len=*), intent(in) :: dx
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: msg
    integer :: n
    logical :: sfx
    mycall='K1JT'
    hiscall=dx
    hisgrid='JN68'
    call getmsg(1,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT '//trim(dx))
    call getmsg(2,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT '//trim(dx)//' RRR')
    call getmsg(3,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT '//trim(dx)//' RR73')
    call getmsg(4,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT '//trim(dx)//' 73')
    call getmsg(5,mycall,hiscall,hisgrid,msg)
    call expect(msg,'CQ '//trim(dx)//' JN68')
    call getmsg(6,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT '//trim(dx)//' JN68')
    call getmsg(47,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT '//trim(dx)//' -30')
! Candidates 207-211: old-path forms for suffixed calls only
    n=len_trim(dx)
    sfx=dx(n-1:n).eq.'/R' .or. dx(n-1:n).eq.'/P'
    call getmsg(207,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'CQ '//trim(dx))
    else
       call expect(msg,'')
    endif
    call getmsg(208,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'<K1JT> '//trim(dx))
    else
       call expect(msg,'')
    endif
    call getmsg(209,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'<K1JT> '//trim(dx)//' RRR')
    else
       call expect(msg,'')
    endif
    call getmsg(210,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'<K1JT> '//trim(dx)//' RR73')
    else
       call expect(msg,'')
    endif
    call getmsg(211,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'<K1JT> '//trim(dx)//' 73')
    else
       call expect(msg,'')
    endif
! Candidates 212-411: MyCall <HisCall> report / R-report, same sequence as 7-206
    call getmsg(212,mycall,hiscall,hisgrid,msg)
    call expect(msg,'')                              !-50 is beyond the +/-30 limit
    call getmsg(252,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'K1JT <'//trim(dx)//'> -30')
    else
       call expect(msg,'')
    endif
    call getmsg(253,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'K1JT <'//trim(dx)//'> R-30')
    else
       call expect(msg,'')
    endif
    call getmsg(282,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'K1JT <'//trim(dx)//'> -15')
    else
       call expect(msg,'')
    endif
    call getmsg(283,mycall,hiscall,hisgrid,msg)
    if(sfx) then
       call expect(msg,'K1JT <'//trim(dx)//'> R-15')
    else
       call expect(msg,'')
    endif
  end subroutine check_calls

  subroutine check_compound(dx)
! A suffix other than /R or /P makes the call nonstandard, so getmsg builds the
! nonstandard-call forms (hashed call, CQ without grid) and nothing at 207.
    character(len=*), intent(in) :: dx
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: msg
    mycall='K1JT'
    hiscall=dx
    hisgrid='JN68'
    call getmsg(1,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<K1JT> '//trim(dx))
    call getmsg(2,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<K1JT> '//trim(dx)//' RRR')
    call getmsg(5,mycall,hiscall,hisgrid,msg)
    call expect(msg,'CQ '//trim(dx))
    call getmsg(47,mycall,hiscall,hisgrid,msg)
    call expect(msg,'K1JT <'//trim(dx)//'> -30')
    call getmsg(207,mycall,hiscall,hisgrid,msg)
    call expect(msg,'')
  end subroutine check_compound

  subroutine check_compound_mycall()
! The same rule applies to MyCall: a /M MyCall is nonstandard.
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: msg
    mycall='W1AW/M'
    hiscall='K1ABC'
    hisgrid='JN68'
    call getmsg(1,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<W1AW/M> K1ABC')
    call getmsg(47,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<W1AW/M> K1ABC -30')
    call getmsg(207,mycall,hiscall,hisgrid,msg)
    call expect(msg,'')
  end subroutine check_compound_mycall

! With a nonstandard MyCall and a standard /P or /R DX call the type 4 messages
! <MyCall> DxCall RRR, RR73 and 73 are candidates 209-211; a type 4 message
! cannot carry a report, and candidate 208 would repeat candidate 1.
  subroutine check_nonstandard_mycall_keeps_type4(my,dx)
    character(len=*), intent(in) :: my,dx
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: msg
    mycall=my
    hiscall=dx
    hisgrid='JN68'
    call getmsg(208,mycall,hiscall,hisgrid,msg)
    call expect(msg,'')
    call getmsg(209,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<'//trim(my)//'> '//trim(dx)//' RRR')
    call getmsg(210,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<'//trim(my)//'> '//trim(dx)//' RR73')
    call getmsg(211,mycall,hiscall,hisgrid,msg)
    call expect(msg,'<'//trim(my)//'> '//trim(dx)//' 73')
    call getmsg(212,mycall,hiscall,hisgrid,msg)
    call expect(msg,'')
  end subroutine check_nonstandard_mycall_keeps_type4

! A candidate that cannot be encoded (here K1ABC/P <K1AB/M> -30) must not be
! scored: a steady carrier must not produce a decode.
  subroutine check_a8d_carrier(my,dx)
    use ft8_decode, only: ft8_a8d
    character(len=*), intent(in) :: my,dx
    integer, parameter :: NMAX=15*12000
    real, allocatable :: dd(:)
    character(len=12) :: mycall,dxcall
    character(len=6) :: dxgrid
    character(len=37) :: msgbest
    real :: f1,xdt,fbest,xsnr,plog,twopi
    integer :: i,npatience,nthreads
    common/patience/npatience,nthreads
    npatience=1
    nthreads=1
    twopi=8.0*atan(1.0)
    allocate(dd(NMAX))
    do i=1,NMAX
       dd(i)=sin(twopi*1500.0*i/12000.0)
    enddo
    mycall=my
    dxcall=dx
    dxgrid='JN68'
    f1=1500.0
    xdt=0.0
    msgbest=''
    call ft8_a8d(dd,mycall,dxcall,dxgrid,f1,xdt,fbest,xsnr,plog,msgbest,0)
    if(len_trim(msgbest).ne.0) then
       print *, 'a8d decoded a steady carrier as "',trim(msgbest),'"'
       nfail=nfail+1
    endif
  end subroutine check_a8d_carrier

! ft8_a8d must score the type 4 candidates for a nonstandard MyCall and a
! standard /P DX call: a noise-free <W1AW/M> K1ABC/P RR73 is decoded as sent.
  subroutine check_a8d_type4(my,dx,txmsg)
    use ft8_decode, only: ft8_a8d
    use ft8_codec_context, only: get_ft8_codec_state, genft8_for_state
    use packjt77, only: pack77_state
    character(len=*), intent(in) :: my,dx,txmsg
    integer, parameter :: NMAX=15*12000, NFRAME=1920*79
    real, allocatable :: dd(:)
    complex, allocatable :: cwave(:)
    character(len=12) :: mycall,dxcall
    character(len=6) :: dxgrid
    character(len=37) :: msgbest,msgsent,txm
    real :: f1,xdt,fbest,xsnr,plog,xjunk
    integer :: i,i3,n3,itone(79),npatience,nthreads
    integer*1 :: msgbits(77)
    common/patience/npatience,nthreads
    type(pack77_state), pointer :: codec
    npatience=1
    nthreads=1
    allocate(dd(NMAX),cwave(NFRAME))
    codec => get_ft8_codec_state()
    txm=txmsg
    call genft8_for_state(codec,txm,i3,n3,msgsent,msgbits,itone)
    call gen_ft8wave(itone,79,1920,2.0,12000.0,1500.0,cwave,xjunk,1,NFRAME)
    dd=0.0
    do i=1,NFRAME
       dd(6000+i)=real(cwave(i))
    enddo
    mycall=my
    dxcall=dx
    dxgrid='JN68'
    f1=1500.0
    xdt=0.0
    msgbest=''
    call ft8_a8d(dd,mycall,dxcall,dxgrid,f1,xdt,fbest,xsnr,plog,msgbest,0)
    if(trim(msgbest).ne.trim(txmsg)) then
       print *, 'a8d did not decode "',trim(txmsg),'": got "',trim(msgbest),'"'
       nfail=nfail+1
    endif
  end subroutine check_a8d_type4

! With an incomplete grid, candidate 6 (K1JT K1ABC JN6) encodes as the free text
! K1JT K1ABC JN: it must not be scored and reported as the grid message.
  subroutine check_a8d_freetext()
    use ft8_decode, only: ft8_a8d
    use ft8_codec_context, only: get_ft8_codec_state, genft8_for_state
    use packjt77, only: pack77_state
    integer, parameter :: NMAX=15*12000, NFRAME=1920*79
    real, allocatable :: dd(:)
    complex, allocatable :: cwave(:)
    character(len=12) :: mycall,dxcall
    character(len=6) :: dxgrid
    character(len=37) :: msgbest,msgsent,txm
    real :: f1,xdt,fbest,xsnr,plog,xjunk
    integer :: i,i3,n3,itone(79),npatience,nthreads
    integer*1 :: msgbits(77)
    common/patience/npatience,nthreads
    type(pack77_state), pointer :: codec
    npatience=1
    nthreads=1
    allocate(dd(NMAX),cwave(NFRAME))
    codec => get_ft8_codec_state()
    txm='K1JT K1ABC JN'
    call genft8_for_state(codec,txm,i3,n3,msgsent,msgbits,itone)
    call gen_ft8wave(itone,79,1920,2.0,12000.0,1500.0,cwave,xjunk,1,NFRAME)
    dd=0.0
    do i=1,NFRAME
       dd(6000+i)=real(cwave(i))
    enddo
    mycall='K1JT'
    dxcall='K1ABC'
    dxgrid='JN6'
    f1=1500.0
    xdt=0.0
    msgbest=''
    call ft8_a8d(dd,mycall,dxcall,dxgrid,f1,xdt,fbest,xsnr,plog,msgbest,0)
    if(len_trim(msgbest).ne.0) then
       print *, 'a8d reported free text as "',trim(msgbest),'"'
       nfail=nfail+1
    endif
  end subroutine check_a8d_freetext

  subroutine expect(got,want)
    character(len=*), intent(in) :: got,want
    if(trim(got).ne.trim(want)) then
       print *, 'got "',trim(got),'" expected "',trim(want),'"'
       nfail=nfail+1
    endif
  end subroutine expect

end program test_ft8_a7_suffix_calls
