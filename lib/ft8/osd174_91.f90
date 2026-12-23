module osd174_91_packed
   use iso_fortran_env, only: int64
   use ldpc_174_91_generator, only: g91=>ldpc_174_91_systematic
   implicit none
   private
   public :: prepare_osd_basis,pc64
   integer, parameter :: N=174, NT=40
   integer :: i
! Pack each generator column into two words, with row 1 in the low bit.
   integer(int64), parameter :: weights(64)=[(shiftl(1_int64,i),i=0,63)]
   integer(int64), parameter :: full_generator(2,N)=reshape([ &
      matmul(weights,g91(1:64,:)),matmul(weights(:27),g91(65:91,:)) ],[2,N],order=[2,1])

contains

subroutine osd174_91_gen(k,g)
! Generator matrix for the partial-CRC cascaded code: g(:,c) holds the k bits
! of column c, message bit i in bit i-1 of word (i-1)/64+1.
   implicit none
   integer k
   integer(int64) g(2,N)
   character*14 c14
   integer*1 msg(91),cwl(N),m96(96)
   integer i,c,ncrc14

   g=0
   do i=1,k
      msg=0
      msg(i)=1
      if(i.le.77) then
         m96=0
         m96(1:91)=msg
         call get_crc14(m96,96,ncrc14)
         write(c14,'(b14.14)') ncrc14
         read(c14,'(14i1)') msg(78:91)
         msg(78:k)=0
      endif
      call encode174_91_nocrc(msg,cwl)
      do c=1,N
         if(cwl(c).eq.1) g((i-1)/64+1,c)=ibset(g((i-1)/64+1,c),mod(i-1,64))
      enddo
   enddo
   return
end subroutine osd174_91_gen

subroutine prepare_osd_basis(llr,k,indices,absr,hd,cols,c0b,rp,e20w,systematic,parity_rows)
   use first_call_tsan, only: wsjt_tsan_acquire_first_call,wsjt_tsan_release_first_call
   integer, intent(in) :: k
   real, intent(in) :: llr(N)
   integer, intent(out) :: indices(N)
   real, intent(out) :: absr(N)
   integer*1, intent(out) :: hd(N),c0b(N)
   integer(int64), intent(out) :: cols(2,N),rp(91),e20w
   logical, intent(out) :: systematic
   integer(int64), optional, intent(out) :: parity_rows(2,91)
   integer(int64), save :: genw(2,N,77:90)
   integer, save :: nbuilt=0
   integer :: mask

   if(k.eq.91) then
      call reduce_basis(full_generator)
      return
   endif
   !$omp atomic read seq_cst
   mask=nbuilt
   if(.not.btest(mask,k-77)) then
      !$omp critical(first_call)
      call wsjt_tsan_acquire_first_call()
      if(.not.btest(nbuilt,k-77)) then
         call osd174_91_gen(k,genw(:,:,k))
         mask=ior(nbuilt,ibset(0,k-77))
         !$omp atomic write seq_cst
         nbuilt=mask
      endif
      call wsjt_tsan_release_first_call()
      !$omp end critical(first_call)
   endif

   call reduce_basis(genw(:,:,k))

contains

