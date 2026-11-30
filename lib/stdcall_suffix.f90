subroutine stdcall_suffix(callsign,std)

! Like stdcall, but a trailing /R or /P does not make a standard callsign
! nonstandard: such a call is still sent as a standard message (type 1 for
! /R, type 2 for /P), so the standard candidate messages keep the call
! unhashed, suffix included.

  character*12 callsign,c12
  logical std

  c12=callsign
  n=len_trim(c12)
  if(n.gt.3) then
     if(c12(n-1:n).eq.'/R' .or. c12(n-1:n).eq.'/P') c12(n-1:n)='  '
  endif
! stdcall does not look at a slash: any slash left here means a compound call.
  if(index(c12,'/').gt.0) then
     std=.false.
     return
  endif
  call stdcall(c12,std)

  return
end subroutine stdcall_suffix
