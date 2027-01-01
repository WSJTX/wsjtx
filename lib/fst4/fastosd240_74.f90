module fastosd240_74_module
   use iso_fortran_env, only: int64
   use, intrinsic :: ieee_arithmetic, only: ieee_is_finite, ieee_value, ieee_quiet_nan
   use fst4_osd_workspace, only: fst4_osd_workspace_type
   implicit none
   private
   public :: fastosd240_74_owned
contains
subroutine fastosd240_74_owned(work,llr,k,apmask,ndeep,message74,cw,nhardmin,dmin)
! 
! An ordered-statistics decoder for the (240,74) code.
! Message payload is 50 bits. Any or all of a 24-bit CRC can be
! used for detecting incorrect codewords. The remaining CRC bits are
! cascaded with the LDPC code for the purpose of improving the
! distance spectrum of the code.
!
! If p1 (0.le.p1.le.24) is the number of CRC24 bits that are
! to be used for bad codeword detection, then the argument k should
! be set to 50+p1.
!
! Valid values for k are in the range [50,74].
!
   type(fst4_osd_workspace_type), intent(inout), target :: work
   real, intent(in) :: llr(240)
   integer, intent(in) :: k,ndeep
   integer*1, intent(in) :: apmask(240)
   integer*1, intent(out) :: message74(74),cw(240)
   integer, intent(out) :: nhardmin
   real, intent(out) :: dmin

   integer, parameter :: N=240, np=32, nswap=20
   character*24 c24
   integer*1, pointer, contiguous :: gen(:,:)
   integer*1 hdec0(N),hdec(N),m0(74),cw_tmp(N)
   integer indices(N),indices2(N),indx(N)
   real absrx0(N),absrx(N),s1,s2,rho,rhodmin,xlambda,d1,d1_1,d1_2,d1_3,dd
   integer(int64) rw(4,74),row_w(4,74),tmp4(4),c0_w(4),hdec_w(4),nxor0_w(4),cw_w(4)
   integer(int64) nxor1(4),nxor2(4),nxor3(4),nxor_w(4)
   integer(int64) spcol(74),sp0,e1,e2,e3,e4,bit,mask
   integer i,j,r,c,id,icol,ibasis,iflag,nskipped,itmp,iw,ib,sw,sb,dw,col_idx,src
   integer m_perm,full_words,rem,lo_bits,ncrc24,nbadcrc
   integer ndeep_eff,nord,nsyndmax,nwhsp,i1,i2,i3,i4
   logical has_nonfinite

   if(size(apmask).lt.0) return
   call work%ensure()
   if(.not.allocated(work%generator(k)%matrix)) then ! fill the generator matrix
!
! Create generator matrix for partial CRC cascaded with LDPC code.
!
! Let p2=74-k and p1+p2=24.
!
! The last p2 bits of the CRC24 are cascaded with the LDPC code.
!
! The first p1=k-50 CRC24 bits will be used for error detection.
!
      allocate(work%generator(k)%matrix(k,N))
      gen=>work%generator(k)%matrix
      gen=0
      do i=1,k
         message74=0
         message74(i)=1
         if(i.le.50) then
            call get_crc24(message74,74,ncrc24)
            write(c24,'(b24.24)') ncrc24
            read(c24,'(24i1)') message74(51:74)
            message74(51:k)=0
         endif
         call encode240_74(message74,cw_tmp)
         gen(i,:)=cw_tmp
      enddo
   endif

   gen=>work%generator(k)%matrix

! Hard decisions and reliability ordering are identical across both bases.
   hdec0=0
   where(llr .ge. 0.0) hdec0=1
   absrx0=abs(llr)
   has_nonfinite=.not.all(ieee_is_finite(absrx0))
   call indexx(absrx0,N,indx)

   ndeep_eff=min(ndeep,4)
   nord=0
   nsyndmax=0
   xlambda=0.0
   if(ndeep_eff.eq.1) then
      nord=1
      xlambda=0.0
      nsyndmax=np
   elseif(ndeep_eff.eq.2) then
      nord=2
      xlambda=0.0
      nsyndmax=np
   elseif(ndeep_eff.eq.3) then
      nord=3
      xlambda=4.0
      nsyndmax=11
   elseif(ndeep_eff.eq.4) then
      nord=4
      xlambda=3.4
      nsyndmax=12
   endif