subroutine reduce_basis(generator)
   use iso_fortran_env, only: int32
   integer(int64), intent(in) :: generator(2,N)
   integer, parameter :: lanes=4
   integer(int32) words(N+lanes-1,3),delta(3),row_mask(lanes)
   integer(int64) m0w(2),x,block(0:63)
   integer indx(N),id,icol,iw,ib,c,i,j,pivot_column,slot(N),pivot_slot,unit_position(N)
   real absrx(N)

   absrx=abs(llr)
   call reliability_order(absrx,indx)
   indices=indx(N:1:-1)
   ! Three 31-bit fields keep the 91 rows in signed 32-bit range and
   ! let a 128-bit vector update four columns at a time.
   words(:N,1)=int(ibits(generator(1,:),0,31),int32)
   words(:N,2)=int(ibits(generator(1,:),31,31),int32)
   words(:N,3)=int(ior(shiftr(generator(1,:),62),shiftl(generator(2,:),2)),int32)
   words(N+1:,:)=0
   ! Index slots directly by reliability position for the pivot scan.
   ! The inverse map tracks only unclaimed unit columns as they move.
   slot=indices
   unit_position(indices)=[(i,i=1,N)]

   systematic=.true.
   pivot_rows: do id=1,k
      iw=(id-1)/31+1
      ib=mod(id-1,31)
      do icol=id,k+20
         pivot_slot=slot(icol)
         if(.not.btest(words(pivot_slot,iw),ib)) cycle
         pivot_column=indices(icol)
         indices(icol)=indices(id)
         unit_position(indices(id))=icol
         indices(id)=pivot_column
         slot(icol)=slot(id)
         slot(id)=id
         if(pivot_slot.eq.id) cycle pivot_rows

         ! The pivot takes slot id. Its old slot takes the original
         ! unit column, which the same row operation turns into the old pivot.
         ! No other unit column has a bit in this row.
         delta=ieor(words(pivot_slot,:),words(id,:))
         slot(unit_position(id))=pivot_slot
         words(pivot_slot,:)=words(id,:)
         ! Expand the pivot bit to an XOR mask in four columns at a time.
         do c=k+1,N,lanes
            row_mask=shifta(shiftl(words(c:c+lanes-1,iw),31-ib),31)
            words(c:c+lanes-1,1)=ieor(words(c:c+lanes-1,1),iand(row_mask,delta(1)))
            words(c:c+lanes-1,2)=ieor(words(c:c+lanes-1,2),iand(row_mask,delta(2)))
            words(c:c+lanes-1,3)=ieor(words(c:c+lanes-1,3),iand(row_mask,delta(3)))
         enddo
         cycle pivot_rows
      enddo
      systematic=.false.
   enddo pivot_rows

   do i=1,N
      j=slot(i)
      cols(1,i)=ior(ior(int(words(j,1),int64),shiftl(int(words(j,2),int64),31)),shiftl(int(words(j,3),int64),62))
      cols(2,i)=shiftr(words(j,3),2)
   enddo

! Received values in the new column order.
   absr=absrx(indices)
   hd=merge(1_1,0_1,llr(indices).ge.0.)
   ! Pack the two message words separately to avoid a branch per hard decision.
   m0w=0
   do i=1,64
      m0w(1)=ior(m0w(1),shiftl(int(hd(i),int64),i-1))
   enddo
   do i=65,k
      m0w(2)=ior(m0w(2),shiftl(int(hd(i),int64),i-65))
   enddo
   do c=1,N
      x=ieor(iand(m0w(1),cols(1,c)),iand(m0w(2),cols(2,c)))
      c0b(c)=int(poppar(x),1)
   enddo
! Row i of the first nt parity columns, one bit per column.
   if(present(parity_rows)) then
      do c=1,2
         id=k+(c-1)*64
         do iw=1,2
            ib=min(64,N-id)
            block(0:ib-1)=cols(iw,id+1:id+ib)
            block(ib:)=0_int64
            call transpose64(block)
            i=(iw-1)*64+1
            j=min(i+63,size(rp))
            parity_rows(c,i:j)=block(0:j-i)
         enddo
      enddo
      rp=iand(parity_rows(1,:),shiftl(1_int64,NT)-1)
   else
      do iw=1,2
         block(0:NT-1)=cols(iw,k+1:k+NT)
         block(NT:)=0_int64
         call transpose64(block)
         i=(iw-1)*64+1
         j=min(i+63,size(rp))
         rp(i:j)=block(0:j-i)
      enddo
   endif
   e20w=0
   do j=1,NT
      e20w=ior(e20w,shiftl(int(ieor(c0b(k+j),hd(k+j)),int64),j-1))
   enddo

end subroutine reduce_basis
end subroutine prepare_osd_basis

