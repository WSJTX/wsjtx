subroutine osdwspr(ss,apmask,ndeep,cw,nhardmin,dmin,head)
!
! Ordered-statistics decoder for WSPR (N=162, K=50).
! Columns of the generator matrix (K=50 rows) fit in a single 64-bit word,
! codewords (N=162) fit in three 64-bit words, and parity (N-K=112) fits in two.
!
   use iso_fortran_env, only: int64
   use, intrinsic :: ieee_arithmetic, only: ieee_is_finite, ieee_value, ieee_quiet_nan
   implicit none

   integer, parameter :: N=162, K=50
   integer, parameter :: NPAIR=K*(K-1)/2
   integer(int64), parameter :: gg(64) = [ &
        1_int64,1_int64,0_int64,1_int64,0_int64,1_int64,0_int64,0_int64, &
        1_int64,0_int64,0_int64,0_int64,1_int64,1_int64,0_int64,0_int64, &
        1_int64,0_int64,1_int64,0_int64,0_int64,1_int64,0_int64,1_int64, &
        1_int64,1_int64,0_int64,1_int64,1_int64,0_int64,0_int64,0_int64, &
        0_int64,1_int64,0_int64,0_int64,0_int64,0_int64,0_int64,0_int64, &
        1_int64,0_int64,0_int64,1_int64,1_int64,1_int64,1_int64,0_int64, &
        0_int64,0_int64,1_int64,0_int64,0_int64,1_int64,0_int64,0_int64, &
        1_int64,0_int64,1_int64,1_int64,1_int64,1_int64,1_int64,1_int64 ]
   integer :: ci,cc
   integer(int64), parameter :: gg_pad(-100:200) = [ &
        (0_int64, ci=-100,0), gg, (0_int64, ci=65,200) ]
   ! Compile-time column-packed generator matrix: bit (i-1) of gen_col(c) is gen(i,c).
   integer(int64), parameter :: gen_col(N) = [ &
        (sum([(shiftl(gg_pad(cc - 2*(ci-1)), ci-1), ci=1,K)]), cc=1,N) ]

   real, intent(in) :: ss(N)
   integer*1, intent(in) :: apmask(N)
   integer, intent(in) :: ndeep
   integer*1, intent(out) :: cw(N)
   integer, intent(out) :: nhardmin
   real, intent(out) :: dmin
   ! The caller reserves one int for each possible 16-bit key at depth 3
   ! and up (WSPR_OSD_BOX_INTS in wspr_decoder.h).
   integer, intent(inout) :: head(0:*)

   integer indices(N),indx(N)
   integer*1 hdec(N),apmaskr(N)
   real rx(N),absrx(N),d1,d1_1,d1_2,dd,dp
   integer(int64) cols(N),ctmp,delta,mk,block(0:63)
   integer(int64) row_w(3,K),p_w(2,K),c0_w(3),hdec_w(3),nxor0_w(3),cw_w(3)
   integer(int64) e20_w(2),e2sub_w(2),e2_w(2),nxor_sub(3),nxor_w(3)
   integer(int64) ce1(3),ce2(3),p1(2),p2(2),apmask_w,misub_w
   integer ckey(K),pkey(NPAIR),nxt(NPAIR),pi1(NPAIR),pi2(NPAIR)
   integer ndeep_eff,nord,npre1,npre2,nt,ntheta,ntau
   integer i,j,c,id,icol,itmp,iw,ib,n1,iend,i1,i2,i3,nd1Kpt
   integer e20,ekey,ekey1,ekey2,lastpat,inext,ntotal
   logical systematic

   rx=ss/127.0

! Hard decisions on the received word.
   hdec=0_1
   where(rx .ge. 0.0) hdec=1_1

! Use magnitude of received symbols as a measure of reliability.
   absrx=abs(rx)
   call indexx(absrx,N,indx)

! Re-order the columns of the generator matrix in order of decreasing reliability.
   do i=1,N
      indices(i)=indx(N+1-i)
      cols(i)=gen_col(indices(i))
   enddo

