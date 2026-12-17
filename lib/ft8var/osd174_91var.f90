module osd174_91var_mod
  private
  public :: osd_pair_workspace, osd174_91var, osd174_91var_core

  integer, parameter :: N=174, K=91, M=N-K
  integer, parameter :: NPAIR=K*(K-1)/2, NHEADBITS=14

  type :: osd_pair_workspace
     integer :: ckey(K),pkey(NPAIR),head(0:2**NHEADBITS-1)
     integer :: nxt(NPAIR),pi1(NPAIR),pi2(NPAIR)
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
use ldpc_174_91_generator, only : gen=>ldpc_174_91_systematic
use decode_completion_module, only : write_decode_progress,report_packed_pass
integer*1 apmask(N),apmaskr(N)
integer*1 g2(N,K)
integer*1 temp(K),m0(K),me(K),mi(K),misub(K),e2sub(N-K),e2(N-K),ui(N-K)
integer*1 r2pat(N-K)
integer indices(N),nxor(N)
integer*1 cw(N),ce(N),c0(N),hdec(N)
integer*1 decoded(K)
integer*1 message77(77)
integer indx(N),progress_work
integer, intent(in) :: progress_generation
logical, intent(in) :: slow_pairs
logical, intent(out) :: packed_used
type(osd_pair_workspace), intent(inout) :: ws
real llr(N),rx(N),absrx(N)
logical reset
integer e20,ekey,key_mask,bucket_mask
logical lfast,systematic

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

npre1=0; npre2=0; d1=0.

rx=llr
apmaskr=apmask

! Hard decisions on the received word.
hdec=0            
where(rx .ge. 0) hdec=1

! Use magnitude of received symbols as a measure of reliability.
absrx=abs(rx) 
call indexx(absrx,N,indx)  

! Re-order the columns of the generator matrix in order of decreasing reliability.
! The matrix is held transposed, g2(column,row), so the row operations of the
! elimination below run over contiguous bytes.
do i=1,N
  g2(i,1:K)=gen(1:K,indx(N+1-i))
  indices(i)=indx(N+1-i)
enddo

! Do gaussian elimination to create a generator matrix with the most reliable
! received bits in positions 1:K in order of decreasing reliability (more or less). 
systematic=.true.
pivot_rows: do id=1,K
  do icol=id,K+20  ! The 20 is ad hoc - beware
    if( g2(icol,id) .eq. 1 ) then
      if( icol .ne. id ) then ! reorder column
        temp(1:K)=g2(id,1:K)
        g2(id,1:K)=g2(icol,1:K)
        g2(icol,1:K)=temp(1:K)
        itmp=indices(id)
        indices(id)=indices(icol)
        indices(icol)=itmp
      endif
      do ii=1,K
        if( ii .ne. id .and. g2(id,ii) .eq. 1 ) then
          do j=1,N
            g2(j,ii)=ieor(g2(j,ii),g2(j,id))
          enddo
        endif
      enddo
      cycle pivot_rows
    endif
  enddo
  systematic=.false.
enddo pivot_rows

! The hard decisions for the K MRB bits define the order 0 message, m0. 
! Encode m0 using the modified generator matrix to find the "order 0" codeword. 
! Flip various combinations of bits in m0 and re-encode to generate a list of
! codewords. Return the member of the list that has the smallest Euclidean
! distance to the received word. 

hdec=hdec(indices)   ! hard decisions from received symbols
m0=hdec(1:K)         ! zero'th order message
absrx=absrx(indices) 
rx=rx(indices)       
apmaskr=apmaskr(indices)

call mrbencode91var(m0,c0,g2,N,K)
nxor=ieor(c0,hdec)
nhardmin=sum(nxor)
dmin=sum(nxor*absrx)

cw=c0
ntotal=0
nrejected=0

if(ndeep.eq.0) goto 998  ! norder=0
if(ndeep.gt.5) ndeep=5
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
   ntheta=12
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
   npre2=0
   nt=40
   ntheta=12
   ntau=19
elseif(ndeep.eq.5) then
   nord=2
   npre1=1
   npre2=1
   nt=40
   ntheta=12
   ntau=19
endif

do iorder=1,nord
   progress_work=0
   misub(1:K-iorder)=0
   misub(K-iorder+1:K)=1
   iflag=K-iorder+1
   do while(iflag .ge.0)
      progress_work=progress_work+1
      if(mod(progress_work,32).eq.0) call write_decode_progress(progress_generation)
      if(iorder.eq.nord .and. npre1.eq.0) then
         iend=iflag
      else
         iend=1
      endif
      do n1=iflag,iend,-1
         mi=misub
         mi(n1)=1
         if(any(iand(apmaskr(1:K),mi).eq.1)) cycle
         ntotal=ntotal+1
         me=ieor(m0,mi)