subroutine reliability_order(magnitude,order)
   use ieee_arithmetic, only: ieee_is_finite
   use iso_fortran_env, only: int32
   real, intent(in) :: magnitude(N)
   integer, intent(out) :: order(N)
   integer, parameter :: chunk=16, leaf=7
   integer :: j,left_mask,right_mask,left_start,right_end,previous_left
   integer, parameter :: bits(chunk)=[(shiftl(1,j),j=0,chunk-1)]
   integer(int64) keys(2-chunk:N+chunk-1),pivot,temp,lower,upper
   integer lo,hi,left,right,middle,top,stack(N),i

   if(storage_size(magnitude).ne.32.or..not.all(ieee_is_finite(magnitude))) then
      call indexx(magnitude,N,order)
      return
   endif

   ! Keep indexx's partitioning of ties. The low byte moves with the
   ! magnitude but must never break a tie in a comparison.
   ! Padding permits a full block load at either end. The partition
   ! sentinels at lo+1 and hi stop each scan before padding can be used.
   keys(:0)=0
   keys(N+1:)=0
   do i=1,N
      keys(i)=ior(shiftl(int(transfer(magnitude(i),0_int32),int64),8),int(i,int64))
   enddo
   ! Each stacked range holds at least leaf+1 keys, disjoint from every other range.
   lo=1
   hi=N
   top=0
   do
      if(hi-lo.lt.leaf) then
         if(top.eq.0) exit
         hi=stack(top)
         lo=stack(top-1)
         top=top-2
      else
         middle=(lo+hi)/2
         temp=keys(middle)
         keys(middle)=keys(lo+1)
         keys(lo+1)=temp
         call exchange(keys(lo+1),keys(hi))
         call exchange(keys(lo),keys(hi))
         call exchange(keys(lo+1),keys(lo))
         pivot=keys(lo)
         lower=shiftl(shiftr(pivot,8),8)
         upper=ior(pivot,255_int64)
         ! Each set bit marks where indexx would stop a scan, including ties.
         left_start=lo+2
         right_end=hi-1
         left=lo+1
         right=hi
         left_mask=0
         right_mask=0
         do
            do while(left_mask.eq.0)
               left_mask=sum(merge(bits,0,keys(left_start:left_start+chunk-1).ge.lower))
               left_start=left_start+chunk
            enddo
            do while(right_mask.eq.0)
               right_mask=sum(merge(bits(chunk:1:-1),0,keys(right_end-chunk+1:right_end).le.upper))
               right_end=right_end-chunk
            enddo
            ! The last exchanged pair now bounds both scans, even when a
            ! prefetched mask still describes the keys before the exchange.
            previous_left=left
            left=min(right,left_start-chunk+trailz(left_mask))
            right=max(previous_left,right_end+chunk-trailz(right_mask))
            if(right.le.left) then
               ! A self-swap advances both scans past the equal middle key.
               if(right.eq.left) then
                  left=left+1
                  right=right-1
               endif
               exit
            endif
            left_mask=iand(left_mask,left_mask-1)
            right_mask=iand(right_mask,right_mask-1)
            temp=keys(left)
            keys(left)=keys(right)
            keys(right)=temp
         enddo
         keys(lo)=keys(right)
         keys(right)=pivot
         if(right-lo.le.leaf) then
            lo=left
         elseif(hi-left.lt.leaf) then
            hi=right-1
         else
            stack(top+1:top+2)=[left,hi]
            hi=right-1
            top=top+2
         endif
      endif
   enddo
   ! Partition boundaries are already ordered. Odd-even transposition
   ! finishes all short runs together without exchanging equal keys.
   do j=1,leaf
      left=2-mod(j,2)
      call exchange(keys(left:N-1:2),keys(left+1:N:2))
   enddo
   order=int(iand(keys(1:N),255_int64))
