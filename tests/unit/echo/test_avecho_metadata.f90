program test_avecho_metadata

  implicit none

  integer, parameter :: ntx=6*4096
  integer*2 id2(ntx+4096)
  integer*4 itone(6)
  integer idir,nauto,navg,ndf,ndop,ndop_total,nfrit,nqual
  integer nclearave,nsum
  real db_err,dfreq,f1,fspread_self,fspread_dx,snrdb,width,xlevel
  real blue(4096),red(4096)
  logical*1 disk_data,echo_call
  character*6 rxcall,txcall
  common/echocom/nclearave,nsum,blue,red
  common/echocom2/fspread_self,fspread_dx

  id2=0
  id2(16:ntx)=1
  itone=0
  ndop_total=0
  ndop=0
  nfrit=10000
  f1=1500.
  width=1.
  ndf=-999
  idir=1
  call save_echo_params(ndop_total,ndop,nfrit,f1,width,ndf,itone,id2,idir)

  ndf=0
  idir=-1
  call save_echo_params(ndop_total,ndop,nfrit,f1,width,ndf,itone,id2,idir)
  if(ndf.ne.-999) error stop 1

  nauto=0
  navg=1
  nqual=0
  nclearave=1
  nsum=0
  fspread_self=1.
  fspread_dx=1.
  disk_data=.true.
  echo_call=.false.
  txcall='      '
  rxcall='BADBAD'

  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(rxcall.ne.'      ') error stop 2

  nfrit=0
  navg=2
  fspread_self=12.
  fspread_dx=30.
  disk_data=.false.
  nclearave=1
  width=12.
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(width.ne.30. .or. nsum.ne.1) error stop 10
  nauto=1
  nclearave=1
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(width.ne.12. .or. nsum.ne.1) error stop 3
  nclearave=0
  ndop=-20000
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(nsum.ne.1) error stop 4
  ndop=125
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(nsum.ne.2) error stop 5

  ndop_total=2345
  idir=1
  call save_echo_params(ndop_total,ndop,nfrit,f1,width,ndf,itone,id2,idir)
  ndop_total=0
  ndop=-20000
  width=0.
  idir=-1
  call save_echo_params(ndop_total,ndop,nfrit,f1,width,ndf,itone,id2,idir)
  if(ndop_total.ne.2345 .or. ndop.ne.125 .or. width.ne.12.) error stop 8
  disk_data=.true.
  nauto=0
  nclearave=1
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(width.ne.12. .or. nsum.ne.1) error stop 9
  nclearave=0
  width=25.
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(width.ne.25.) error stop 6
  nauto=1
  width=25.
  call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
       width,disk_data,echo_call,txcall,rxcall)
  if(width.ne.12.) error stop 7

  nauto=0
  ndop=0
  call measure_message('AAAAAA',5000,20,1)
  if(rxcall.ne.'AAAAAA') error stop 11
  call measure_message('      ',0,0,1)
  call measure_message('BBBBBB',500,20,0)
  if(rxcall.ne.'BBBBBB') error stop 12
  ndop=-20000
  call measure_message('      ',0,0,1)
  ndop=0
  call measure_message('CCCCCC',50,20,0)
  if(rxcall.ne.'CCCCCC') error stop 13

  print*,'Echo metadata test passed'

contains

  subroutine measure_message(message,amplitude,spacing,clear)
    character(len=6), intent(in) :: message
    integer, intent(in) :: amplitude,spacing,clear
    integer i
    real hz

    nclearave=clear
    ndf=spacing
    idir=1
    call gen_echocall(message,itone)
    do i=1,ntx
       hz=f1+ndf*itone(1+(i-1)/4096)
       id2(i)=nint(amplitude*sin(2.*acos(-1.)*hz*(i-1)/12000.))
    enddo
    call save_echo_params(ndop_total,ndop,nfrit,f1,width,ndf,itone,id2,idir)
    call avecho(id2,ndop,nfrit,nauto,navg,nqual,f1,xlevel,snrdb,db_err,dfreq, &
         width,disk_data,echo_call,txcall,rxcall)
  end subroutine measure_message

end program test_avecho_metadata