! Use best k elements from the sorted list for the first basis. For the 2nd basis replace 
! the nswap lowest quality symbols with the best nswap elements from the parity symbols.
   do ibasis=1,2
      do i=1,N
         indices(i)=indx(N+1-i)
      enddo

      if(ibasis.eq.2) then
         do i=k-nswap+1,k
            itmp=indices(i)
            indices(i)=indices(i+nswap)
            indices(i+nswap)=itmp
         enddo
      endif

! Pack reordered generator rows into 4 x int64 words (bit c-1 = column c).
      rw(:,1:k)=0_int64
      do c=1,N
         iw=shiftr(c-1,6)+1
         bit=shiftl(1_int64,iand(c-1,63))
         col_idx=indices(c)
         do r=1,k
            if(gen(r,col_idx).ne.0_1) rw(iw,r)=ior(rw(iw,r),bit)
         enddo
      enddo

! Do gaussian elimination to create a generator matrix with the most reliable
! received bits in positions 1:k in order of decreasing reliability (more or less).
      icol=1
      indices2=0
      nskipped=0
      do id=1,k
         iflag=0
         do while(iflag.eq.0)
            iw=shiftr(icol-1,6)+1
            ib=iand(icol-1,63)
            if(.not.btest(rw(iw,id),ib)) then
               do j=id+1,k
                  if(btest(rw(iw,j),ib)) then
                     tmp4=rw(:,id)
                     rw(:,id)=rw(:,j)
                     rw(:,j)=tmp4
                     iflag=1
                  endif
               enddo
               if(iflag.eq.0) then ! skip this column
                  nskipped=nskipped+1
                  indices2(k+nskipped)=icol ! put icol where skipped columns go
                  icol=icol+1 ! look at the next column
               endif
            else
               iflag=1
            endif
         enddo
         indices2(id)=icol
         iw=shiftr(icol-1,6)+1
         ib=iand(icol-1,63)
         do j=1,k
            if(j.ne.id .and. btest(rw(iw,j),ib)) then
               rw(1,j)=ieor(rw(1,id),rw(1,j))
               rw(2,j)=ieor(rw(2,id),rw(2,j))
               rw(3,j)=ieor(rw(3,id),rw(3,j))
               rw(4,j)=ieor(rw(4,id),rw(4,j))
            endif
         enddo
         icol=icol+1
      enddo
      do i=k+nskipped+1,N
         indices2(i)=i
      enddo

! Permute columns by indices2 into row_w(:,1:k). Columns > k+nskipped stay in place.
      m_perm=k+nskipped
      row_w(:,1:k)=rw(:,1:k)
      full_words=shiftr(m_perm,6)
      rem=iand(m_perm,63)
      do iw=1,full_words
         row_w(iw,1:k)=0_int64
      enddo
      if(rem.gt.0) then
         mask=shiftl(-1_int64,rem)
         row_w(full_words+1,1:k)=iand(row_w(full_words+1,1:k),mask)
      endif
      do c=1,m_perm
         src=indices2(c)
         sw=shiftr(src-1,6)+1
         sb=iand(src-1,63)
         dw=shiftr(c-1,6)+1
         bit=shiftl(1_int64,iand(c-1,63))
         do r=1,k
            if(btest(rw(sw,r),sb)) row_w(dw,r)=ior(row_w(dw,r),bit)
         enddo
      enddo

      indices=indices(indices2)
      hdec=hdec0(indices)
      m0(1:k)=hdec(1:k)
      absrx=absrx0(indices)

! Pack hdec and encode order-0 codeword c0 = G * m0.
      hdec_w=0_int64
      do c=1,N
         if(hdec(c).ne.0_1) then
            iw=shiftr(c-1,6)+1
            hdec_w(iw)=ior(hdec_w(iw),shiftl(1_int64,iand(c-1,63)))
         endif
      enddo

      c0_w=0_int64
      do r=1,k
         if(m0(r).ne.0_1) then
            c0_w(1)=ieor(c0_w(1),row_w(1,r))
            c0_w(2)=ieor(c0_w(2),row_w(2,r))
            c0_w(3)=ieor(c0_w(3),row_w(3,r))
            c0_w(4)=ieor(c0_w(4),row_w(4,r))
         endif
      enddo

      nxor0_w=ieor(c0_w,hdec_w)
      nhardmin=pc64(nxor0_w(1))+pc64(nxor0_w(2))+pc64(nxor0_w(3))+pc64(nxor0_w(4))
      cw_w=c0_w
      if(has_nonfinite) then
         dmin=0.0
         do c=1,N
            iw=shiftr(c-1,6)+1
            ib=iand(c-1,63)
            if(btest(nxor0_w(iw),ib)) then
               dmin=dmin+absrx(c)
            elseif(.not.ieee_is_finite(absrx(c))) then
               dmin=ieee_value(0.0,ieee_quiet_nan)
            endif
         enddo
         goto 998
      endif
      dmin=dist240_full(nxor0_w,absrx)

      if(ndeep_eff.le.0) goto 998

