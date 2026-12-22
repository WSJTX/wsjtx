program test_q65_set_list_suffix
! The full-AP candidate list must contain the exact codewords of the messages
! a station sends.  A standard callsign with a /R or /P suffix is still a
! standard callsign (type 1 for /R, type 2 for /P), so the list must hold the
! suffixed messages, not nonstandard <hashed> forms.  Any other suffix (/M)
! makes the call nonstandard.  The contest-mode list (q65_set_list2) adds the
! current call only when a grid is given, the call is standard and it fits the
! six-character field the list uses, and skips messages that only encode as
! free text.

  use types, only: q3list
  use q65_callers, only: Q65_MAX_CALLERS,Q65_MAX_CODEWORDS
  implicit none
  external :: genq65,q65_set_list,q65_set_list2,stdcall_suffix
  integer, parameter :: MAX_NCW=411
  integer :: codewords(63,MAX_NCW)
  integer :: ncw,nfail
  logical :: std

  nfail=0
  call check_stdcall('DL3WDG',.true.)
  call check_stdcall('DL3WDG/R',.true.)
  call check_stdcall('DL3WDG/P',.true.)
  call check_stdcall('W3SZ/R',.true.)
  call check_stdcall('K1ABC/P',.true.)
  call check_stdcall('PJ4/K1ABC',.false.)
  call check_stdcall('K1ABC/QRP',.false.)
  call check_stdcall('K1AB/M',.false.)
  call check_stdcall('W1AW/M',.false.)
  call check_stdcall('K1A/MM',.false.)
  call check_stdcall('K1AB/A',.false.)
  call check_stdcall('/R',.false.)

  call check_list('DL3WDG')
  call check_list('DL3WDG/R')
  call check_list('DL3WDG/P')
  call check_list('K1ABC/R')
  call check_list_compound('K1AB/M')
  call check_list_nonstandard_mycall('W1AW/M','K1ABC/P')
  call check_list_nonstandard_mycall('W1AW/M','K1ABC/R')
  call check_no_constant_rows('K1ABC/P','K1AB/M')
  call check_no_constant_rows('K1ABC/P','W1AW/M')
  call check_no_constant_rows('K1ABC/R','W1AW/M')
  call check_list_size('K1ABC','      ',205)
  call check_list_size('K1ABC/P','      ',409)
  call check_list_size('K1ABC','JN6',204)
  call check_not_in_list('K1ABC','JN6','CQ K1ABC JN6')
  call check_not_in_list('K1ABC','JN6','K1JT K1ABC JN6')

! Contest-mode list: with a grid given, the current call is added only when it
! is standard and has at most six characters.
  call check_list2_current('K1AB/P',11)
  call check_list2_current('K1AB/R',11)
  call check_list2_current('K1AB/M',1)
  call check_list2_current('KA1AB/P',1)
  call check_list2_current('K1ABC/P',1)
  call check_list2_current('K1ABC',11)

! Stored caller K1ABC without a grid (an edited tsil.3q or an API client can
! supply one; decoding cannot).  `K1JT K1ABC R` only encodes as free text, so
! its two rows are not listed: 1 zero row plus 4 messages with two flag values.
  call check_list2_caller('K1JT','K1ABC','    ',9, &
       ['K1JT K1ABC      ','K1JT K1ABC RRR  ','K1JT K1ABC RR73 ','K1JT K1ABC 73   '], &
       ['K1JT K1ABC R    '])
! Compound MyCall: `PJ4/K1JT K1ABC <message>` has no standard-call form (type 4
! needs the other call in <> brackets), so every message only encodes as free
! text and nothing is listed but the zero row.
  call check_list2_caller('PJ4/K1JT','K1ABC','FN42',1, &
       [character(len=1)::], &
       ['PJ4/K1JT K1ABC FN42  ','PJ4/K1JT K1ABC R FN42','PJ4/K1JT K1ABC RRR   '])

  if(nfail.ne.0) then
     print *, 'Q65 set_list suffix tests FAILED:',nfail
     error stop 1
  endif
  print *, 'Q65 set_list suffix tests passed'