contains
   elemental subroutine exchange(a,b)
      integer(int64), intent(inout) :: a,b
      integer(int64) swap
      swap=a
      a=merge(b,swap,shiftr(swap,8).gt.shiftr(b,8))
      b=merge(swap,b,shiftr(swap,8).gt.shiftr(b,8))
   end subroutine exchange
end subroutine reliability_order

pure subroutine transpose64(block)
   integer(int64), intent(inout) :: block(0:63)
   integer(int64), parameter :: masks(6)=[int(z'00000000FFFFFFFF',int64),int(z'0000FFFF0000FFFF',int64), &
        int(z'00FF00FF00FF00FF',int64),int(z'0F0F0F0F0F0F0F0F',int64), &
        int(z'3333333333333333',int64),int(z'5555555555555555',int64)]
   integer :: stage,width,first,i
   integer(int64) :: exchange

   ! Exchange off-diagonal blocks to turn each column bit into its row bit.
   !GCC$ unroll 6
   do stage=1,6
      width=ishft(64,-stage)
      do first=0,63,2*width
         do i=first,first+width-1
            exchange=iand(ieor(shiftr(block(i),width),block(i+width)),masks(stage))
            block(i)=ieor(block(i),shiftl(exchange,width))
            block(i+width)=ieor(block(i+width),exchange)
         enddo
      enddo
   enddo
end subroutine transpose64

   pure integer function pc64(v)
! Bit count without assuming a hardware popcount instruction.
      integer(int64), intent(in) :: v
      integer(int64) y
      y=v-iand(ishft(v,-1),z'5555555555555555')
      y=iand(y,z'3333333333333333')+iand(ishft(y,-2),z'3333333333333333')
      y=iand(y+ishft(y,-4),z'0F0F0F0F0F0F0F0F')
      y=y+ishft(y,-8)
      y=y+ishft(y,-16)
      y=y+ishft(y,-32)
      pc64=int(iand(y,127_int64))
   end function pc64

end module osd174_91_packed

subroutine osd174_91(llr,k,apmask,ndeep,message91,cw,nhardmin,dmin)
!
! An ordered-statistics decoder for the (174,91) code.
! Message payload is 77 bits.  Any or all of a 14-bit CRC can be used for
! detecting incorrect codewords; the remaining CRC bits are cascaded with the
! LDPC code.  If p1 (0.le.p1.le.14) CRC bits are used for bad codeword
! detection, k must be 77+p1, so the valid range of k is [77,91].
!
! ndeep=1 and ndeep=2 with 77.le.k.le.91 and finite llr run on bit-packed
! vectors in osd174_91_fast; FT8 and FT4 call it with ndeep=2 and k=91.  Every
! other setting, and any llr that is NaN or infinite, runs the original
! byte-array code, osd174_91_slow.  For a given k the two give identical
! results.
!
   implicit none
   integer, parameter:: N=174
   integer k,ndeep,nhardmin
   integer*1 apmask(N),cw(N),message91(91)
   real llr(N),dmin

   if((ndeep.eq.1 .or. ndeep.eq.2) .and. k.ge.77 .and. k.le.91 .and. &
      all(abs(llr).le.huge(llr))) then
      call osd174_91_fast(llr,k,apmask,ndeep,message91,cw,nhardmin,dmin)
   else
      call osd174_91_slow(llr,k,apmask,ndeep,message91,cw,nhardmin,dmin)
   endif
   return
end subroutine osd174_91

subroutine osd174_91_fast(llr,k,apmask,ndeep,message91,cw,nhardmin,dmin)
   use iso_fortran_env, only: int64
   use osd174_91_packed, only: prepare_osd_basis,pc64
   implicit none
   integer, parameter:: N=174
   integer, intent(in) :: k,ndeep
   real, intent(in) :: llr(N)
   integer*1, intent(in) :: apmask(N)
   integer*1, intent(out) :: message91(91),cw(N)
   integer, intent(out) :: nhardmin
   real, intent(out) :: dmin

   integer(int64) cols(2,N),rp(91),e20w,e2s
   integer indices(N),ntheta,c,ip,n1,nbadcrc
   real absr(N),d1,dd,tt,ss
   integer*1 hd(N),c0b(N),ceb(N),apr(91),m96(96)
   logical systematic

   call prepare_osd_basis(llr,k,indices,absr,hd,cols,c0b,rp,e20w,systematic)
   apr(1:k)=apmask(indices(1:k))
   nhardmin=0
   dmin=0.
   do c=1,N
      if(c0b(c).ne.hd(c)) then
         nhardmin=nhardmin+1
         dmin=dmin+absr(c)
      endif
   enddo
   cw=c0b

   if(ndeep.eq.1) then
      ntheta=12
   else
      ntheta=10
   endif

