subroutine ft8apsetvar(lmycallstd,lhiscallstd,numthreads,knowledge)

  use packjt77
  use ft8_codec_context, only: get_ft8_codec_state
  use ft8_mod1, only : apsym,mycall,hiscall,apsymsp,lhound,apsymdxns1,apsymdxnsrrr,mybcall,hisbcall,apcqsym,hisgrid4,     &
                       apsymdxnsrr73,apsymdxns73,apsymmyns1,apsymmyns2,apsymmynsrr73,apsymmyns73,apsymdxstd,apsymdxnsr73, &
                       apsymdxns732,apsymmynsrrr,aptypebits,aptypebitsmy,aptypebitsdx
  character*77 c77
  character*37 msg,msgchk
  character*12 hiscallt,mycallprev,hiscallprev
  character*4 hisgrid4prev
  character*12 mycallsave
  logical(1) lhoundsave
  logical firstsave
  integer :: i1,i3,n3,nlenmyc,nlen
  logical lnohiscall,unpk77_successvar,first
  logical(1) lhoundprev
  logical(1), intent(in) :: lmycallstd,lhiscallstd
  type(unpack77_options) :: no_record_options
  type(pack77_options) :: no_tx_hash_options
  type(pack77_state), target, optional, intent(inout) :: knowledge
  type(pack77_state), pointer :: codec
  data mycallprev/'QQ2QQ'/
  data hiscallprev/'QQ1QQ'/
  data hisgrid4prev/'????'/
  data lhoundprev/.false./
  data first/.true./
  save hiscallprev,hisgrid4prev,mycallprev,lhoundprev,first

  go to 900
entry reset_ft8apsetvar()
  hiscallprev='QQ1QQ'
  hisgrid4prev='????'
  mycallprev='QQ2QQ'
  lhoundprev=.false.
  first=.true.
  return
900 continue
  codec => get_ft8_codec_state()
  if(present(knowledge)) codec => knowledge

  i1=0
  i3=-1
  n3=-1
  nlenmyc=0
! AP mask generation packs and unpacks synthetic messages only to derive symbol
! masks; it must not teach those calls to the shared hash or recent-call state.
  no_record_options=unpack77_options(record_hashes=.false., &
       record_recent_calls=.false.)
  no_tx_hash_options=pack77_options(record_tx_hashes=.false.)

  if(hiscall.ne.hiscallprev .or. hisgrid4.ne.hisgrid4prev .or. mycall.ne.mycallprev .or. &
       (lhound.neqv.lhoundprev) .or. first) then ! first for lhound triggered

    mycallsave=mycallprev; lhoundsave=lhoundprev; firstsave=first
    first=.false.; mycallprev=mycall; lhoundprev=lhound
    aptypebits=[-1,-1,1]; aptypebitsmy=[-1,-1,1]; aptypebitsdx=[-1,-1,1]
! The nonstandard MyCall templates are invalid until a rebuild has built them, so a
! rebuild that stops early does not leave the previous DX call's templates.
    apsymmyns2=0; apsymmyns2(1)=99; apsymmyns2(30)=99
    apsymmynsrr73=0; apsymmynsrr73(1)=99; apsymmynsrr73(30)=99
    apsymmyns73=0; apsymmyns73(1)=99; apsymmyns73(30)=99
    apsymmynsrrr=0; apsymmynsrrr(1)=99; apsymmynsrrr(30)=99
    apsymdxstd=0; apsymdxstd(1)=99; apsymdxstd(30)=99
! The nonstandard DX call templates are built below for a nonstandard DX call
! outside hound mode, and are invalid otherwise.
    apsymdxnsrr73=0; apsymdxnsrr73(1)=99; apsymdxnsrr73(30)=99
    apsymdxns73=0; apsymdxns73(1)=99; apsymdxns73(30)=99

! shall hash both callsigns for making AP masks with nonstandard callsign message
    if(.not.lhound) call fold_queued_calls_for_state(codec,numthreads)

    lnohiscall=.false.
    hiscallt=hiscall
    if(len_trim(hiscallt).lt.3) then
      hiscallt=mycall  ! use mycall for dummy hiscall - mycall won't be hashed
      lnohiscall=.true.
    endif

    if(hiscall.ne.hiscallprev .or. hisgrid4.ne.hisgrid4prev) then
      hiscallprev=hiscall
      hisgrid4prev=hisgrid4
! Encode a dummy CQ message: type 1, or type 2 for a /P call (type 4 for a
! nonstandard DX call)
      if(len_trim(hiscall).gt.2) then
        if(lhiscallstd .and. len_trim(hisgrid4).eq.4) then; msg='CQ '//trim(hiscall)//' '//trim(hisgrid4)
        else; msg='CQ '//trim(hiscall)
        endif

        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
        if(lhiscallstd .and. i3.ne.1 .and. i3.ne.2 .or. .not.lhiscallstd .and. i3.ne.4 .or. &
             (msg.ne.msgchk) .or. .not.unpk77_successvar) go to 1
        read(c77,'(77i1)',err=1) apcqsym(1:77)
        apcqsym=2*apcqsym-1
