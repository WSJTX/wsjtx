module superfox_unsupported_fixture
  use iso_c_binding, only: c_ptr,c_f_pointer,c_int
  use decoder_engine_types, only: superfox_observation
  implicit none
contains
  subroutine observe(context,record)
    type(c_ptr), intent(in) :: context
    type(superfox_observation), intent(in) :: record
    integer(c_int), pointer :: n
    call c_f_pointer(context,n)
    n=n+1
    write(*,*) 'unexpected child kind for unsupported frame:',record%kind
  end subroutine observe
end module superfox_unsupported_fixture

program test_superfox_unpack_unsupported

  use iso_c_binding, only: c_loc,c_int
  use superfox_unsupported_fixture, only: observe
  use packjt77, only: pack77_state
  use sfox_unpack_module, only: sfox_unpack_for_state
  implicit none

  integer*1 xin(0:49), xbase(0:49), xdec(0:49)
  logical*1 more_cqs, send_msg
  character*120 line
  character*26 free_text
  character*10 ckey
  character*13 foxcall
  character(len=13), parameter :: previous_call='K9AN'
  character*329 msgbits
  integer, parameter :: unsupported_types(5) = (/ 1, 4, 5, 6, 7 /)
  integer idx, i3, otp_mode, notp, pack_error, failures
  integer(c_int), target :: count=0
  type(pack77_state) :: knowledge

  line='K1JT W1AW'
  free_text=' '
  ckey='0000123456'
  more_cqs=.true.
  send_msg=.false.
  failures=0

  call sfox_pack(line,ckey,more_cqs,send_msg,free_text,xin,pack_error)
  if(pack_error.ne.0) error stop 'sfox_pack failed'

  xbase=xin(49:0:-1)

  do idx=1,size(unsupported_types)
     i3=unsupported_types(idx)
     xdec=xbase
     write(msgbits,'(47b7.7)') xdec(0:46)
     write(msgbits(327:329),'(b3.3)') i3
     read(msgbits,'(47b7)') xdec(0:46)

     do otp_mode=0,1
        count=0
        notp=otp_mode
        foxcall=previous_call
        call sfox_unpack(123456,xdec,0,1500.0,0.0,foxcall,notp)
        if(foxcall.ne.previous_call) then
           write(*,'(a,i0,a,i0,a,a)') 'FAIL: i3=',i3,' otp_mode=',otp_mode,' legacy changed foxcall=',trim(foxcall)
           failures=failures+1
        endif

        notp=otp_mode
        foxcall=previous_call
        call sfox_unpack_for_state(knowledge,observe,c_loc(count),123456,xdec,0,1500.0,0.0,foxcall,notp)
        if(count.ne.0) then
           write(*,'(a,i0,a,i0,a,i0)') 'FAIL: i3=',i3,' otp_mode=',otp_mode,' emitted children=',count
           failures=failures+1
        endif
        if(foxcall.ne.previous_call) then
           write(*,'(a,i0,a,i0,a,a)') 'FAIL: i3=',i3,' otp_mode=',otp_mode,' changed foxcall=',trim(foxcall)
           failures=failures+1
        endif
     enddo
  enddo

  if(failures.ne.0) error stop 'unsupported frame emitted observations or state'
  write(*,*) 'unsupported i3 values ignored'
end program test_superfox_unpack_unsupported