! Test patterns: each single flip of message bit ip (ip=k down to 1) and, for
! ndeep=2, the pairs (ip,n1) with n1 from ip-1 down to 1.
   do ip=k,1,-1
      if(iand(int(apr(ip)),1).eq.1) cycle
      e2s=ieor(e20w,rp(ip))
      d1=absr(ip)
      if(pc64(e2s)+1.le.ntheta) call try(ip,0)
      if(ndeep.eq.2) then
         do n1=ip-1,1,-1
            if(iand(int(apr(n1)),1).eq.1) cycle
            if(pc64(ieor(e2s,rp(n1)))+2.le.ntheta) call try(ip,n1)
         enddo
      endif
   enddo

! Re-order the codeword to [message bits][parity bits] format.
   cw(indices)=cw
   message91=cw(1:91)
   m96=0
   m96(1:77)=cw(1:77)
   m96(83:96)=cw(78:91)
   call get_crc14(m96,96,nbadcrc)
   if(nbadcrc.ne.0) nhardmin=-nhardmin
   return

contains

   subroutine try(ia,ib2)
! Full codeword for pattern (ia) or (ia,ib2): order-0 codeword plus rows ia and ib2.
      integer, intent(in) :: ia,ib2
      integer cc,jw,jb,jj,nh
      ceb=c0b
      jw=(ia-1)/64+1
      jb=mod(ia-1,64)
      do cc=1,N
         if(btest(cols(jw,cc),jb)) ceb(cc)=ieor(ceb(cc),1_1)
      enddo
      if(ib2.gt.0) then
         jw=(ib2-1)/64+1
         jb=mod(ib2-1,64)
         do cc=1,N
            if(btest(cols(jw,cc),jb)) ceb(cc)=ieor(ceb(cc),1_1)
         enddo
      endif
      if(.not.systematic) then
         dd=sum(absr,mask=ceb.ne.hd)
      else
         ss=0.
         do jj=k+1,N
            if(ceb(jj).ne.hd(jj)) ss=ss+absr(jj)
         enddo
         if(ib2.eq.0) then
            dd=d1+ss
         else
            tt=0.
            if(ceb(ib2).ne.hd(ib2)) tt=absr(ib2)
            dd=d1+tt+ss
         endif
      endif
      if(dd.lt.dmin) then
         dmin=dd
         cw=ceb
         nh=0
         do cc=1,N
            if(ceb(cc).ne.hd(cc)) nh=nh+1
         enddo
         nhardmin=nh
      endif
   end subroutine try

end subroutine osd174_91_fast

subroutine osd174_91_slow(llr,k,apmask,ndeep,message91,cw,nhardmin,dmin)
!
! Byte-array implementation of osd174_91, used for the settings that
! osd174_91_fast does not handle.  Arguments as for osd174_91.
!
   character*14 c14
   integer, parameter:: N=174
   integer*1 apmask(N),apmaskr(N)
   integer*1, allocatable, save :: gen(:,:)
   integer*1, allocatable :: genmrb(:,:),g2(:,:)
   integer*1, allocatable :: temp(:),m0(:),me(:),mi(:),misub(:),e2sub(:),e2(:),ui(:)
   integer*1, allocatable :: r2pat(:)
   integer indices(N),nxor(N)
   integer*1 cw(N),ce(N),c0(N),hdec(N)
   integer*1, allocatable :: decoded(:)
   integer*1 message91(91),m96(96)
   integer indx(N)
   real llr(N),rx(N),absrx(N)

   logical first,reset,systematic
   data first/.true./
   save first

   allocate( genmrb(k,N), g2(N,k) )
   allocate( temp(k), m0(k), me(k), mi(k), misub(k), e2sub(N-k), e2(N-k), ui(N-k) )
   allocate( r2pat(N-k), decoded(k) )

   if( first ) then ! fill the generator matrix
