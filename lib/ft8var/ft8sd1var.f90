subroutine ft8sd1var(s8,itone,msgd,msg37,lft8sd,lcq,knowledge)

  use packjt77, only: pack77_state
  use ft8_codec_context, only: get_ft8_codec_state
  use ft8var_codec_context, only: genft8sdvar_for_state,ft8var_legacy_rr73_tones

  use ft8_mod1, only : mycall
  real, intent(in) :: s8(0:7,79)
  real s8_1(0:7,79)
  character msgd*37,msg37*37,msgsent37*37,c1*12,c2*12
  character(len=37) :: messages(5)
  integer :: template_tones(79,size(messages)),data_tones(58,size(messages)),ntemplates,legacy_slot,symbol
  integer itone(79),itonedem(58),idtone(58),ip1(1)
  integer*1 msgbits(77)
  logical(1), intent(in) :: lcq
  logical(1) lft8sd,lr73,lgrid,lmatched(58)
  logical :: valid(size(messages))
  type(pack77_state), target, optional, intent(inout) :: knowledge
  type(pack77_state), pointer :: codec

  codec => get_ft8_codec_state()
  if(present(knowledge)) codec => knowledge

  lmatched=.false.; lr73=.false.; lgrid=.false.
  itonedem=11

  if(.not.lcq) then
    c1='            '; c2='            '
    ispc1=index(msgd,' '); ispc2=index(msgd((ispc1+1):),' ')+ispc1; ispc3=index(msgd((ispc2+1):),' ')+ispc2
    if(len(msgd(1:ispc1-1)).le.12 .and. len(msgd(ispc1+1:ispc2-1)).le.12) then
      c1=msgd(1:ispc1-1); c2=msgd(ispc1+1:ispc2-1)
    else
      return
    endif
    if(len_trim(c1).lt.3 .or. len_trim(c2).lt.3 .or. c2.eq.trim(mycall)) return
    if(index(msgd,' RR73').gt.0 .or. index(msgd,' 73').gt.0) lr73=.true.
    if(.not.lr73 .and. (ispc3-ispc2).eq.5 .and. msgd(ispc2+1:ispc2+2).ne.'R+' &
       .and. msgd(ispc2+1:ispc2+2).ne.'R-') lgrid=.true.
  endif

  messages(1)=msgd
  ntemplates=1
  legacy_slot=0
  if(.not.lcq .and. .not.lgrid .and. .not.lr73) then
    messages(2)=trim(c1)//' '//trim(c2)//' RRR'
    messages(3)=trim(c1)//' '//trim(c2)//' RR73'
    messages(4)=trim(c1)//' '//trim(c2)//' 73'
    ntemplates=4
    legacy_slot=3
  elseif(lr73) then
    if(msgd(ispc2+1:).eq.'RR73') legacy_slot=1
  endif

  valid=.false.
  template_tones=0
  do i=1,ntemplates
    call genft8sdvar_for_state(codec,messages(i),i3,n3,msgsent37,msgbits,template_tones(:,i))
    if(i3.lt.0) cycle
    valid(i)=.true.
    if(i.eq.legacy_slot) then
      messages(ntemplates+1)=messages(i)
      call ft8var_legacy_rr73_tones(msgbits,template_tones(:,ntemplates+1))
      valid(ntemplates+1)=.true.
    endif
  enddo
  data_tones(1:29,:)=template_tones(8:36,:)
  data_tones(30:58,:)=template_tones(44:72,:)

  s8_1=s8
  do i=1,58
    if(i.le.29) then; ip1=maxloc(s8_1(:,i+7))-1; itonedem(i)=ip1(1); s8_1(ip1(1),i+7)=0.0
    else; ip1=maxloc(s8_1(:,i+14))-1; itonedem(i)=ip1(1); s8_1(ip1(1),i+14)=0.0; endif
  enddo

  imax=0
  nmatch_best=0
  nparity_best=0
  do i=1,size(messages)
    if(.not.valid(i)) cycle
    nmatch1=0
    ncrcpaty1=0
    do k=1,58
      if(data_tones(k,i).ne.itonedem(k)) cycle
      nmatch1=nmatch1+1
      if(k.gt.25) ncrcpaty1=ncrcpaty1+1
    enddo
    if(nmatch1.le.nmatch_best) cycle
    imax=i
    nmatch_best=nmatch1
    nparity_best=ncrcpaty1
  enddo
  if(imax.eq.0) return
  if(nmatch_best.gt.29 .and. nparity_best.gt.10) then
    lft8sd=.true.
    msg37=messages(imax)
    itone=template_tones(:,imax)
    return
  endif

  if(nmatch_best.ge.22) then
    idtone=data_tones(:,imax)
    lmatched=idtone.eq.itonedem
    nmatch2=nmatch_best
    ncrcpaty2=nparity_best
    do k=1,58
      if(lmatched(k)) cycle
      symbol=k+7
      if(k.gt.29) symbol=k+14
      ip1=maxloc(s8_1(:,symbol))-1
      if(idtone(k).ne.ip1(1)) cycle
      nmatch2=nmatch2+1
      if(k.gt.25) ncrcpaty2=ncrcpaty2+1
    enddo
    if(nmatch2.gt.41 .and. ncrcpaty2.gt.19) then
      lft8sd=.true.
      msg37=messages(imax)
      itone=template_tones(:,imax)
    endif
  endif

  return
end subroutine ft8sd1var