! The code is linear, so the codeword of me=m0+mi is c0 plus the few columns of
! g2 that mi selects.
         if(n1.eq.iflag) then
            call mrbencode91var(mi,ce,g2,N,K)
            ce=ieor(ce,c0)
            e2sub=ieor(ce(K+1:N),hdec(K+1:N))
            e2=e2sub
            nd1Kpt=sum(e2sub(1:nt))+1
            d1=sum(ieor(me(1:K),hdec(1:K))*absrx(1:K))
         else
            e2=ieor(e2sub,g2(K+1:N,n1))
            nd1Kpt=sum(e2(1:nt))+2
         endif
         if(nd1Kpt .le. ntheta) then
            if(n1.ne.iflag) then
               call mrbencode91var(mi,ce,g2,N,K)
               ce=ieor(ce,c0)
            endif
            nxor=ieor(ce,hdec)
            if(.not.systematic) then
               dd=sum(nxor*absrx)
            elseif(n1.eq.iflag) then
               dd=d1+sum(e2sub*absrx(K+1:N))
            else
               dd=d1+ieor(ce(n1),hdec(n1))*absrx(n1)+sum(e2*absrx(K+1:N))
            endif
            if( dd .lt. dmin ) then
               dmin=dd
               cw=ce
               nhardmin=sum(nxor)
               nd1Kptbest=nd1Kpt
            endif
         else 
            nrejected=nrejected+1
         endif
      enddo
! Get the next test error pattern, iflag will go negative
! when the last pattern with weight iorder has been generated.
      call nextpat91var(misub,k,iorder,iflag)
   enddo
enddo

lfast=npre2.eq.1 .and. .not.slow_pairs
packed_used=lfast
if(lfast) then
! Second pre-processing rule with a packed pair table.  The first ntau parity
! bits of a pair of columns are one integer key; the pairs sharing a key form a
! chain in the order boxit91var would have stored them, and the search below
! walks the chains the way fetchit91var does, including what it returns when the
! same key is looked up again straight after (lastpat, inext).  head is indexed
! by the low NHEADBITS bits of the key, so a chain may also hold pairs with
! other keys (ntau=19); the walk skips them, which keeps the order of the pairs
! that match.
   call report_packed_pass(.true.)
   do j=1,K
      ws%ckey(j)=0
      do i=1,ntau
         if(g2(K+i,j).eq.1) ws%ckey(j)=ibset(ws%ckey(j),ntau-i)
      enddo
   enddo
   ntotal=0
   do i1=K,1,-1
      if(mod(i1,8).eq.0) call write_decode_progress(progress_generation)
      do i2=i1-1,1,-1
         ntotal=ntotal+1
         ws%pkey(ntotal)=ieor(ws%ckey(i1),ws%ckey(i2))
         ws%pi1(ntotal)=i1
         ws%pi2(ntotal)=i2
      enddo
   enddo
   bucket_mask=2**min(ntau,NHEADBITS)-1
   ws%head(0:bucket_mask)=0
   do n1=ntotal,1,-1
      ws%nxt(n1)=ws%head(iand(ws%pkey(n1),bucket_mask))
      ws%head(iand(ws%pkey(n1),bucket_mask))=n1
   enddo
   e20=0
   do i=1,ntau
      if(ieor(c0(K+i),hdec(K+i)).eq.1) e20=ibset(e20,ntau-i)
   enddo
   lastpat=-1
   inext=0
   misub(1:K-nord)=0
   misub(K-nord+1:K)=1
   iflag=K-nord+1
   progress_work=0
   do while(iflag.ge.0)
      progress_work=progress_work+1
      if(mod(progress_work,32).eq.0) call write_decode_progress(progress_generation)
      ekey=e20
      do j=1,K
         key_mask=merge(not(0),0,misub(j).eq.1)
         ekey=ieor(ekey,iand(ws%ckey(j),key_mask))
      enddo
      do i2=0,ntau
         ipat=ekey
         if(i2.gt.0) ipat=ieor(ipat,ishft(1,ntau-i2))
         do
            ip=inext
            if(lastpat.ne.ipat) ip=ws%head(iand(ipat,bucket_mask))
            do while(ip.gt.0)
               if(ws%pkey(ip).eq.ipat) exit
               ip=ws%nxt(ip)
            enddo
            if(ip.gt.0) then
               in1=ws%pi1(ip)
               in2=ws%pi2(ip)
               inext=ws%nxt(ip)
            else
               in1=-1
               in2=-1
               inext=0
            endif
            lastpat=ipat
            if(in1.le.0 .or. in2.le.0) exit
            mi=misub
            mi(in1)=1
            mi(in2)=1
            if(sum(mi).lt.nord+npre1+npre2.or.any(iand(apmaskr(1:K),mi).eq.1)) exit
            call mrbencode91var(mi,ce,g2,N,K)
            ce=ieor(ce,c0)
            nxor=ieor(ce,hdec)
            dd=sum(nxor*absrx)
            if( dd .lt. dmin ) then
               dmin=dd
               cw=ce
               nhardmin=sum(nxor)
            endif
         enddo
      enddo
      call nextpat91var(misub,K,nord,iflag)
   enddo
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
hdec(indices)=hdec
decoded=cw(1:K) 
call chkcrc14a(decoded,nbadcrc)
message77=decoded(1:77)
if(nbadcrc.eq.1) nhardmin=-nhardmin

return
end subroutine osd174_91var_core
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