!
! Create generator matrix for partial CRC cascaded with LDPC code.
! 
! Let p2=91-k and p1+p2=14. 
!
! The last p2 bits of the CRC14 are cascaded with the LDPC code.
! 
! The first p1=k-77 CRC14 bits will be used for error detection.
!
      allocate( gen(k,N) )
      gen=0
      do i=1,k
         message91=0
         message91(i)=1
         if(i.le.77) then
            m96=0
            m96(1:91)=message91
            call get_crc14(m96,96,ncrc14)
            write(c14,'(b14.14)') ncrc14
            read(c14,'(14i1)') message91(78:91)
            message91(78:k)=0
         endif
         call encode174_91_nocrc(message91,cw)
         gen(i,:)=cw
      enddo

      first=.false.
   endif

   rx=llr
   apmaskr=apmask

! Hard decisions on the received word.
   hdec=0
   where(rx .ge. 0) hdec=1

! Use magnitude of received symbols as a measure of reliability.
   absrx=abs(rx)
   call indexx(absrx,N,indx)

! Re-order the columns of the generator matrix in order of decreasing reliability.
   do i=1,N
      genmrb(1:k,i)=gen(1:k,indx(N+1-i))
      indices(i)=indx(N+1-i)
   enddo

! Do gaussian elimination to create a generator matrix with the most reliable
! received bits in positions 1:k in order of decreasing reliability (more or less).
   systematic=.true.
   pivot_rows: do id=1,k ! diagonal element indices
      do icol=id,k+20  ! The 20 is ad hoc - beware
         if( genmrb(id,icol) .eq. 1 ) then
            if( icol .ne. id ) then ! reorder column
               temp(1:k)=genmrb(1:k,id)
               genmrb(1:k,id)=genmrb(1:k,icol)
               genmrb(1:k,icol)=temp(1:k)
               itmp=indices(id)
               indices(id)=indices(icol)
               indices(icol)=itmp
            endif
            do ii=1,k
               if( ii .ne. id .and. genmrb(ii,id) .eq. 1 ) then
                  genmrb(ii,1:N)=ieor(genmrb(ii,1:N),genmrb(id,1:N))
               endif
            enddo
            cycle pivot_rows
         endif
      enddo
      systematic=.false.
   enddo pivot_rows

   g2=transpose(genmrb)

! The hard decisions for the k MRB bits define the order 0 message, m0.
! Encode m0 using the modified generator matrix to find the "order 0" codeword.
! Flip various combinations of bits in m0 and re-encode to generate a list of
! codewords. Return the member of the list that has the smallest Euclidean
! distance to the received word.

   hdec=hdec(indices)   ! hard decisions from received symbols
   m0=hdec(1:k)         ! zero'th order message
   absrx=absrx(indices)
   rx=rx(indices)
   apmaskr=apmaskr(indices)

   call mrbencode91(m0,c0,g2,N,k)
   nxor=ieor(c0,hdec)
   nhardmin=sum(nxor)
   dmin=sum(nxor*absrx)

   cw=c0
   ntotal=0
   nrejected=0
   npre1=0
   npre2=0

   if(ndeep.eq.0) goto 998  ! norder=0
   if(ndeep.gt.6) ndeep=6
   if( ndeep.eq. 1) then
      nord=1
      npre1=0
      npre2=0
      nt=40
      ntheta=12
   elseif(ndeep.eq.2) then
      nord=1
      npre1=1
      npre2=0
      nt=40