! The MyCall and DX call template is not built for a /P DX call when MyCall is
! nonstandard. The hound templates below use base calls and are built for it.
        if(i3.eq.2 .and. .not.lhound .and. .not.lmycallstd) then
          apsym=0; apsym(1)=99; apsym(30)=99 ! not built for this DX call
        endif
      endif

    endif

    if(.not.lhound .and. .not.lhiscallstd .and. len_trim(hiscall).gt.2) then
! nonstandard DXCall searching: a template whose message cannot be packed stays invalid
      msg='<W9XYZ> '//trim(hiscall)//' RR73'
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
      if(i3.eq.4 .and. unpk77_successvar) then
        read(c77,'(77i1)',iostat=ios) apsymdxnsrr73(1:77)
        if(ios.eq.0) then
          apsymdxnsrr73=2*apsymdxnsrr73-1
        else
          apsymdxnsrr73=0; apsymdxnsrr73(1)=99; apsymdxnsrr73(30)=99
        endif
      endif

      msg='<W9XYZ> '//trim(hiscall)//' 73'
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
      if(i3.eq.4 .and. unpk77_successvar) then
        read(c77,'(77i1)',iostat=ios) apsymdxns73(1:77)
        if(ios.eq.0) then
          apsymdxns73=2*apsymdxns73-1
        else
          apsymdxns73=0; apsymdxns73(1)=99; apsymdxns73(30)=99
        endif
      endif
    endif

    if(.not.lhound .and. .not.lmycallstd .and. lhiscallstd) then
! DX call template of types 35 and 36; it does not depend on MyCall
      msg=trim(hiscall)//' '//trim(hiscall)//' RRR'
      i3=0; n3=0
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
      if(i3.eq.1 .and. msg.eq.msgchk .and. unpk77_successvar) then
        read(c77,'(58i1)',iostat=ios) apsymdxstd(1:58)
        if(ios.eq.0) then
          apsymdxstd=2*apsymdxstd-1
        else
          apsymdxstd=0; apsymdxstd(1)=99; apsymdxstd(30)=99
        endif
      endif
    endif

    if(.not.lhound .and. .not.lmycallstd .and. len_trim(mycall).gt.2) then
      if(lhiscallstd) then
! The report and each type 4 message are built on their own: a message the packer
! or the configured unpacker rejects (the report for a /P DX call, a type 4 message
! for an 11-character MyCall ending in /A) leaves only its own template invalid.
        msg='<'//trim(mycall)//'> '//trim(hiscall)//' -15'
        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
        if(i3.eq.1 .and. msg.eq.msgchk .and. unpk77_successvar) then
          read(c77,'(58i1)',iostat=ios) apsymmyns2(1:58)
          if(ios.eq.0) then
            apsymmyns2=2*apsymmyns2-1
          else
            apsymmyns2=0; apsymmyns2(1)=99; apsymmyns2(30)=99
          endif
        endif

        nlenmyc=len_trim(mycall)
        msg=trim(mycall)//' <'//trim(hiscall)//'> RR73'
        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
        if(i3.eq.4 .and. msg.eq.msgchk .and. unpk77_successvar) then
          read(c77,'(77i1)',iostat=ios) apsymmynsrr73(1:77)
          if(ios.eq.0) then
            apsymmynsrr73=2*apsymmynsrr73-1
          else
            apsymmynsrr73=0; apsymmynsrr73(1)=99; apsymmynsrr73(30)=99
          endif
        endif

        msg=trim(mycall)//' <'//trim(hiscall)//'> 73'
        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
        if(i3.eq.4 .and. msg.eq.msgchk .and. unpk77_successvar) then
          read(c77,'(77i1)',iostat=ios) apsymmyns73(1:77)
          if(ios.eq.0) then
            apsymmyns73=2*apsymmyns73-1
          else
            apsymmyns73=0; apsymmyns73(1)=99; apsymmyns73(30)=99
          endif
        endif

        msg=trim(mycall)//' <'//trim(hiscall)//'> RRR'
        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
        if(i3.eq.4 .and. msg.eq.msgchk .and. unpk77_successvar) then
          read(c77,'(77i1)',iostat=ios) apsymmynsrrr(1:77)
          if(ios.eq.0) then
            apsymmynsrrr=2*apsymmynsrrr-1
          else
            apsymmynsrrr=0; apsymmynsrrr(1)=99; apsymmynsrrr(30)=99
          endif
        endif

      else if(lnohiscall) then

        msg='<'//trim(mycall)//'> ZZ1ZZZ -15'
        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
        if(i3.ne.1 .or. msgchk.ne.msg .or. .not.unpk77_successvar) go to 8
        read(c77,'(29i1)',err=8) apsymmyns1(1:29)
        apsymmyns1=2*apsymmyns1-1
      endif
    endif

    if(len_trim(mycall).lt.3) return

    if(.not.lhound .and. lmycallstd .and. (lhiscallstd .or. lnohiscall)) then
      msg=trim(mycall)//' '//trim(hiscallt)//' RRR'
      i3=0; n3=0
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
      if((i3.ne.1 .and. i3.ne.2) .or. (msg.ne.msgchk) .or. .not.unpk77_successvar) go to 9
      read(c77,'(58i1)',err=9) apsym(1:58)
      apsym=2*apsym-1; if(lnohiscall) apsym(30)=99
      if(i3.eq.2) aptypebits=[-1,1,-1]
      nlen=len_trim(mycall)
      if(nlen.gt.2) then
        if(mycall(nlen-1:nlen).eq.'/P') aptypebitsmy=[-1,1,-1]
      endif
      nlen=len_trim(hiscallt)
      if(nlen.gt.2) then
        if(hiscallt(nlen-1:nlen).eq.'/P') aptypebitsdx=[-1,1,-1]
      endif
    endif

    if(lhound) then
