module osd174_91var_mod
  use iso_fortran_env, only: int64, int16
  private
  public :: osd_pair_workspace, osd174_91var, osd174_91var_core

  integer, parameter :: N=174, K=91, M=N-K
  integer, parameter :: NPAIR=K*(K-1)/2, NHEADBITS=14, NDEEPHEADBITS=16

  type :: pair_neighborhood
     integer :: head(0:2**NDEEPHEADBITS-1)
     integer(int64) :: low(0:4095),middle(0:4095),high(0:4095)
  end type pair_neighborhood

  type :: osd_pair_workspace
     integer :: ckey(K)
     integer(int16) :: head(0:2**NHEADBITS-1)
     integer :: nxt(NPAIR)
     type(pair_neighborhood), allocatable :: neighbors
  end type osd_pair_workspace

contains

subroutine osd174_91var(llr,apmask,ndeep,message77,cw,nhardmin,dmin,nthr, &
     progress_generation,ws)
  implicit none
  integer*1 apmask(174),message77(77),cw(174)
  integer ndeep,nhardmin,nthr
  integer, intent(in) :: progress_generation
  type(osd_pair_workspace), intent(inout) :: ws
  real llr(174),dmin
  logical packed_used
  call osd174_91var_core(llr,apmask,ndeep,message77,cw,nhardmin,dmin,nthr, &
       progress_generation,.false.,packed_used,ws)
  return
end subroutine osd174_91var

recursive subroutine osd174_91var_core(llr,apmask,ndeep,message77,cw,nhardmin,dmin,nthr, &
     progress_generation,slow_pairs,packed_used,ws)
!
! An ordered-statistics decoder for the (174,91) code.
!
! slow_pairs selects the original pair table (boxit91var, fetchit91var) for the
! second pre-processing rule; otherwise the packed table in ws is used.
! packed_used reports whether the second rule used the packed table.
!
use iso_fortran_env, only: int64
use ieee_arithmetic, only: ieee_is_finite
use osd174_91_packed, only: prepare_osd_basis
use decode_completion_module, only : write_decode_progress,report_packed_pass
integer, parameter :: ntheta=12
integer, parameter :: ntriples=K*(K-1)*(K-2)/6
integer, parameter :: triple_group(K)=[((i-1)*(i-2)*(i-3)/6,i=1,K)]
integer, parameter :: pair_offset(K)=[((i-1)*(i-2)/2,i=1,K)]
integer(int64) scored_triples(0:(ntriples-1)/64)
integer triple,word,bit,first_row,middle_row,last_row
integer*1 apmask(N),apmaskr(N)
integer*1 g2(N,K)
integer*1 m0(K),me(K),mi(K),misub(K),e2sub(N-K),ui(N-K)
integer*1 r2pat(N-K)
integer indices(N),nxor(N)
integer*1 cw(N),ce(N),c0(N),hdec(N)
integer*1 decoded(K)
integer*1 message77(77)
integer progress_work,second
integer(int64) cols(2,N),rp(K),e20w,base_errors,parity_rows(2,K)
integer, parameter :: parity_bits(0:63)=[(i,i=0,63)]
integer, intent(in) :: progress_generation
logical, intent(in) :: slow_pairs
logical, intent(out) :: packed_used
type(osd_pair_workspace), intent(inout) :: ws
real llr(N),absrx(N)
logical reset
integer, parameter :: extra_bits=19-NDEEPHEADBITS, extra_mask=2**extra_bits-1
integer e20,ekey,ibucket,probes
integer, parameter :: prefix_end=K+14, deep_prefix_end=K+19
logical lfast,systematic,masked,short_score
integer*1 :: deep_outer_tail(deep_prefix_end+1:N)
real, external :: osd_short_deep_pair_distance
integer :: tail_errors
integer, parameter :: batch_size=8
integer :: pending, rows(3,batch_size)
real :: distances(batch_size)
integer :: tails(batch_size,3),tail_mask(3,K),initial_mask(3)
integer, parameter :: lanes=16, nplanes=5
integer*1, parameter :: sign_bit=ibset(0_1,7)
integer*1 :: plane(K,nplanes),counts(lanes),prefix(nplanes),bitdiff(lanes)
integer :: low,high,byte
integer, parameter :: flip(0:NHEADBITS)=[0,(shiftl(1,i),i=0,NHEADBITS-1)]
integer :: heads(0:NHEADBITS),probe
integer(int16) :: saved_heads(0:NHEADBITS,K)
logical :: canonical,shared_cursor
integer :: prefix_rows