!      ntheta=12
      ntheta=10
   elseif(ndeep.eq.3) then
      nord=1
      npre1=1
      npre2=1
      nt=40
      ntheta=12
      ntau=14
   elseif(ndeep.eq.4) then
      nord=2
      npre1=1
      npre2=1
      nt=40
      ntheta=12
      ntau=17
   elseif(ndeep.eq.5) then
      nord=3
      npre1=1
      npre2=1
      nt=40
      ntheta=12
      ntau=15
   else                     !ndeep=6
      nord=4
      npre1=1
      npre2=1
      nt=95
      ntheta=12
      ntau=15
   endif

   do iorder=1,nord
      misub(1:k-iorder)=0
      misub(k-iorder+1:k)=1
      iflag=k-iorder+1
      do while(iflag .ge.0)
         if(iorder.eq.nord .and. npre1.eq.0) then
            iend=iflag
         else
            iend=1
         endif
         d1=0.
         do n1=iflag,iend,-1
            mi=misub
            mi(n1)=1
            if(any(iand(apmaskr(1:k),mi).eq.1)) cycle
            ntotal=ntotal+1
            me=ieor(m0,mi)
            if(n1.eq.iflag) then
               call mrbencode91(me,ce,g2,N,k)
               e2sub=ieor(ce(k+1:N),hdec(k+1:N))
               e2=e2sub
               nd1kpt=sum(e2sub(1:nt))+1
               d1=sum(ieor(me(1:k),hdec(1:k))*absrx(1:k))
            else
               e2=ieor(e2sub,g2(k+1:N,n1))
               nd1kpt=sum(e2(1:nt))+2
            endif
            if(nd1kpt .le. ntheta) then
               call mrbencode91(me,ce,g2,N,k)
               nxor=ieor(ce,hdec)
               if(.not.systematic) then
                  dd=sum(nxor*absrx)
               elseif(n1.eq.iflag) then
                  dd=d1+sum(e2sub*absrx(k+1:N))
               else
                  dd=d1+ieor(ce(n1),hdec(n1))*absrx(n1)+sum(e2*absrx(k+1:N))
               endif
               if( dd .lt. dmin ) then
                  dmin=dd
                  cw=ce
                  nhardmin=sum(nxor)
                  nd1kptbest=nd1kpt
               endif
            else
               nrejected=nrejected+1
            endif
         enddo
! Get the next test error pattern, iflag will go negative
! when the last pattern with weight iorder has been generated.
         call nextpat91(misub,k,iorder,iflag)
      enddo
   enddo

   if(npre2.eq.1) then
      reset=.true.
      ntotal=0
      do i1=k,1,-1
         do i2=i1-1,1,-1
            ntotal=ntotal+1
            mi(1:ntau)=ieor(g2(k+1:k+ntau,i1),g2(k+1:k+ntau,i2))
            call boxit91(reset,mi(1:ntau),ntau,ntotal,i1,i2)
         enddo
      enddo

      ncount2=0
      ntotal2=0
      reset=.true.
! Now run through again and do the second pre-processing rule
      misub(1:k-nord)=0
      misub(k-nord+1:k)=1
      iflag=k-nord+1
      do while(iflag .ge.0)
         me=ieor(m0,misub)
         call mrbencode91(me,ce,g2,N,k)
         e2sub=ieor(ce(k+1:N),hdec(k+1:N))
         do i2=0,ntau
            ntotal2=ntotal2+1
            ui=0
            if(i2.gt.0) ui(i2)=1
            r2pat=ieor(e2sub,ui)
778         continue
            call fetchit91(reset,r2pat(1:ntau),ntau,in1,in2)
            if(in1.gt.0.and.in2.gt.0) then
               ncount2=ncount2+1
               mi=misub
               mi(in1)=1
               mi(in2)=1
               if(sum(mi).lt.nord+npre1+npre2.or.any(iand(apmaskr(1:k),mi).eq.1)) cycle
               me=ieor(m0,mi)
               call mrbencode91(me,ce,g2,N,k)
               nxor=ieor(ce,hdec)
               dd=sum(nxor*absrx)
               if( dd .lt. dmin ) then
                  dmin=dd
                  cw=ce
                  nhardmin=sum(nxor)
               endif
               goto 778
            endif
         enddo
         call nextpat91(misub,k,nord,iflag)
      enddo
   endif