! Extract the 32-bit partial syndrome window [k .. k+31] (0-indexed k-1 .. k+30)
! into the low 32 bits of int64 scalars for branch-free XOR + SWAR popcount.
      sw=shiftr(k-1,6)+1
      sb=iand(k-1,63)
      if(sb.le.32) then
         sp0=ibits(nxor0_w(sw),sb,32)
         do r=1,k
            spcol(r)=ibits(row_w(sw,r),sb,32)
         enddo
      else
         lo_bits=64-sb
         sp0=ior(shiftr(nxor0_w(sw),sb),shiftl(ibits(nxor0_w(sw+1),0,32-lo_bits),lo_bits))
         do r=1,k
            spcol(r)=ior(shiftr(row_w(sw,r),sb),shiftl(ibits(row_w(sw+1,r),0,32-lo_bits),lo_bits))
         enddo
      endif

      s1=sum(absrx(1:k))
      s2=sum(absrx(k+1:N))
      rho=s1/(s1+xlambda*s2)
      rhodmin=rho*dmin

! Order 1
      if(nord.ge.1) then
         order1: do i1=k,1,-1
            d1=absrx(i1)
            if(d1.gt.rhodmin) exit order1
            e1=ieor(sp0,spcol(i1))
            nwhsp=pc32(e1)
            if(nwhsp.le.nsyndmax) then
               nxor_w=ieor(nxor0_w,row_w(:,i1))
               dd=dist240_bounded(nxor_w,absrx,dmin)
               if(dd.lt.dmin) then
                  dmin=dd
                  rhodmin=rho*dmin
                  cw_w=ieor(nxor_w,hdec_w)
                  nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
               endif
            endif
         enddo order1
      endif

! Order 2
      if(nord.ge.2) then
         order2: do i1=k-1,1,-1
            d1_1=absrx(i1)
            e1=ieor(sp0,spcol(i1))
            nxor1=ieor(nxor0_w,row_w(:,i1))
            do i2=k,i1+1,-1
               d1=d1_1+absrx(i2)
               if(d1.gt.rhodmin) exit order2
               e2=ieor(e1,spcol(i2))
               nwhsp=pc32(e2)
               if(nwhsp.le.nsyndmax) then
                  nxor_w=ieor(nxor1,row_w(:,i2))
                  dd=dist240_bounded(nxor_w,absrx,dmin)
                  if(dd.lt.dmin) then
                     dmin=dd
                     rhodmin=rho*dmin
                     cw_w=ieor(nxor_w,hdec_w)
                     nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                  endif
               endif
            enddo
         enddo order2
      endif

! Order 3
      if(nord.ge.3) then
         order3: do i1=k-2,1,-1
            d1_1=absrx(i1)
            e1=ieor(sp0,spcol(i1))
            nxor1=ieor(nxor0_w,row_w(:,i1))
            do i2=k-1,i1+1,-1
               d1_2=d1_1+absrx(i2)
               e2=ieor(e1,spcol(i2))
               nxor2=ieor(nxor1,row_w(:,i2))
               do i3=k,i2+1,-1
                  d1=d1_2+absrx(i3)
                  if(d1.gt.rhodmin) exit order3
                  e3=ieor(e2,spcol(i3))
                  nwhsp=pc32(e3)
                  if(nwhsp.le.nsyndmax) then
                     nxor_w=ieor(nxor2,row_w(:,i3))
                     dd=dist240_bounded(nxor_w,absrx,dmin)
                     if(dd.lt.dmin) then
                        dmin=dd
                        rhodmin=rho*dmin
                        cw_w=ieor(nxor_w,hdec_w)
                        nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                     endif
                  endif
               enddo
            enddo
         enddo order3
      endif