! standard messages from Fox, always base callsigns
      if(len_trim(hisbcall).gt.2 .and. len_trim(mybcall).gt.2) then
        msg=trim(mybcall)//' '//trim(hisbcall)//' -15'
        call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
        call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
        if(i3.ne.1 .or. (msg.ne.msgchk) .or. .not.unpk77_successvar) go to 9
        read(c77,'(58i1)',err=9) apsym(1:58)
        apsym=2*apsym-1
      else
        apsym(30)=99
      endif

! special messages
      msg=trim(mycall)//' RR73; '//trim(mycall)//' <'//trim(hiscallt)//'> -16'
      i3=0; n3=1
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
      i1=0; i1=index(msgchk,'<'); if(i1.lt.15) return
      if(i3.ne.0 .or. msg(1:i1).ne.msgchk(1:i1) .or. .not.unpk77_successvar) go to 10
      read(c77,'(66i1)',err=10) apsymsp(1:66)
      apsymsp=2*apsymsp-1!; if(lnohiscall) apsymsp(30)=99
    endif

    if(.not.lhound .and. lmycallstd .and. .not.lhiscallstd .and. len_trim(hiscall).gt.2) then
      msg=trim(mycall)//' <'//trim(hiscall)//'> -16' ! report, rreport
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
      if(i3.ne.1 .or. msg.ne.msgchk .or. .not.unpk77_successvar) go to 11
      read(c77,'(58i1)',err=11) apsymdxns1(1:58)
      apsymdxns1=2*apsymdxns1-1

      msg='<'//trim(mycall)//'> '//trim(hiscall)//' RRR'
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
      if(i3.ne.4 .or. msg.ne.msgchk .or. .not.unpk77_successvar) go to 12
      read(c77,'(77i1)',err=12) apsymdxnsrrr(1:77)
      apsymdxnsrrr=2*apsymdxnsrrr-1

      msg='<'//trim(mycall)//'> '//trim(hiscall)//' RR73'
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
      if(i3.ne.4 .or. msg.ne.msgchk .or. .not.unpk77_successvar) go to 13
      read(c77,'(77i1)',err=13) apsymdxnsr73(1:77)
      apsymdxnsr73=2*apsymdxnsr73-1

      msg='<'//trim(mycall)//'> '//trim(hiscall)//' 73'
      call pack77_for_state(codec,msg,i3,n3,c77,no_tx_hash_options)
      call unpack77_configured_for_state(codec,c77,1,msgchk,unpk77_successvar,no_record_options)
!read(c77(75:77),'(b3)') k3; print *,'i3 =',k3; print *,msgchk
      if(i3.ne.4 .or. msg.ne.msgchk .or. .not.unpk77_successvar) go to 14
      read(c77,'(77i1)',err=14) apsymdxns732(1:77)
      apsymdxns732=2*apsymdxns732-1
    endif

  endif

  go to 32

1 apcqsym=0; apcqsym(1)=99; apcqsym(30)=99
  mycallprev=mycallsave; lhoundprev=lhoundsave; first=firstsave
  apsym=0; apsym(1)=99; apsym(30)=99 ! not built: the CQ cannot be packed
  go to 32
8 apsymmyns1=0; apsymmyns1(1)=99; go to 32
9 apsym=0; apsym(1)=99; apsym(30)=99; go to 32
10 apsymsp=0; apsymsp(1)=99; apsymsp(30)=99; go to 32
11 apsymdxns1=0; apsymdxns1(1)=99; apsymdxns1(30)=99; go to 32
12 apsymdxnsrrr=0; apsymdxnsrrr(1)=99; apsymdxnsrrr(30)=99; go to 32
13 apsymdxnsr73=0; apsymdxnsr73(1)=99; apsymdxnsr73(30)=99; go to 32
14 apsymdxns732=0; apsymdxns732(1)=99; apsymdxns732(30)=99; go to 32

32 continue

  return
end subroutine ft8apsetvar