integer, DIMENSION(:,:), ALLOCATABLE :: indexes
integer, DIMENSION(:), ALLOCATABLE :: fp
integer, DIMENSION(:), ALLOCATABLE :: np

interface
  subroutine boxit91var(indexes,fp,np,reset,e2,ntau,npindex,i1,i2)
    integer indexes(:,:),fp(0:),np(:),ntau
    integer*1 e2(1:ntau)
    integer npindex,i1,i2
    logical reset
  end subroutine boxit91var
  subroutine fetchit91var(indexes,fp,np,reset,e2,ntau,i1,i2,nthr)
    integer indexes(:,:),fp(0:),np(:),ntau
    integer*1 e2(1:ntau)
    integer i1,i2,nthr
    logical reset
  end subroutine fetchit91var
end interface

if(ndeep.ge.3) then
   call prepare_osd_basis(llr,K,indices,absrx,hdec,cols,c0,rp,e20w,systematic,parity_rows)
else
   call prepare_osd_basis(llr,K,indices,absrx,hdec,cols,c0,rp,e20w,systematic)
endif
apmaskr=apmask(indices)
m0=hdec(1:K)
short_score=.false.
if(ndeep.ge.3) short_score=systematic.and.all(ieee_is_finite(absrx))
! Keep the 69 remaining parity bits in three fields that fit signed integers.
if(ndeep.eq.3.and.short_score.and..not.slow_pairs) then
   initial_mask=0
   do i=prefix_end+1,N
      j=(i-prefix_end-1)/25+1
      if(c0(i).ne.hdec(i)) initial_mask(j)=ibset(initial_mask(j),mod(i-prefix_end-1,25))
   enddo
   tail_mask(1,:)=int(ibits(parity_rows(1,:),14,25))
   tail_mask(2,:)=int(ibits(parity_rows(1,:),39,25))
   tail_mask(3,:)=int(ibits(parity_rows(2,:),0,19))
elseif(ndeep.ge.3) then
   if(systematic) then
      g2(1:K,:)=0
      do i=1,K
         g2(i,i)=1
         g2(K+1:K+64,i)=int(ibits(parity_rows(1,i),parity_bits,1),1)
         g2(K+65:N,i)=int(ibits(parity_rows(2,i),parity_bits(0:N-K-65),1),1)
      enddo
   else
      do i=1,K
         g2(:,i)=int(ibits(cols((i-1)/64+1,:),mod(i-1,64),1),1)
      enddo
   endif
endif
nxor=ieor(c0,hdec)
nhardmin=sum(nxor)
dmin=sum(nxor*absrx)

cw=c0

if(ndeep.eq.0) goto 998  ! norder=0
if(ndeep.gt.5) ndeep=5
nord=merge(2,1,ndeep.ge.4)
npre1=merge(1,0,ndeep.ge.2)
npre2=merge(1,0,ndeep.eq.3.or.ndeep.eq.5)
ntau=merge(19,14,ndeep.eq.5)

! Bias both bytes into the signed range. The high-bit flips cancel in XOR.
do byte=1,nplanes
   plane(1:K,byte)=int(ibits(rp,8*(byte-1),8)-128_int64,1)
