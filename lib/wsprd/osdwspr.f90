subroutine osdwspr(ss,apmask,ndeep,cw,nhardmin,dmin,head)
! 
use iso_c_binding
parameter (N=162, K=50, L=32)

!integer*1 p1(L),p2(L),p3(L),p4(L)
integer*1 gg(64)

real ss(N)
integer*1 apmask(N),apmaskr(N)
integer*1 gen(K,N)
integer*1 genmrb(K,N),g2(N,K)
integer*1 temp(K),m0(K),me(K),mi(K),misub(K),e2sub(N-K),e2(N-K)
integer indices(N),nxor(N)
integer*1 cw(N),ce(N),c0(N),hdec(N)
integer indx(N),ndeep,nhardmin
real rx(N),absrx(N),dmin
integer, parameter :: NPAIR=K*(K-1)/2
integer ckey(K),pkey(NPAIR),nxt(NPAIR),pi1(NPAIR),pi2(NPAIR)
! The caller reserves one int for each possible 16-bit key at depth 3
! and up (WSPR_OSD_BOX_INTS in wspr_decoder.h).
integer head(0:*)
integer e20,ekey,ipat,ip,lastpat,inext
logical first,systematic
data first/.true./
data gg/1,1,0,1,0,1,0,0,1,0,0,0,1,1,0,0,1,0,1,0,0,1,0,1,1,1,0,1,1,0,0,0, &
        0,1,0,0,0,0,0,0,1,0,0,1,1,1,1,0,0,0,1,0,0,1,0,0,1,0,1,1,1,1,1,1/

save first,gen

interface   ! ThreadSanitizer's view of the lock (lib/wsprd/wspr_tsan.c)
  subroutine wspr_tsan_acquire_generator() bind(C)
  end subroutine wspr_tsan_acquire_generator
  subroutine wspr_tsan_release_generator() bind(C)
  end subroutine wspr_tsan_release_generator
end interface

! Built with OpenMP (wsjt-codec), WSPR's decoder runs this on several threads
! at once (lib/wsprd/wspr_parallel.f90): the first fills the generator matrix,
! under a lock. Each thread provides its own bucket heads.
!$omp critical (osdwspr_generator)
call wspr_tsan_acquire_generator()
if( first ) then ! fill the generator matrix
  gen=0
  gen(1,1:2*L)=gg(1:2*L)
  do i=2,K
    gen(i,:)=cshift(gen(i-1,:),-2)
  enddo
  first=.false.
endif
call wspr_tsan_release_generator()
!$omp end critical (osdwspr_generator)

rx=ss/127.0
apmaskr=apmask

! Hard decisions on the received word.
hdec=0            
where(rx .ge. 0) hdec=1

! Use magnitude of received symbols as a measure of reliability.
absrx=abs(rx) 
call indexx(absrx,N,indx)  

! Re-order the columns of the generator matrix in order of decreasing reliability.
do i=1,N
  genmrb(1:K,i)=gen(1:K,indx(N+1-i))
  indices(i)=indx(N+1-i)
enddo

! Do gaussian elimination to create a generator matrix with the most reliable
! received bits in positions 1:K in order of decreasing reliability (more or less). 
systematic=.true.
pivot_rows: do id=1,K
  do icol=id,K+20  ! The 20 is ad hoc - beware
    if( genmrb(id,icol) .eq. 1 ) then
      if( icol .ne. id ) then ! reorder column
        temp(1:K)=genmrb(1:K,id)
        genmrb(1:K,id)=genmrb(1:K,icol)
        genmrb(1:K,icol)=temp(1:K) 
        itmp=indices(id)
        indices(id)=indices(icol)
        indices(icol)=itmp
      endif
      do ii=1,K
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

call mrbencode(m0,c0,g2,N,K)

nxor=ieor(c0,hdec)
nhardmin=sum(nxor)
dmin=sum(nxor*absrx)
cw=c0
ntotal=0
nrejected=0

if(ndeep.le.0) goto 998  ! norder=0
if(ndeep.gt.5) ndeep=5
if( ndeep.eq. 1) then
   nord=1
   npre1=0
   npre2=0
   nt=66
   ntheta=16
elseif(ndeep.eq.2) then
   nord=1
   npre1=1
   npre2=0
   nt=66
   ntheta=22
   ntau = 16
elseif(ndeep.eq.3) then
   nord=1
   npre1=1
   npre2=1
   nt=66
   ntheta=22
   ntau=16