contains

  subroutine check_list2_current(call0,expected_ncw)
    character(len=*), intent(in) :: call0
    integer, intent(in) :: expected_ncw
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    type(q3list) :: callers(Q65_MAX_CALLERS)
    integer, allocatable :: cw(:,:)
    integer :: ncw2
    allocate(cw(63,Q65_MAX_CODEWORDS))
    mycall='K1JT'
    hiscall=call0
    hisgrid='FN42'
    call q65_set_list2(mycall,hiscall,hisgrid,callers,0,cw,ncw2)
    if(ncw2.ne.expected_ncw) then
       print *, 'q65_set_list2 with current call ',trim(call0),': ncw =',ncw2,' expected ',expected_ncw
       nfail=nfail+1
    endif
  end subroutine check_list2_current

  subroutine check_list2_caller(mycall0,caller,grid,expected_ncw,present,absent)
    character(len=*), intent(in) :: mycall0,caller,grid
    integer, intent(in) :: expected_ncw
    character(len=*), intent(in) :: present(:),absent(:)
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    type(q3list) :: callers(Q65_MAX_CALLERS)
    integer, allocatable :: cw(:,:)
    integer :: ncw2,i
    allocate(cw(63,Q65_MAX_CODEWORDS))
    mycall=mycall0
    hiscall='W1AW'
    hisgrid='      '
    callers(1)%call=caller
    callers(1)%grid=grid
    call q65_set_list2(mycall,hiscall,hisgrid,callers,1,cw,ncw2)
    if(ncw2.ne.expected_ncw) then
       print *, 'q65_set_list2 ',trim(mycall0),' with caller ',trim(caller),': ncw =',ncw2,' expected ',expected_ncw
       nfail=nfail+1
    endif
    do i=1,size(present)
       if(.not.row_in(cw,ncw2,present(i))) then
          print *, 'q65_set_list2: not listed: ',trim(present(i))
          nfail=nfail+1
       endif
    enddo
    do i=1,size(absent)
       if(row_in(cw,ncw2,absent(i))) then
          print *, 'q65_set_list2: listed although it falls back to free text: ',trim(absent(i))
          nfail=nfail+1
       endif
    enddo
  end subroutine check_list2_caller

  logical function row_in(cw,n,msg)
    integer, intent(in) :: cw(:,:),n
    character(len=*), intent(in) :: msg
    character(len=37) :: m,msgsent
    integer :: itone(85),ref(63),isync(22),i0,j,k,i,i3,n3
    data isync/1,9,12,13,15,22,23,26,27,33,35,38,46,50,55,60,62,66,69,74,76,85/
    row_in=.false.
    m=msg
    call genq65(m,0,msgsent,itone,i3,n3,0)
    i0=1
    j=0
    do k=1,85
       if(k.eq.isync(i0)) then
          i0=min(i0+1,22)
          cycle
       endif
       j=j+1
       ref(j)=itone(k)-1
    enddo
    do i=2,n
       if(all(cw(1:63,i).eq.ref)) then
          row_in=.true.
          return
       endif
    enddo
  end function row_in

  subroutine check_stdcall(call0,expected)
    character(len=*), intent(in) :: call0
    logical, intent(in) :: expected
    character(len=12) :: c12
    c12=call0
    call stdcall_suffix(c12,std)
    if(std.neqv.expected) then
       print *, 'stdcall_suffix(',trim(call0),') =',std,' expected ',expected
       nfail=nfail+1
    endif
  end subroutine check_stdcall

  subroutine check_list(dxcall)
    character(len=*), intent(in) :: dxcall
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: msg(8),extra
    logical :: has_sfx
    integer :: k,n
    mycall='K1JT'
    hiscall=dxcall
    hisgrid='JN68'
    call q65_set_list(mycall,hiscall,hisgrid,codewords,ncw)
    msg(1)='K1JT '//trim(dxcall)
    msg(2)='K1JT '//trim(dxcall)//' RRR'
    msg(3)='K1JT '//trim(dxcall)//' RR73'
    msg(4)='K1JT '//trim(dxcall)//' 73'
    msg(5)='CQ '//trim(dxcall)//' JN68'
    msg(6)='K1JT '//trim(dxcall)//' JN68'
    msg(7)='K1JT '//trim(dxcall)//' -10'
    msg(8)='K1JT '//trim(dxcall)//' R-10'
    do k=1,8
       call expect_in_list(msg(k))
    enddo