enddo
do iorder=1,nord
   progress_work=0
   iflag=K-iorder+1
   second=K
   do while(iflag.gt.0)
      progress_work=progress_work+1
      if(mod(progress_work,32).eq.0) call write_decode_progress(progress_generation)
      if(iorder.eq.nord .and. npre1.eq.0) then
         iend=iflag
      else
         iend=1
      endif
      masked=btest(apmaskr(iflag),0)
      if(iorder.eq.2) then
         masked=masked.or.btest(apmaskr(second),0)
      endif
      if(.not.masked) then
         base_errors=ieor(e20w,rp(iflag))
         d1=absrx(iflag)
         if(iorder.eq.2) then
            base_errors=ieor(base_errors,rp(second))
            d1=d1+absrx(second)
         endif
         do byte=1,nplanes
            prefix(byte)=int(ibits(base_errors,8*(byte-1),8)-128_int64,1)
         enddo
         do high=iflag,iend,-lanes
            low=max(1,high-lanes+1)
            counts=2
            do byte=1,nplanes
               ! Plain bit arithmetic vectorizes on baseline x86-64, which has no popcount.
               bitdiff=ieor(prefix(byte),plane(low:low+lanes-1,byte))
               ! Bias the packed two-bit counts (0 to 170) into the signed byte range.
               bitdiff=ieor(bitdiff,sign_bit)-iand(shiftr(bitdiff,1),85_1)
               bitdiff=ieor(bitdiff,sign_bit)
               bitdiff=iand(bitdiff,51_1)+iand(shiftr(bitdiff,2),51_1)
               counts=counts+iand(bitdiff+shiftr(bitdiff,4),15_1)
            enddo
            ! The screen charges one for the base pattern even when it flips two bits.
            if(high.eq.iflag) counts(high-low+1)=int(popcnt(base_errors)+1,1)
            if(minval(counts).gt.ntheta) cycle
            do n1=high,max(iend,low),-1
               if(counts(n1-low+1).gt.ntheta.or.btest(apmaskr(n1),0)) cycle
               if(ndeep.le.3) then
                  ce=ieor(c0,int(ibits(cols((iflag-1)/64+1,:),mod(iflag-1,64),1),1))
                  if(n1.ne.iflag) ce=ieor(ce,int(ibits(cols((n1-1)/64+1,:),mod(n1-1,64),1),1))
               else
                  ce=ieor(c0,g2(:,iflag))
                  if(iorder.eq.2) ce=ieor(ce,g2(:,second))
                  if(n1.ne.iflag) ce=ieor(ce,g2(:,n1))
               endif
               nxor=ieor(ce,hdec)
               if(.not.systematic) then
                  dd=sum(nxor*absrx)
               elseif(n1.eq.iflag) then
                  dd=d1+sum(nxor(K+1:N)*absrx(K+1:N))
               else
                  dd=d1+absrx(n1)+sum(nxor(K+1:N)*absrx(K+1:N))
               endif
               if(dd.lt.dmin) then
                  dmin=dd
                  cw=ce
                  nhardmin=sum(nxor)
               endif
            enddo
         enddo
      endif
      call next_positions(iorder,iflag,second)
   enddo
enddo