! Column-packed Gaussian elimination: each column has all K=50 rows in one int64.
   systematic=.true.
   pivot_rows: do id=1,K
      do icol=id,K+20  ! The 20 is ad hoc - beware
         if(btest(cols(icol),id-1)) then
            if(icol.ne.id) then
               ctmp=cols(id)
               cols(id)=cols(icol)
               cols(icol)=ctmp
               itmp=indices(id)
               indices(id)=indices(icol)
               indices(icol)=itmp
            endif
            delta=ibclr(cols(id),id-1)
            do c=1,N
               mk=-iand(shiftr(cols(c),id-1),1_int64)
               cols(c)=ieor(cols(c),iand(mk,delta))
            enddo
            cycle pivot_rows
         endif
      enddo
      systematic=.false.
   enddo pivot_rows

! Transpose column-packed cols(1:162) into row-major row_w(1:3,1:50).
   block(0:63)=cols(1:64)
   call transpose64(block)
   row_w(1,1:K)=block(0:K-1)

   block(0:63)=cols(65:128)
   call transpose64(block)
   row_w(2,1:K)=block(0:K-1)

   block(0:33)=cols(129:162)
   block(34:63)=0_int64
   call transpose64(block)
   row_w(3,1:K)=block(0:K-1)

! Extract parity rows p_w(1:2,1:K) covering columns K+1..N (51..162, 112 bits).
   do j=1,K
      p_w(1,j)=ior(shiftr(row_w(1,j),50),shiftl(row_w(2,j),14))
      p_w(2,j)=ior(shiftr(row_w(2,j),50),shiftl(row_w(3,j),14))
   enddo

   hdec=hdec(indices)
   absrx=absrx(indices)
   apmaskr=apmask(indices)

   apmask_w=0_int64
   do j=1,K
      if(iand(int(apmaskr(j)),1).eq.1) apmask_w=ibset(apmask_w,j-1)
   enddo

   hdec_w=0_int64
   do c=1,N
      if(hdec(c).ne.0_1) then
         iw=shiftr(c-1,6)+1
         hdec_w(iw)=ior(hdec_w(iw),shiftl(1_int64,iand(c-1,63)))
      endif
   enddo

! Encode order-0 codeword c0 = G * m0 where m0 = hdec(1:K).
   c0_w=0_int64
   do j=1,K
      if(hdec(j).ne.0_1) then
         c0_w(1)=ieor(c0_w(1),row_w(1,j))
         c0_w(2)=ieor(c0_w(2),row_w(2,j))
         c0_w(3)=ieor(c0_w(3),row_w(3,j))
      endif
   enddo

   nxor0_w=ieor(c0_w,hdec_w)
   ce1=0_int64
   ce2=0_int64
   nhardmin=pc64(nxor0_w(1))+pc64(nxor0_w(2))+pc64(nxor0_w(3))
   cw_w=c0_w
   if(.not.all(ieee_is_finite(absrx))) then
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
   dmin=dist162_full(nxor0_w,absrx)

   if(ndeep.le.0) goto 998
   ndeep_eff=min(ndeep,5)
   npre1=0
   npre2=0
   nt=66
   ntheta=16
   ntau=16
   if(ndeep_eff.eq.1) then
      nord=1
      npre1=0
      npre2=0
      nt=66
      ntheta=16
   elseif(ndeep_eff.eq.2) then
      nord=1
      npre1=1
      npre2=0
      nt=66
      ntheta=22
      ntau=16
   elseif(ndeep_eff.eq.3) then
      nord=1
      npre1=1
      npre2=1
      nt=66
      ntheta=22
      ntau=16
   elseif(ndeep_eff.eq.4) then
      nord=2
      npre1=1
      npre2=1
      nt=66
      ntheta=22
      ntau=16
   elseif(ndeep_eff.eq.5) then
      nord=3
      npre1=1
      npre2=1
      nt=66
      ntheta=22
      ntau=16
   else
      goto 998
   endif

! Order-0 parity mismatch e20_w (columns K+1..N = 51..162).
   e20_w(1)=ior(shiftr(nxor0_w(1),50),shiftl(nxor0_w(2),14))
   e20_w(2)=ior(shiftr(nxor0_w(2),50),shiftl(nxor0_w(3),14))