elseif(ndeep.eq.4) then
   nord=2
   npre1=1
   npre2=1
   nt=66
   ntheta=22
   ntau=16
elseif(ndeep.eq.5) then
   nord=3
   npre1=1
   npre2=1
   nt=66
   ntheta=22
   ntau=16
else
   goto 998
endif

do iorder=1,nord
   misub(1:K-iorder)=0
   misub(K-iorder+1:K)=1
   iflag=K-iorder+1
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
         if(any(iand(apmaskr(1:K),mi).eq.1)) cycle
         ntotal=ntotal+1
         me=ieor(m0,mi)
         if(n1.eq.iflag) then
            call mrbencode(mi,ce,g2,N,K)
            ce=ieor(c0,ce)
            e2sub=ieor(ce(K+1:N),hdec(K+1:N))
            e2=e2sub
            nd1Kpt=sum(e2sub(1:nt))+1
            d1=sum(ieor(me(1:K),hdec(1:K))*absrx(1:K))
         else
            e2=ieor(e2sub,g2(K+1:N,n1))
            nd1Kpt=sum(e2(1:nt))+2
         endif
         if(nd1Kpt .le. ntheta) then
            call mrbencode(mi,ce,g2,N,K)
            ce=ieor(c0,ce)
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
      call nextpat(misub,k,iorder,iflag)
   enddo
enddo

if(npre2.eq.1) then
   do j=1,K
      ckey(j)=0
      do i=1,ntau
         if(g2(K+i,j).eq.1) ckey(j)=ibset(ckey(j),ntau-i)
      enddo
   enddo
   ntotal=0
   do i1=K,1,-1
      do i2=i1-1,1,-1
         ntotal=ntotal+1
         pkey(ntotal)=ieor(ckey(i1),ckey(i2))
         pi1(ntotal)=i1
         pi2(ntotal)=i2
      enddo
   enddo
   ! Reverse insertion preserves the original FIFO order within each bucket.
   head(0:2**ntau-1)=0
   do i=ntotal,1,-1
      nxt(i)=head(pkey(i))
      head(pkey(i))=i
   enddo
   e20=0
   do i=1,ntau
      if(ieor(c0(K+i),hdec(K+i)).eq.1) e20=ibset(e20,ntau-i)
   enddo

   ncount2=0
   ntotal2=0
   lastpat=-1
   inext=0
! Now run through again and do the second pre-processing rule
   misub(1:K-nord)=0
   misub(K-nord+1:K)=1
   iflag=K-nord+1
   do while(iflag .ge.0)
      ekey=e20
      do j=1,K
         if(misub(j).eq.1) ekey=ieor(ekey,ckey(j))
      enddo
      do i2=0,ntau
         ntotal2=ntotal2+1
         ipat=ekey
         if(i2.gt.0) ipat=ieor(ipat,ishft(1,ntau-i2))
778      continue 
            ip=head(ipat)
            ! Consecutive equal keys continue the previous bucket cursor.
            if(lastpat.ne.ipat .and. ip.gt.0) then
               in1=pi1(ip)
               in2=pi2(ip)
               inext=nxt(ip)
            elseif(lastpat.eq.ipat .and. inext.gt.0) then
               in1=pi1(inext)
               in2=pi2(inext)
               inext=nxt(inext)
            else
               in1=-1
               in2=-1
               inext=0
            endif
            lastpat=ipat
            if(in1.gt.0.and.in2.gt.0) then
               ncount2=ncount2+1
               mi=misub               
               mi(in1)=1
               mi(in2)=1
               if(sum(mi).lt.nord+npre1+npre2.or.any(iand(apmaskr(1:K),mi).eq.1)) cycle
               call mrbencode(mi,ce,g2,N,K)
               ce=ieor(c0,ce)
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
      call nextpat(misub,K,nord,iflag)
   enddo
endif

998 continue
! Re-order the codeword to as-received order.
cw(indices)=cw
hdec(indices)=hdec
return
end subroutine osdwspr

subroutine mrbencode(me,codeword,g2,N,K)
integer*1 me(K),codeword(N),g2(N,K)
! fast encoding for low-weight test patterns
  codeword=0
  do i=1,K
    if( me(i) .eq. 1 ) then
      codeword=ieor(codeword,g2(1:N,i))
    endif
  enddo
return
end subroutine mrbencode

subroutine nextpat(mi,k,iorder,iflag)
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
end subroutine nextpat