lfast=npre2.eq.1 .and. .not.slow_pairs
packed_used=lfast
if(lfast) then
! Prepend in reverse pair order to preserve the legacy chains. Both depths
! store two seven-bit row numbers. The deep table also carries the three
! key bits omitted from its bucket index. The rows identify the link slot.
   call report_packed_pass(.true.)
   if(ntau.gt.NHEADBITS) then
      if(.not.allocated(ws%neighbors)) allocate(ws%neighbors)
      ws%neighbors%low=0
      ws%neighbors%middle=0
      ws%neighbors%high=0
      ws%neighbors%head=0
   else
      ws%head=0
   endif
   e20=int(iand(e20w,int(2**ntau-1,int64)))
   ws%ckey=int(iand(rp,int(2**ntau-1,int64)))
   canonical=.false.
   prefix_rows=0
   if(nord.eq.1) then
      ! All three decompositions reach the same probe unless a mask or
      ! overlap stops a chain, or consecutive steps share a probe cursor.
      ! Overlap cancels the step row, leaving one row within a bit of e20.
      shared_cursor=any(ieor(ws%ckey(2:K),ws%ckey(1:K-1)).eq.flip(NHEADBITS))
      canonical=.not.shared_cursor.and..not.any(btest(apmaskr(:K),0))
      if(canonical) canonical=all(popcnt(ieor(e20,ws%ckey)).gt.1)
      if(canonical) then
         saved_heads(:,1)=0
      else
         scored_triples=0_int64
         if(.not.shared_cursor) then
            do i=1,K
               if(.not.btest(apmaskr(i),0)) exit
               prefix_rows=i
            enddo
         endif
      endif
   endif
   do i1=2,K
      if(mod(i1,8).eq.0) call write_decode_progress(progress_generation)
      if(i1.le.prefix_rows) cycle
      ekey=ws%ckey(i1)
      if(canonical) then
         ! Snapshot before inserting row i1. Descending traversal then
         ! scores each triple exactly once, at its largest row.
         saved_heads(:,i1)=ws%head(ieor(ieor(e20,ekey),flip))
         if(i1.eq.K) exit
      endif
      ! A masked pair ends the walk. Without cursor reuse, clearing
      ! its head also hides exactly the older links it would block.
      do i2=1,prefix_rows
         ws%head(ieor(ekey,ws%ckey(i2)))=0
      enddo
      do i2=prefix_rows+1,i1-1
         ipat=ieor(ekey,ws%ckey(i2))
         ip=ior(shiftl(i1,7),i2)
         if(nord.eq.1) then
            ws%nxt(pair_offset(i1)+i2)=ws%head(ipat)
            ws%head(ipat)=int(ip,int16)
         else
            call mark_key(ws%neighbors,ipat)
            ibucket=shiftr(ipat,extra_bits)
            ws%nxt(pair_offset(i1)+i2)=ws%neighbors%head(ibucket)
            ws%neighbors%head(ibucket)=ior(shiftl(iand(ipat,extra_mask),14),ip)
         endif
      enddo
   enddo
   pending=0
   lastpat=-1
   inext=0
   iflag=K-nord+1
   second=K
   progress_work=0
   do while(iflag.gt.0)
      progress_work=progress_work+1
      if(mod(progress_work,32).eq.0) call write_decode_progress(progress_generation)
      masked=btest(apmaskr(iflag),0)
      ekey=ieor(e20,ws%ckey(iflag))
      if(nord.eq.2) then
         masked=masked.or.btest(apmaskr(second),0)
         ekey=ieor(ekey,ws%ckey(second))
      endif
      ! A masked step can advance only the next step's exact-key cursor.
      if(masked) then
         probes=shiftl(1,ntau)
         if(nord.eq.1) heads(NHEADBITS)=ws%head(ieor(ekey,flip(NHEADBITS)))
      elseif(nord.eq.2) then
         probes=matching_probes(ws%neighbors,ekey)
      else
         ! Gather exact and one-bit neighbors before walking nonempty chains.
         if(canonical) then
            heads=saved_heads(:,iflag)
         else
            heads=ws%head(ieor(ekey,flip))
         endif
         if(ekey.eq.lastpat) heads(0)=inext
         probes=0
         do probe=0,NHEADBITS
            probes=ior(probes,shiftl(min(heads(probe),1),probe))
         enddo
      endif
      if(.not.btest(probes,0)) lastpat=-1
      do while(probes.ne.0)
         i2=trailz(probes)
         probes=ibclr(probes,i2)
         ipat=ekey
         if(i2.gt.0) ipat=ieor(ipat,ishft(1,i2-1))
         if(nord.eq.1) then
            inext=heads(i2)
         elseif(lastpat.ne.ipat) then
            inext=ws%neighbors%head(shiftr(ipat,extra_bits))
         endif
         lastpat=ipat
         do
            ip=inext
            if(ip.eq.0) exit
            in1=ibits(ip,7,7)
            in2=iand(ip,127)
            inext=ws%nxt(pair_offset(in1)+in2)
            if(nord.eq.2.and.shiftr(ip,14).ne.iand(ipat,extra_mask)) cycle
            if(in1.eq.iflag.or.in2.eq.iflag) exit
            if(nord.eq.2) then
               if(in1.eq.second.or.in2.eq.second) exit
            endif
            if(btest(apmaskr(in1),0).or.btest(apmaskr(in2),0)) exit
            if(masked) exit
            if(nord.eq.1) then
               if(canonical) then
                  first_row=in2
                  middle_row=in1
                  last_row=iflag
               else
                  first_row=min(iflag,in2)
                  middle_row=max(in2,min(iflag,in1))
                  last_row=max(iflag,in1)
                  triple=triple_group(last_row)+pair_offset(middle_row)+first_row-1
                  word=ishft(triple,-6)
                  bit=iand(triple,63)
                  if(btest(scored_triples(word),bit)) cycle
                  scored_triples(word)=ibset(scored_triples(word),bit)
               endif
               if(short_score) then
                  pending=pending+1
                  rows(:,pending)=[iflag,in1,in2]
                  dd=absrx(first_row)+absrx(middle_row)+absrx(last_row)
                  if(i2.gt.0) dd=dd+absrx(K+i2)
                  distances(pending)=dd
                  tails(pending,:)=ieor(ieor(initial_mask,tail_mask(:,iflag)),ieor(tail_mask(:,in1),tail_mask(:,in2)))
                  if(pending.eq.batch_size) call score_batch()
                  cycle
               endif
            elseif(short_score) then
               deep_outer_tail=ieor(ieor(c0(deep_prefix_end+1:N),hdec(deep_prefix_end+1:N)), &
                    ieor(g2(deep_prefix_end+1:N,iflag),g2(deep_prefix_end+1:N,second)))
               dd=osd_short_deep_pair_distance(absrx,deep_outer_tail,g2(deep_prefix_end+1:N,in1), &
                    g2(deep_prefix_end+1:N,in2),iflag,second,in1,in2,i2,tail_errors)
               if(dd.lt.dmin) then
                  dmin=dd
                  cw=ieor(ieor(c0,g2(:,iflag)),ieor(g2(:,in1),g2(:,in2)))
                  cw=ieor(cw,g2(:,second))
                  nhardmin=4+merge(1,0,i2.gt.0)+tail_errors
               endif
               cycle
            endif
            ce=ieor(ieor(c0,g2(:,iflag)),ieor(g2(:,in1),g2(:,in2)))
            if(nord.eq.2) ce=ieor(ce,g2(:,second))
            nxor=ieor(ce,hdec)
            dd=sum(nxor*absrx)
            if( dd .lt. dmin ) then
               dmin=dd
               cw=ce
               nhardmin=sum(nxor)
            endif
         enddo
      enddo
      ! Only the last probe can share the next step's first key.
      if(lastpat.ne.ieor(ekey,shiftl(1,ntau-1))) lastpat=-1
      call next_positions(nord,iflag,second)
   enddo
   if(pending.gt.0) call score_batch()
   call report_packed_pass(.false.)