! First preprocessing rule: iorder = 1..nord (plus one extra bit n1 < iflag).
! Order 1
   iend=1
   if(nord.eq.1 .and. npre1.eq.0) iend=-1
   do i1=K,1,-1
      if(btest(apmask_w,i1-1)) cycle
      e2sub_w(1)=ieor(e20_w(1),p_w(1,i1))
      e2sub_w(2)=ieor(e20_w(2),p_w(2,i1))
      d1=absrx(i1)
      nd1Kpt=pc64(e2sub_w(1))+int(iand(e2sub_w(2),1_int64))+int(iand(shiftr(e2sub_w(2),1),1_int64))+1
      if(nd1Kpt.le.ntheta) then
         if(systematic) then
            dp=dist112_full(e2sub_w,absrx(K+1:N))
            dd=d1+dp
            if(dd.lt.dmin) then
               dmin=dd
               cw_w=ieor(c0_w,row_w(:,i1))
               nhardmin=1+pc64(e2sub_w(1))+pc64(e2sub_w(2))
            endif
         else
            nxor_w=ieor(nxor0_w,row_w(:,i1))
            dd=dist162_full(nxor_w,absrx)
            if(dd.lt.dmin) then
               dmin=dd
               cw_w=ieor(nxor_w,hdec_w)
               nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))
            endif
         endif
      endif
      if(iend.eq.1) then
         if(.not.systematic) nxor_sub=ieor(nxor0_w,row_w(:,i1))
         do n1=i1-1,1,-1
            if(btest(apmask_w,n1-1)) cycle
            e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
            e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
            nd1Kpt=pc64(e2_w(1))+int(iand(e2_w(2),1_int64))+int(iand(shiftr(e2_w(2),1),1_int64))+2
            if(nd1Kpt.le.ntheta) then
               if(systematic) then
                  dp=dist112_full(e2_w,absrx(K+1:N))
                  dd=(d1+absrx(n1))+dp
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(ieor(c0_w,row_w(:,i1)),row_w(:,n1))
                     nhardmin=2+pc64(e2_w(1))+pc64(e2_w(2))
                  endif
               else
                  nxor_w=ieor(nxor_sub,row_w(:,n1))
                  dd=dist162_full(nxor_w,absrx)
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(nxor_w,hdec_w)
                     nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))
                  endif
               endif
            endif
         enddo
      endif
   enddo

! Order 2
   if(nord.ge.2) then
      do i1=K-1,1,-1
         if(btest(apmask_w,i1-1)) cycle
         p1(1)=ieor(e20_w(1),p_w(1,i1))
         p1(2)=ieor(e20_w(2),p_w(2,i1))
         d1_1=absrx(i1)
         if(.not.systematic) ce1=ieor(nxor0_w,row_w(:,i1))
         do i2=K,i1+1,-1
            if(btest(apmask_w,i2-1)) cycle
            e2sub_w(1)=ieor(p1(1),p_w(1,i2))
            e2sub_w(2)=ieor(p1(2),p_w(2,i2))
            d1=d1_1+absrx(i2)
            nd1Kpt=pc64(e2sub_w(1))+int(iand(e2sub_w(2),1_int64))+int(iand(shiftr(e2sub_w(2),1),1_int64))+1
            if(nd1Kpt.le.ntheta) then
               if(systematic) then
                  dp=dist112_full(e2sub_w,absrx(K+1:N))
                  dd=d1+dp
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2))
                     nhardmin=2+pc64(e2sub_w(1))+pc64(e2sub_w(2))
                  endif
               else
                  nxor_w=ieor(ce1,row_w(:,i2))
                  dd=dist162_full(nxor_w,absrx)
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(nxor_w,hdec_w)
                     nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))
                  endif
               endif
            endif
            if(.not.systematic) nxor_sub=ieor(ce1,row_w(:,i2))
            do n1=i1-1,1,-1
               if(btest(apmask_w,n1-1)) cycle
               e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
               e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
               nd1Kpt=pc64(e2_w(1))+int(iand(e2_w(2),1_int64))+int(iand(shiftr(e2_w(2),1),1_int64))+2
               if(nd1Kpt.le.ntheta) then
                  if(systematic) then
                     dp=dist112_full(e2_w,absrx(K+1:N))
                     dd=(d1+absrx(n1))+dp
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,n1))
                        nhardmin=3+pc64(e2_w(1))+pc64(e2_w(2))
                     endif
                  else
                     nxor_w=ieor(nxor_sub,row_w(:,n1))
                     dd=dist162_full(nxor_w,absrx)
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(nxor_w,hdec_w)
                        nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))
                     endif
                  endif
               endif
            enddo
         enddo
      enddo
   endif