! A suffixed call also gets the no-grid CQ the old nonstandard path built;
! a plain call keeps the original 206 candidates.
    n=len_trim(dxcall)
    has_sfx=n.gt.3 .and. (dxcall(n-1:n).eq.'/R' .or. dxcall(n-1:n).eq.'/P')
    if(has_sfx) then
       extra='CQ '//trim(dxcall)
       call expect_in_list(extra)
       extra='<K1JT> '//trim(dxcall)
       call expect_in_list(extra)
       extra='<K1JT> '//trim(dxcall)//' RRR'
       call expect_in_list(extra)
       extra='<K1JT> '//trim(dxcall)//' RR73'
       call expect_in_list(extra)
       extra='<K1JT> '//trim(dxcall)//' 73'
       call expect_in_list(extra)
       extra='K1JT <'//trim(dxcall)//'> -10'
       call expect_in_list(extra)
       extra='K1JT <'//trim(dxcall)//'> R-10'
       call expect_in_list(extra)
       extra='K1JT <'//trim(dxcall)//'> -50'
       call expect_in_list(extra)
       extra='K1JT <'//trim(dxcall)//'> R+49'
       call expect_in_list(extra)
       if(ncw.ne.411) then
          print *, 'ncw =',ncw,' expected 411 for ',trim(dxcall)
          nfail=nfail+1
       endif
    else if(ncw.ne.206) then
       print *, 'ncw =',ncw,' expected 206 for ',trim(dxcall)
       nfail=nfail+1
    endif
  end subroutine check_list

  subroutine check_list_compound(dxcall)
! A call with another suffix is nonstandard: the list holds the compound
! forms and none of the 207-411 extras.
    character(len=*), intent(in) :: dxcall
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: extra
    mycall='K1JT'
    hiscall=dxcall
    hisgrid='JN68'
    call q65_set_list(mycall,hiscall,hisgrid,codewords,ncw)
    extra='<K1JT> '//trim(dxcall)
    call expect_in_list(extra)
    extra='<K1JT> '//trim(dxcall)//' RRR'
    call expect_in_list(extra)
    extra='CQ '//trim(dxcall)
    call expect_in_list(extra)
    extra='K1JT <'//trim(dxcall)//'> -10'
    call expect_in_list(extra)
    if(ncw.ne.205) then
       print *, 'ncw =',ncw,' expected 205 for ',trim(dxcall)
       nfail=nfail+1
    endif
  end subroutine check_list_compound

! With a nonstandard MyCall and a standard /P or /R DX call, the type 4 messages
! <MyCall> DxCall RRR, RR73 and 73 stay in the list; a type 4 message cannot
! carry a report.
  subroutine check_list_nonstandard_mycall(my,dxcall)
    character(len=*), intent(in) :: my,dxcall
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: extra
    mycall=my
    hiscall=dxcall
    hisgrid='JN68'
    call q65_set_list(mycall,hiscall,hisgrid,codewords,ncw)
    extra='<'//trim(my)//'> '//trim(dxcall)//' RRR'
    call expect_in_list(extra)
    extra='<'//trim(my)//'> '//trim(dxcall)//' RR73'
    call expect_in_list(extra)
    extra='<'//trim(my)//'> '//trim(dxcall)//' 73'
    call expect_in_list(extra)
    extra='CQ '//trim(dxcall)
    call expect_in_list(extra)
  end subroutine check_list_nonstandard_mycall