! Order 4
      if(nord.ge.4) then
         order4: do i1=k-3,1,-1
            d1_1=absrx(i1)
            e1=ieor(sp0,spcol(i1))
            nxor1=ieor(nxor0_w,row_w(:,i1))
            do i2=k-2,i1+1,-1
               d1_2=d1_1+absrx(i2)
               e2=ieor(e1,spcol(i2))
               nxor2=ieor(nxor1,row_w(:,i2))
               do i3=k-1,i2+1,-1
                  d1_3=d1_2+absrx(i3)
                  e3=ieor(e2,spcol(i3))
                  nxor3=ieor(nxor2,row_w(:,i3))
                  do i4=k,i3+1,-1
                     d1=d1_3+absrx(i4)
                     if(d1.gt.rhodmin) exit order4
                     e4=ieor(e3,spcol(i4))
                     nwhsp=pc32(e4)
                     if(nwhsp.le.nsyndmax) then
                        nxor_w=ieor(nxor3,row_w(:,i4))
                        dd=dist240_bounded(nxor_w,absrx,dmin)
                        if(dd.lt.dmin) then
                           dmin=dd
                           rhodmin=rho*dmin
                           cw_w=ieor(nxor_w,hdec_w)
                           nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                        endif
                     endif
                  enddo
               enddo
            enddo
         enddo order4
      endif

998   continue
! Unpack winning codeword and re-order to [message bits][parity bits] format.
      do c=1,N
         iw=shiftr(c-1,6)+1
         ib=iand(c-1,63)
         if(btest(cw_w(iw),ib)) then
            cw(indices(c))=1_1
         else
            cw(indices(c))=0_1
         endif
      enddo
      message74=cw(1:74)
      call get_crc24(message74,74,nbadcrc)
      if(nbadcrc.eq.0) exit
      nhardmin=-nhardmin
   enddo  ! basis loop
   return
end subroutine fastosd240_74_owned

pure integer function pc32(v)
   integer(int64), intent(in) :: v
   integer(int64) :: y
   y=v-iand(shiftr(v,1),int(z'55555555',int64))
   y=iand(y,int(z'33333333',int64))+iand(shiftr(y,2),int(z'33333333',int64))
   y=iand(y+shiftr(y,4),int(z'0F0F0F0F',int64))
   y=y+shiftr(y,8)
   y=y+shiftr(y,16)
   pc32=int(iand(y,63_int64))
end function pc32

pure integer function pc64(v)
   integer(int64), intent(in) :: v
   integer(int64) :: u,y
   u=ibclr(v,63)
   y=u-iand(shiftr(u,1),int(z'5555555555555555',int64))
   y=iand(y,int(z'3333333333333333',int64))+iand(shiftr(y,2),int(z'3333333333333333',int64))
   y=iand(y+shiftr(y,4),int(z'0F0F0F0F0F0F0F0F',int64))
   y=y+shiftr(y,8)
   y=y+shiftr(y,16)
   y=y+shiftr(y,32)
   pc64=int(iand(y,127_int64))+int(shiftr(v,63))
end function pc64

pure real function dist240_full(w,absrx)
   integer(int64), intent(in) :: w(4)
   real, intent(in) :: absrx(240)
   integer(int64) :: v
   integer :: iw,base,tz
   real :: dd
   dd=0.0
   do iw=1,4
      v=w(iw)
      base=(iw-1)*64+1
      do while(v.ne.0_int64)
         tz=trailz(v)
         dd=dd+absrx(base+tz)
         v=ibclr(v,tz)
      enddo
   enddo
   dist240_full=dd
end function dist240_full

pure real function dist240_bounded(w,absrx,limit)
   integer(int64), intent(in) :: w(4)
   real, intent(in) :: absrx(240),limit
   integer(int64) :: v
   integer :: iw,base,tz
   real :: dd
   dd=0.0
   do iw=1,4
      v=w(iw)
      base=(iw-1)*64+1
      do while(v.ne.0_int64)
         tz=trailz(v)
         dd=dd+absrx(base+tz)
         v=ibclr(v,tz)
      enddo
      if(dd.ge.limit) exit
   enddo
   dist240_bounded=dd
end function dist240_bounded

end module fastosd240_74_module

subroutine fastosd240_74(llr,k,apmask,ndeep,message74,cw,nhardmin,dmin)
   use fastosd240_74_module, only: fastosd240_74_owned
   use fst4_osd_workspace, only: fst4_osd_workspace_type
   implicit none
   type(fst4_osd_workspace_type), save :: legacy
   real llr(240),dmin
   integer k,ndeep,nhardmin
   integer*1 apmask(240),message74(74),cw(240)
   call fastosd240_74_owned(legacy,llr,k,apmask,ndeep,message74,cw,nhardmin,dmin)
end subroutine
