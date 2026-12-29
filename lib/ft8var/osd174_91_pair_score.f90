real function osd_short_deep_pair_distance(absrx,outer_tail,first,second,iouter,jouter,in1,in2,i2,tail_errors) result(dd)
  implicit none
  integer,parameter :: K=91,N=174,prefix_end=K+19
  real,intent(in) :: absrx(N)
  integer*1,intent(in) :: outer_tail(prefix_end+1:N),first(prefix_end+1:N),second(prefix_end+1:N)
  integer,intent(in) :: iouter,jouter,in1,in2,i2
  integer,intent(out) :: tail_errors
  integer*1 :: tail_diff(prefix_end+1:N)
  integer :: i

  ! Merge the two ordered pairs before folding the remaining parity columns.
  if(iouter.lt.in2) then
     if(jouter.lt.in2) then
        dd=absrx(iouter)+absrx(jouter)+absrx(in2)+absrx(in1)
     elseif(jouter.lt.in1) then
        dd=absrx(iouter)+absrx(in2)+absrx(jouter)+absrx(in1)
     else
        dd=absrx(iouter)+absrx(in2)+absrx(in1)+absrx(jouter)
     endif
  elseif(in1.lt.iouter) then
     dd=absrx(in2)+absrx(in1)+absrx(iouter)+absrx(jouter)
  elseif(jouter.lt.in1) then
     dd=absrx(in2)+absrx(iouter)+absrx(jouter)+absrx(in1)
  else
     dd=absrx(in2)+absrx(iouter)+absrx(in1)+absrx(jouter)
  endif
  if(i2.gt.0) dd=dd+absrx(K+i2)
  tail_diff=ieor(outer_tail,ieor(first,second))
  do i=prefix_end+1,N
     dd=dd+tail_diff(i)*absrx(i)
  enddo
  tail_errors=sum(int(tail_diff))
end function osd_short_deep_pair_distance