endif

if(npre2.eq.1 .and. .not.lfast) then
   allocate(indexes(5000,2), STAT = nAllocateStatus1)
   if (nAllocateStatus1 .ne. 0) STOP "Not enough memory"
   allocate(fp(0:525000), STAT = nAllocateStatus1)
   if (nAllocateStatus1 .ne. 0) STOP "Not enough memory"
   allocate(np(5000), STAT = nAllocateStatus1)
   if (nAllocateStatus1 .ne. 0) STOP "Not enough memory"
   reset=.true.
   ntotal=0
   do i1=K,1,-1
      if(mod(i1,8).eq.0) call write_decode_progress(progress_generation)
      do i2=i1-1,1,-1
         ntotal=ntotal+1
         mi(1:ntau)=ieor(g2(K+1:K+ntau,i1),g2(K+1:K+ntau,i2))
         call boxit91var(indexes,fp,np,reset,mi(1:ntau),ntau,ntotal,i1,i2)
      enddo
   enddo

   ncount2=0
   ntotal2=0
   reset=.true.
! Now run through again and do the second pre-processing rule
   misub(1:K-nord)=0
   misub(K-nord+1:K)=1
   iflag=K-nord+1
   progress_work=0
   do while(iflag .ge.0)
      progress_work=progress_work+1
      if(mod(progress_work,32).eq.0) call write_decode_progress(progress_generation)
      me=ieor(m0,misub)
      call mrbencode91var(me,ce,g2,N,K)
      e2sub=ieor(ce(K+1:N),hdec(K+1:N))
      do i2=0,ntau
         ntotal2=ntotal2+1
         ui=0 
         if(i2.gt.0) ui(i2)=1 
         r2pat=ieor(e2sub,ui)