! A candidate that cannot be encoded must not be in the list: an unencodable
! message gives a constant tone sequence, which a nearby carrier would match.
  subroutine check_no_constant_rows(my,dxcall)
    character(len=*), intent(in) :: my,dxcall
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    integer :: i,nconst
    mycall=my
    hiscall=dxcall
    hisgrid='JN68'
    call q65_set_list(mycall,hiscall,hisgrid,codewords,ncw)
    nconst=0
    do i=1,ncw
       if(all(codewords(:,i).eq.codewords(1,i))) nconst=nconst+1
    enddo
    if(nconst.ne.0 .or. ncw.lt.1) then
       print *, 'list for ',trim(my),' / ',trim(dxcall),': ncw =',ncw,' constant rows =',nconst
       nfail=nfail+1
    endif
  end subroutine check_no_constant_rows

! A message that is already in the list is not listed again (with no grid the
! messages for candidates 5 and 6 repeat 207 and 1, and a twin row ties the
! sync score), and a message that falls back to free text is not listed (with
! an incomplete grid the CQ and the grid message do).
  subroutine check_list_size(dxcall,grid,expected_ncw)
    character(len=*), intent(in) :: dxcall,grid
    integer, intent(in) :: expected_ncw
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    integer :: i,j,ndup
    mycall='K1JT'
    hiscall=dxcall
    hisgrid=grid
    call q65_set_list(mycall,hiscall,hisgrid,codewords,ncw)
    ndup=0
    do i=2,ncw
       do j=1,i-1
          if(all(codewords(:,i).eq.codewords(:,j))) then
             ndup=ndup+1
             exit
          endif
       enddo
    enddo
    if(ndup.ne.0 .or. ncw.ne.expected_ncw) then
       print *, 'list for ',trim(dxcall),' grid "',trim(grid),'": ncw =',ncw,' expected ', &
            expected_ncw,' repeated rows =',ndup
       nfail=nfail+1
    endif
  end subroutine check_list_size

  subroutine check_not_in_list(dxcall,grid,msg)
    character(len=*), intent(in) :: dxcall,grid,msg
    character(len=12) :: mycall,hiscall
    character(len=6) :: hisgrid
    character(len=37) :: m,msgsent
    integer :: itone(85),ref(63),isync(22),i0,j,k,i,i3,n3
    data isync/1,9,12,13,15,22,23,26,27,33,35,38,46,50,55,60,62,66,69,74,76,85/
    mycall='K1JT'
    hiscall=dxcall
    hisgrid=grid
    call q65_set_list(mycall,hiscall,hisgrid,codewords,ncw)
    m=msg
    call genq65(m,0,msgsent,itone,i3,n3,0)
    i0=1
    j=0
    do k=1,85
       if(k.eq.isync(i0)) then
          i0=min(i0+1,22)
          cycle
       endif
       j=j+1
       ref(j)=itone(k)-1
    enddo
    do i=1,ncw
       if(all(codewords(:,i).eq.ref)) then
          print *, 'listed although it falls back to free text: ',trim(msg)
          nfail=nfail+1
          return
       endif
    enddo
  end subroutine check_not_in_list

  subroutine expect_in_list(msg)
    character(len=37), intent(in) :: msg
    character(len=37) :: msgsent
    integer :: itone(85),ref(63),isync(22),i0,j,k,i,i3,n3
    data isync/1,9,12,13,15,22,23,26,27,33,35,38,46,50,55,60,62,66,69,74,76,85/
    call genq65(msg,0,msgsent,itone,i3,n3,0)
    if(i3.lt.0) then
       print *, 'cannot be encoded: ',trim(msg)
       nfail=nfail+1
       return
    endif
    i0=1
    j=0
    do k=1,85
       if(k.eq.isync(i0)) then
          i0=min(i0+1,22)
          cycle
       endif
       j=j+1
       ref(j)=itone(k)-1
    enddo
    do i=1,ncw
       if(all(codewords(:,i).eq.ref)) return
    enddo
    print *, 'not in list: ',trim(msg)
    nfail=nfail+1
  end subroutine expect_in_list

end program test_q65_set_list_suffix