! Order 3
   if(nord.ge.3) then
      do i1=K-2,1,-1
         if(btest(apmask_w,i1-1)) cycle
         p1(1)=ieor(e20_w(1),p_w(1,i1))
         p1(2)=ieor(e20_w(2),p_w(2,i1))
         d1_1=absrx(i1)
         if(.not.systematic) ce1=ieor(nxor0_w,row_w(:,i1))
         do i2=K-1,i1+1,-1
            if(btest(apmask_w,i2-1)) cycle
            p2(1)=ieor(p1(1),p_w(1,i2))
            p2(2)=ieor(p1(2),p_w(2,i2))
            d1_2=d1_1+absrx(i2)
            if(.not.systematic) ce2=ieor(ce1,row_w(:,i2))
            do i3=K,i2+1,-1
               if(btest(apmask_w,i3-1)) cycle
               e2sub_w(1)=ieor(p2(1),p_w(1,i3))
               e2sub_w(2)=ieor(p2(2),p_w(2,i3))
               d1=d1_2+absrx(i3)
               nd1Kpt=pc64(e2sub_w(1))+int(iand(e2sub_w(2),1_int64))+int(iand(shiftr(e2sub_w(2),1),1_int64))+1
               if(nd1Kpt.le.ntheta) then
                  if(systematic) then
                     dp=dist112_full(e2sub_w,absrx(K+1:N))
                     dd=d1+dp
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,i3))
                        nhardmin=3+pc64(e2sub_w(1))+pc64(e2sub_w(2))
                     endif
                  else
                     nxor_w=ieor(ce2,row_w(:,i3))
                     dd=dist162_full(nxor_w,absrx)
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(nxor_w,hdec_w)
                        nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))
                     endif
                  endif
               endif
               if(.not.systematic) nxor_sub=ieor(ce2,row_w(:,i3))
               do n1=i1-1,1,-1
                  if(btest(apmask_w,n1-1)) cycle
                  e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
                  e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                  nd1Kpt=pc64(e2_w(1))+int(iand(e2_w(2),1_int64))+int(iand(shiftr(e2_w(2),1),1_int64))+2
                  if(nd1Kpt.le.ntheta) then
                     if(systematic) then
                        dp=dist112_full(e2_w,absrx(K+1:N))
                        dd=(d1+absrx(n1))+dp
                        if(dd.lt.dmin) then
                           dmin=dd
                           cw_w=ieor(ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,i3)),row_w(:,n1))
                           nhardmin=4+pc64(e2_w(1))+pc64(e2_w(2))
                        endif
                     else
                        nxor_w=ieor(nxor_sub,row_w(:,n1))
                        dd=dist162_full(nxor_w,absrx)
                        if(dd.lt.dmin) then
                           dmin=dd
                           cw_w=ieor(nxor_w,hdec_w)
                           nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))
                        endif
                     endif
                  endif
               enddo
            enddo
         enddo
      enddo
   endif

! Second preprocessing rule: 16-bit pair bucket lookup.
   if(npre2.eq.1) then
      do j=1,K
         ckey(j)=rev16(int(iand(p_w(1,j),65535_int64)))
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
      e20=rev16(int(iand(e20_w(1),65535_int64)))

      lastpat=-1
      inext=0
      if(nord.eq.1) then
         do i1=K,1,-1
            ekey=ieor(e20,ckey(i1))
            misub_w=ibset(0_int64,i1-1)
            nxor_sub=ieor(nxor0_w,row_w(:,i1))
            call probe_buckets(ekey,misub_w,nxor_sub)
         enddo
      elseif(nord.eq.2) then
         do i1=K-1,1,-1
            ekey1=ieor(e20,ckey(i1))
            ce1=ieor(nxor0_w,row_w(:,i1))
            do i2=K,i1+1,-1
               ekey=ieor(ekey1,ckey(i2))
               misub_w=ior(ibset(0_int64,i1-1),ibset(0_int64,i2-1))
               nxor_sub=ieor(ce1,row_w(:,i2))
               call probe_buckets(ekey,misub_w,nxor_sub)
            enddo
         enddo
      elseif(nord.eq.3) then
         do i1=K-2,1,-1
            ekey1=ieor(e20,ckey(i1))
            do i2=K-1,i1+1,-1
               ekey2=ieor(ekey1,ckey(i2))
               do i3=K,i2+1,-1
                  ekey=ieor(ekey2,ckey(i3))
                  ! Defer building nxor_sub until at least one bucket is non-empty.
                  call probe_buckets_ord3(ekey,i1,i2,i3)
               enddo
            enddo
         enddo
      endif
   endif