778      continue 
            call fetchit91var(indexes,fp,np,reset,r2pat(1:ntau),ntau,in1,in2,nthr)
            if(in1.gt.0.and.in2.gt.0) then
               ncount2=ncount2+1
               mi=misub               
               mi(in1)=1
               mi(in2)=1
               if(sum(mi).lt.nord+npre1+npre2.or.any(iand(apmaskr(1:K),mi).eq.1)) cycle
               me=ieor(m0,mi)
               call mrbencode91var(me,ce,g2,N,K)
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
      call nextpat91var(misub,K,nord,iflag)
   enddo
   deallocate (indexes, STAT = nDeAllocateStatus1)
   if (nDeAllocateStatus1.ne.0) print *, 'failed to release memory'
   deallocate (fp, STAT = nDeAllocateStatus1)
   if (nDeAllocateStatus1.ne.0) print *, 'failed to release memory'
   deallocate (np, STAT = nDeAllocateStatus1)
   if (nDeAllocateStatus1.ne.0) print *, 'failed to release memory'
endif

998 continue
! Re-order the codeword to [message bits][parity bits] format. 
cw(indices)=cw
decoded=cw(1:K) 
call chkcrc14a(decoded,nbadcrc)
message77=decoded(1:77)
! The caller rejects a negative count. -0 is not negative, so use at least 1.
if(nbadcrc.eq.1) nhardmin=-max(1,nhardmin)

return
contains

! Fold each lane in column order, then apply strict improvements in traversal order.
subroutine score_batch()
   implicit none
   integer :: col,lane,j,row
   if(pending.lt.batch_size) then
      tails(pending+1:,:)=0
      distances(pending+1:)=0
   endif
   do j=1,3
      do col=prefix_end+1+25*(j-1),min(N,prefix_end+25*j)
         distances=distances+absrx(col)*iand(tails(:,j),1)
         tails(:,j)=shiftr(tails(:,j),1)
      enddo
   enddo
   do lane=1,pending
      if(distances(lane).lt.dmin) then
         dmin=distances(lane)
         cw=c0
         do j=1,3
            row=rows(j,lane)
            cw=ieor(cw,int(ibits(cols((row-1)/64+1,:),mod(row-1,64),1),1))
         enddo
         nhardmin=count(cw.ne.hdec)
      endif
   enddo
   pending=0
end subroutine score_batch
end subroutine osd174_91var_core

! Match nextpat91var's descending order, including the order of equal-distance winners.
pure subroutine next_positions(order,first,second)
   implicit none
   integer, intent(in) :: order
   integer, intent(inout) :: first,second

   if(order.eq.2.and.second.gt.first+1) then
      second=second-1
   else
      first=first-1
      second=K
   endif
end subroutine next_positions