998 continue
! Re-order the codeword to [message bits][parity bits] format.
   cw(indices)=cw
   hdec(indices)=hdec
   message91=cw(1:91)
   m96=0
   m96(1:77)=cw(1:77)
   m96(83:96)=cw(78:91)
   call get_crc14(m96,96,nbadcrc)
   if(nbadcrc.ne.0) nhardmin=-nhardmin

   return
end subroutine osd174_91_slow

subroutine mrbencode91(me,codeword,g2,N,K)
   integer*1 me(K),codeword(N),g2(N,K)
! fast encoding for low-weight test patterns
   codeword=0
   do i=1,K
      if( me(i) .eq. 1 ) then
         codeword=ieor(codeword,g2(1:N,i))
      endif
   enddo
   return
end subroutine mrbencode91

subroutine nextpat91(mi,k,iorder,iflag)
   integer*1 mi(k),ms(k)
! generate the next test error pattern
   ind=-1
   do i=1,k-1
      if( mi(i).eq.0 .and. mi(i+1).eq.1) ind=i
   enddo
   if( ind .lt. 0 ) then ! no more patterns of this order
      iflag=ind
      return
   endif
   ms=0
   ms(1:ind-1)=mi(1:ind-1)
   ms(ind)=1
   ms(ind+1)=0
   if( ind+1 .lt. k ) then
      nz=iorder-sum(ms)
      ms(k-nz+1:k)=1
   endif
   mi=ms
   do i=1,k  ! iflag will point to the lowest-index 1 in mi
      if(mi(i).eq.1) then
         iflag=i
         exit
      endif
   enddo
   return
end subroutine nextpat91

subroutine boxit91(reset,e2,ntau,npindex,i1,i2)
   integer*1 e2(1:ntau)
   integer   indexes(5000,2),fp(0:525000),np(5000)
   logical reset
   common/boxes/indexes,fp,np

   if(reset) then
      patterns=-1
      fp=-1
      np=-1
      sc=-1
      indexes=-1
      reset=.false.
   endif

   indexes(npindex,1)=i1
   indexes(npindex,2)=i2
   ipat=0
   do i=1,ntau
      if(e2(i).eq.1) then
         ipat=ipat+ishft(1,ntau-i)
      endif
   enddo

   ip=fp(ipat)   ! see what's currently stored in fp(ipat)
   if(ip.eq.-1) then
      fp(ipat)=npindex
   else
      do while (np(ip).ne.-1)
         ip=np(ip)
      enddo
      np(ip)=npindex
   endif
   return
end subroutine boxit91

subroutine fetchit91(reset,e2,ntau,i1,i2)
   integer   indexes(5000,2),fp(0:525000),np(5000)
   integer   lastpat
   integer*1 e2(ntau)
   logical reset
   common/boxes/indexes,fp,np
   save lastpat,inext

   if(reset) then
      lastpat=-1
      reset=.false.
   endif

   ipat=0
   do i=1,ntau
      if(e2(i).eq.1) then
         ipat=ipat+ishft(1,ntau-i)
      endif
   enddo
   index=fp(ipat)

   if(lastpat.ne.ipat .and. index.gt.0) then ! return first set of indices
      i1=indexes(index,1)
      i2=indexes(index,2)
      inext=np(index)
   elseif(lastpat.eq.ipat .and. inext.gt.0) then
      i1=indexes(inext,1)
      i2=indexes(inext,2)
      inext=np(inext)
   else
      i1=-1
      i2=-1
      inext=-1
   endif
   lastpat=ipat
   return
end subroutine fetchit91

