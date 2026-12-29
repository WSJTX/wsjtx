program test_ft8_rr73_hints
  use ft8_mod1, only: mycall
  use ft8var_codec_context, only: tonesdvar,ft8mf1var,ft8sd1var,ft8sdvar
  use ft8var_work_types, only: ft8_period_report_templates
  implicit none

  character(len=37), parameter :: previous='K4YJ ON2RX -09',rr73='K4YJ ON2RX RR73',report='K4YJ ON2RX -02'
  character(len=79), parameter :: legacy_tones= &
       '3140652032603506621604425317426327073140652465671707076021521650113413003140652'
  character(len=79), parameter :: ack_tones= &
       '3140652032603506621604425317455437103140652240707160573220051154055264123140652'
  character(len=79), parameter :: report_tones= &
       '3140652032603506621604425317465334443140652325476550305032617656171243153140652'
  type(ft8_period_report_templates) :: bank
  character(len=37) :: msgd,msg
  integer :: legacy(79),ack(79),expected(79),tones(79),i
  real :: s8(0:7,79)
  logical(kind=1) :: accepted

  legacy=decode_tones(legacy_tones)
  ack=decode_tones(ack_tones)
  mycall=''
  msgd=previous
  call tonesdvar(msgd,.false._1,bank)
  call check_matchers(legacy,rr73)
  call check_matchers(ack,rr73)

  expected=decode_tones(report_tones)
  call set_spectrum(expected)
  call check_matched_filter(report,expected)

  ! Equal RR73 scores still compete with the next distinct message.
  call set_spectrum(ack)
  do i=1,79
    s8(legacy(i),i)=s8(ack(i),i)
  enddo
  call check_matched_filter(rr73,ack)

  ! A different message with equal support must still fail the margin test.
  call set_spectrum(legacy)
  do i=1,79
    s8(expected(i),i)=s8(legacy(i),i)
  enddo
  accepted=.false.
  call ft8mf1var(s8,tones,msgd,msg,accepted,bank)
  if(accepted) error stop 'Ambiguous RR73 and report accepted'

  ! The single-message shortcut also revisits an RR73 from the prior period.
  msgd=rr73
  call set_spectrum(legacy)
  accepted=.false.
  call ft8sd1var(s8,tones,msgd,msg,accepted,.false._1)
  if(.not.accepted .or. msg.ne.rr73 .or. any(tones.ne.legacy)) error stop 'RR73 history lost its legacy tones'

  ! Reusing the bank for a CQ must discard every previous report template.
  msgd='CQ K4YJ EM78'
  call tonesdvar(msgd,.true._1,bank)
  if(any(bank%valid)) error stop 'CQ retained a previous report template'

contains

  function decode_tones(encoded) result(decoded)
    character(len=79), intent(in) :: encoded
    integer :: decoded(79)

    read(encoded,'(79i1)') decoded
  end function decode_tones

  subroutine set_spectrum(peak_tones)
    integer, intent(in) :: peak_tones(79)
    integer :: symbol

    s8=1.0
    do symbol=1,79
      s8(peak_tones(symbol),symbol)=10.0
    enddo
  end subroutine set_spectrum

  subroutine check_matched_filter(message,peak_tones)
    character(len=37), intent(in) :: message
    integer, intent(in) :: peak_tones(79)

    accepted=.false.
    call ft8mf1var(s8,tones,msgd,msg,accepted,bank)
    if(.not.accepted) error stop 'Matched filter rejected the expected payload'
    if(msg.ne.message .or. any(tones.ne.peak_tones)) error stop 'Matched filter selected the wrong payload or tones'
  end subroutine check_matched_filter

  subroutine check_matchers(peak_tones,message)
    integer, intent(in) :: peak_tones(79)
    character(len=37), intent(in) :: message

    call set_spectrum(peak_tones)
    call check_matched_filter(message,peak_tones)

    accepted=.false.
    call ft8sd1var(s8,tones,msgd,msg,accepted,.false._1)
    if(.not.accepted .or. msg.ne.message .or. any(tones.ne.peak_tones)) error stop 'First shortcut lost the RR73 waveform'

    accepted=.false.
    call ft8sdvar(s8,2.0,tones,msgd,msg,accepted,.false._1)
    if(.not.accepted .or. msg.ne.message .or. any(tones.ne.peak_tones)) error stop 'Retry shortcut lost the RR73 waveform'
  end subroutine check_matchers
end program test_ft8_rr73_hints