998 continue
! Unpack and re-order the codeword to as-received order.
   do c=1,N
      iw=shiftr(c-1,6)+1
      ib=iand(c-1,63)
      if(btest(cw_w(iw),ib)) then
         cw(indices(c))=1_1
      else
         cw(indices(c))=0_1
      endif
   enddo
   return

contains

   subroutine probe_buckets(ekey_in,misub_mask,base_nxor)
      integer, intent(in) :: ekey_in
      integer(int64), intent(in) :: misub_mask,base_nxor(3)
      integer :: kbit,pat,p,p1i,p2i
      integer(int64) :: nw(3)
      real :: cand_d

      do kbit=0,ntau
         pat=ekey_in
         if(kbit.gt.0) pat=ieor(pat,ishft(1,ntau-kbit))
         p=head(pat)
         if(p.eq.0) then
            lastpat=pat
            inext=0
            cycle
         endif
         do
            if(lastpat.ne.pat .and. p.gt.0) then
               p1i=pi1(p)
               p2i=pi2(p)
               inext=nxt(p)
            elseif(lastpat.eq.pat .and. inext.gt.0) then
               p1i=pi1(inext)
               p2i=pi2(inext)
               inext=nxt(inext)
            else
               lastpat=pat
               inext=0
               exit
            endif
            lastpat=pat
            if(btest(misub_mask,p1i-1) .or. btest(misub_mask,p2i-1) .or. &
               btest(apmask_w,p1i-1) .or. btest(apmask_w,p2i-1) .or. &
               iand(apmask_w,misub_mask).ne.0_int64) exit
            nw(1)=ieor(ieor(base_nxor(1),row_w(1,p1i)),row_w(1,p2i))
            nw(2)=ieor(ieor(base_nxor(2),row_w(2,p1i)),row_w(2,p2i))
            nw(3)=ieor(ieor(base_nxor(3),row_w(3,p1i)),row_w(3,p2i))
            cand_d=dist162_bounded(nw,absrx,dmin)
            if(cand_d.lt.dmin) then
               dmin=cand_d
               cw_w=ieor(nw,hdec_w)
               nhardmin=pc64(nw(1))+pc64(nw(2))+pc64(nw(3))
            endif
         enddo
      enddo
   end subroutine probe_buckets

   subroutine probe_buckets_ord3(ekey_in,a,b,c_idx)
      integer, intent(in) :: ekey_in,a,b,c_idx
      integer :: kbit,pat,p,p1i,p2i
      integer(int64) :: misub_mask,base_nxor(3),nw(3)
      logical :: have_base
      real :: cand_d

      have_base=.false.
      misub_mask=0_int64
      base_nxor=0_int64
      do kbit=0,ntau
         pat=ekey_in
         if(kbit.gt.0) pat=ieor(pat,ishft(1,ntau-kbit))
         p=head(pat)
         if(p.eq.0) then
            lastpat=pat
            inext=0
            cycle
         endif
         if(.not.have_base) then
            misub_mask=ior(ior(ibset(0_int64,a-1),ibset(0_int64,b-1)),ibset(0_int64,c_idx-1))
            base_nxor=ieor(ieor(ieor(nxor0_w,row_w(:,a)),row_w(:,b)),row_w(:,c_idx))
            have_base=.true.
         endif
         do
            if(lastpat.ne.pat .and. p.gt.0) then
               p1i=pi1(p)
               p2i=pi2(p)
               inext=nxt(p)
            elseif(lastpat.eq.pat .and. inext.gt.0) then
               p1i=pi1(inext)
               p2i=pi2(inext)
               inext=nxt(inext)
            else
               lastpat=pat
               inext=0
               exit
            endif
            lastpat=pat
            if(btest(misub_mask,p1i-1) .or. btest(misub_mask,p2i-1) .or. &
               btest(apmask_w,p1i-1) .or. btest(apmask_w,p2i-1) .or. &
               iand(apmask_w,misub_mask).ne.0_int64) exit
            nw(1)=ieor(ieor(base_nxor(1),row_w(1,p1i)),row_w(1,p2i))
            nw(2)=ieor(ieor(base_nxor(2),row_w(2,p1i)),row_w(2,p2i))
            nw(3)=ieor(ieor(base_nxor(3),row_w(3,p1i)),row_w(3,p2i))
            cand_d=dist162_bounded(nw,absrx,dmin)
            if(cand_d.lt.dmin) then
               dmin=cand_d
               cw_w=ieor(nw,hdec_w)
               nhardmin=pc64(nw(1))+pc64(nw(2))+pc64(nw(3))
            endif
         enddo
      enddo
   end subroutine probe_buckets_ord3

   pure integer function rev16(v)
      integer, intent(in) :: v
      integer :: x
      x=ior(ishft(iand(v,z'00FF'),8),ishft(iand(v,z'FF00'),-8))
      x=ior(ishft(iand(x,z'0F0F'),4),ishft(iand(x,z'F0F0'),-4))
      x=ior(ishft(iand(x,z'3333'),2),ishft(iand(x,z'CCCC'),-2))
      x=ior(ishft(iand(x,z'5555'),1),ishft(iand(x,z'AAAA'),-1))
      rev16=x
   end function rev16

   pure subroutine transpose64(blk)
      integer(int64), intent(inout) :: blk(0:63)
      integer(int64), parameter :: masks(6) = [ &
           int(z'00000000FFFFFFFF',int64), int(z'0000FFFF0000FFFF',int64), &
           int(z'00FF00FF00FF00FF',int64), int(z'0F0F0F0F0F0F0F0F',int64), &
           int(z'3333333333333333',int64), int(z'5555555555555555',int64) ]
      integer :: stage,width,first_i,ii
      integer(int64) :: exch
      !GCC$ unroll 6
      do stage=1,6
         width=ishft(64,-stage)
         do first_i=0,63,2*width
            do ii=first_i,first_i+width-1
               exch=iand(ieor(shiftr(blk(ii),width),blk(ii+width)),masks(stage))
               blk(ii)=ieor(blk(ii),shiftl(exch,width))
               blk(ii+width)=ieor(blk(ii+width),exch)
            enddo
         enddo
      enddo
   end subroutine transpose64

   pure integer function pc64(v)
      integer(int64), intent(in) :: v
      integer(int64) :: u,y
      ! Clear bit 63 before SWAR arithmetic so every intermediate stays in
      ! [0, 2^63 - 1] without signed int64 overflow under UBSan.
      u=ibclr(v,63)
      y=u-iand(shiftr(u,1),int(z'5555555555555555',int64))
      y=iand(y,int(z'3333333333333333',int64))+iand(shiftr(y,2),int(z'3333333333333333',int64))
      y=iand(y+shiftr(y,4),int(z'0F0F0F0F0F0F0F0F',int64))
      y=y+shiftr(y,8)
      y=y+shiftr(y,16)
      y=y+shiftr(y,32)
      pc64=int(iand(y,127_int64))+int(shiftr(v,63))
   end function pc64

   pure real function dist112_full(w,wabs)
      integer(int64), intent(in) :: w(2)
      real, intent(in) :: wabs(112)
      integer(int64) :: v
      integer :: tz
      real :: s
      s=0.0
      v=w(1)
      do while(v.ne.0_int64)
         tz=trailz(v)
         s=s+wabs(1+tz)
         v=ibclr(v,tz)
      enddo
      v=w(2)
      do while(v.ne.0_int64)
         tz=trailz(v)
         s=s+wabs(65+tz)
         v=ibclr(v,tz)
      enddo
      dist112_full=s
   end function dist112_full

   pure real function dist162_full(w,wabs)
      integer(int64), intent(in) :: w(3)
      real, intent(in) :: wabs(162)
      integer(int64) :: v
      integer :: word_i,base,tz
      real :: s
      s=0.0
      do word_i=1,3
         v=w(word_i)
         base=(word_i-1)*64+1
         do while(v.ne.0_int64)
            tz=trailz(v)
            s=s+wabs(base+tz)
            v=ibclr(v,tz)
         enddo
      enddo
      dist162_full=s
   end function dist162_full

   pure real function dist162_bounded(w,wabs,limit)
      integer(int64), intent(in) :: w(3)
      real, intent(in) :: wabs(162),limit
      integer(int64) :: v
      integer :: word_i,base,tz
      real :: s
      s=0.0
      do word_i=1,3
         v=w(word_i)
         base=(word_i-1)*64+1
         do while(v.ne.0_int64)
            tz=trailz(v)
            s=s+wabs(base+tz)
            v=ibclr(v,tz)
         enddo
         if(s.ge.limit) exit
      enddo
      dist162_bounded=s
   end function dist162_bounded

end subroutine osdwspr