! Project the low 18 bits onto three fields. Each word indexes one
! field with the other two fixed. The chain checks the full 19-bit key.
pure subroutine mark_key(table,key)
   implicit none
   type(pair_neighborhood), intent(inout) :: table
   integer, intent(in) :: key
   integer a,b,c

   a=ibits(key,0,6)
   b=ibits(key,6,6)
   c=ibits(key,12,6)
   table%low(b+64*c)=ibset(table%low(b+64*c),a)
   table%middle(a+64*c)=ibset(table%middle(a+64*c),b)
   table%high(a+64*b)=ibset(table%high(a+64*b),c)
end subroutine mark_key

pure integer function matching_probes(table,key) result(probes)
   implicit none
   type(pair_neighborhood), intent(in) :: table
   integer, intent(in) :: key
   integer a,b,c,i,j,delta,field(3)
   ! Each mask includes the field value and its six one-bit neighbors.
   integer(int64), parameter :: self(0:63)=[(shiftl(1_int64,i),i=0,63)]
   integer(int64), parameter :: near(0:63)=[(self(i)+self(ieor(i,1))+self(ieor(i,2))+self(ieor(i,4))+ &
        self(ieor(i,8))+self(ieor(i,16))+self(ieor(i,32)),i=0,63)]
   integer(int64) hits(3),word

   a=ibits(key,0,6)
   b=ibits(key,6,6)
   c=ibits(key,12,6)
   hits(1)=iand(table%low(b+64*c),near(a))
   hits(2)=iand(table%middle(a+64*c),near(b))
   hits(3)=iand(table%high(a+64*b),near(c))
   probes=0
   if(ior(hits(1),ior(hits(2),hits(3))).eq.0) return
   field=[a,b,c]
   do i=1,3
      word=hits(i)
      do while(word.ne.0)
         j=trailz(word)
         word=ibclr(word,j)
         delta=ieor(j,field(i))
         if(delta.eq.0) then
            ! Bit 19 lies outside the projection, so either exact projection can match.
            probes=ibset(ibset(probes,0),19)
         else
            probes=ibset(probes,6*(i-1)+trailz(delta)+1)
         endif
      enddo
   enddo
end function matching_probes

end module osd174_91var_mod

subroutine mrbencode91var(me,codeword,g2,N,K)
integer*1 me(K),codeword(N),g2(N,K)
! fast encoding for low-weight test patterns
  codeword=0
  do i=1,K
    if( me(i) .eq. 1 ) then
      codeword=ieor(codeword,g2(1:N,i))
    endif
  enddo
return
end subroutine mrbencode91var

subroutine nextpat91var(mi,k,iorder,iflag)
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
end subroutine nextpat91var

subroutine boxit91var(indexes,fp,np,reset,e2,ntau,npindex,i1,i2)
  integer indexes(:,:),fp(0:),np(:)
  integer*1 e2(1:ntau)
  logical reset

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
end subroutine boxit91var

subroutine fetchit91var(indexes,fp,np,reset,e2,ntau,i1,i2,nthr)
  integer indexes(:,:),fp(0:),np(:)
  integer lastpat(24),inext(24)
  integer*1 e2(1:ntau)
  logical reset
  save lastpat,inext

  if(reset) then
    lastpat(nthr)=-1
    reset=.false.
  endif

  ipat=0
  do i=1,ntau
    if(e2(i).eq.1) then
      ipat=ipat+ishft(1,ntau-i)
    endif
  enddo
  index=fp(ipat)

  if(lastpat(nthr).ne.ipat .and. index.gt.0) then ! return first set of indices
     i1=indexes(index,1)
     i2=indexes(index,2)
     inext(nthr)=np(index)
  elseif(lastpat(nthr).eq.ipat .and. inext(nthr).gt.0) then
     i1=indexes(inext(nthr),1)
     i2=indexes(inext(nthr),2)
     inext(nthr)=np(inext(nthr))
  else
     i1=-1
     i2=-1
     inext(nthr)=-1
  endif
  lastpat(nthr)=ipat

  return
end subroutine fetchit91var
