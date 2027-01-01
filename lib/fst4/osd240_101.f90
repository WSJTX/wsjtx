module osd240_101_module
   use iso_fortran_env, only: int64
   use, intrinsic :: ieee_arithmetic, only: ieee_is_finite, ieee_value, ieee_quiet_nan
   use fst4_osd_workspace, only: fst4_osd_workspace_type
   implicit none
   private
   public :: osd240_101_owned
contains
subroutine osd240_101_owned(work,llr,k,apmask,ndeep,message101,cw,nhardmin,dmin)
!
! An ordered-statistics decoder for the (240,101) code.
! Message payload is 77 bits. Any or all of a 24-bit CRC can be
! used for detecting incorrect codewords. The remaining CRC bits are
! cascaded with the LDPC code for the purpose of improving the
! distance spectrum of the code.
!
! If p1 (0.le.p1.le.24) is the number of CRC24 bits that are
! to be used for bad codeword detection, then the argument k should
! be set to 77+p1.
!
! Valid values for k are in the range [77,101].
!
   type(fst4_osd_workspace_type), intent(inout), target :: work
   real, intent(in) :: llr(240)
   integer, intent(in) :: k,ndeep
   integer*1, intent(in) :: apmask(240)
   integer*1, intent(out) :: message101(101),cw(240)
   integer, intent(out) :: nhardmin
   real, intent(out) :: dmin

   integer, parameter :: N=240, KMAX=101, NPAIR_MAX=KMAX*(KMAX-1)/2
   character*24 c24
   integer*1, pointer, contiguous :: gen(:,:)
   integer*1 hdec(N),apmaskr(N),cw_tmp(N)
   integer indices(N),indx(N)
   real absrx(N),d1,d1_1,d1_2,d1_3,dd,dp
   integer(int64) cols(2,N),ctmp(2),delta(2),mk,block(0:63),bit
   integer(int64) row_w(4,KMAX),p_w(3,KMAX),c0_w(4),hdec_w(4),nxor0_w(4),cw_w(4)
   integer(int64) e20_w(3),e2sub_w(3),e2_w(3),nxor_sub(4),nxor_w(4)
   integer(int64) ce1(4),ce2(4),ce3(4),p1(3),p2(3),p3(3)
   integer(int64) apmask_w(2),nt_mask1,nt_mask2
   integer ckey(KMAX),pkey(NPAIR_MAX),nxt(NPAIR_MAX),pi1(NPAIR_MAX),pi2(NPAIR_MAX)
   integer i,j,r,c,id,icol,itmp,iw,ib,sb,npar,ncrc24,nbadcrc
   integer ndeep_eff,nord,npre1,npre2,nt,ntheta,ntau,iend,nd1kpt
   integer i1,i2,i3,i4,n1,ntotal,e20,ekey,ekey1,ekey2,ekey3,lastpat,inext,nbuckets
   logical systematic

   call work%ensure()
   if(.not.allocated(work%generator(k)%matrix)) then ! fill the generator matrix
!
! Create generator matrix for partial CRC cascaded with LDPC code.
! 
! Let p2=101-k and p1+p2=24. 
!
! The last p2 bits of the CRC24 are cascaded with the LDPC code.
! 
! The first p1=k-77 CRC24 bits will be used for error detection.
!
      allocate(work%generator(k)%matrix(k,N))
      gen=>work%generator(k)%matrix
      gen=0_1
      do i=1,k
         message101=0_1
         message101(i)=1_1
         if(i.le.77) then
            call get_crc24(message101,101,ncrc24)
            write(c24,'(b24.24)') ncrc24
            read(c24,'(24i1)') message101(78:101)
            message101(78:k)=0_1
         endif
         call encode240_101(message101,cw_tmp)
         gen(i,:)=cw_tmp
      enddo
   endif

   gen=>work%generator(k)%matrix

! Hard decisions on the received word.
   hdec=0_1
   where(llr .ge. 0.0) hdec=1_1

! Use magnitude of received symbols as a measure of reliability.
   absrx=abs(llr)
   call indexx(absrx,N,indx)

! Pack re-ordered generator columns into 2 x int64 words (rows 1..64, 65..k).
   cols=0_int64
   do c=1,N
      j=indx(N+1-c)
      indices(c)=j
      do r=1,min(64,k)
         if(gen(r,j).ne.0_1) cols(1,c)=ior(cols(1,c),shiftl(1_int64,r-1))
      enddo
      do r=65,k
         if(gen(r,j).ne.0_1) cols(2,c)=ior(cols(2,c),shiftl(1_int64,r-65))
      enddo
   enddo

! Column-packed Gaussian elimination.
   systematic=.true.
   pivot_rows: do id=1,k
      iw=shiftr(id-1,6)+1
      ib=iand(id-1,63)
      do icol=id,k+20  ! The 20 is ad hoc - beware
         if(btest(cols(iw,icol),ib)) then
            if(icol.ne.id) then
               ctmp=cols(:,id)
               cols(:,id)=cols(:,icol)
               cols(:,icol)=ctmp
               itmp=indices(id)
               indices(id)=indices(icol)
               indices(icol)=itmp
            endif
            delta=cols(:,id)
            delta(iw)=ibclr(delta(iw),ib)
            do c=1,N
               mk=-iand(shiftr(cols(iw,c),ib),1_int64)
               cols(1,c)=ieor(cols(1,c),iand(mk,delta(1)))
               cols(2,c)=ieor(cols(2,c),iand(mk,delta(2)))
            enddo
            cycle pivot_rows
         endif
      enddo
      systematic=.false.
   enddo pivot_rows

! Transpose column-packed cols(2,1:240) into row-major row_w(4,1:k).
   do iw=1,4
      c=(iw-1)*64
      ib=min(64,N-c)
      block(0:ib-1)=cols(1,c+1:c+ib)
      if(ib.lt.64) block(ib:63)=0_int64
      call transpose64(block)
      r=min(64,k)
      row_w(iw,1:r)=block(0:r-1)

      if(k.gt.64) then
         block(0:ib-1)=cols(2,c+1:c+ib)
         if(ib.lt.64) block(ib:63)=0_int64
         call transpose64(block)
         row_w(iw,65:k)=block(0:k-65)
      endif
   enddo

! Extract parity rows p_w(1:3,1:k) covering columns k+1..240 (k in [77,101] -> sb in [13,37]).
   npar=N-k
   sb=k-64
   do r=1,k
      p_w(1,r)=ior(shiftr(row_w(2,r),sb),shiftl(row_w(3,r),64-sb))
      p_w(2,r)=ior(shiftr(row_w(3,r),sb),shiftl(row_w(4,r),64-sb))
      p_w(3,r)=shiftr(row_w(4,r),sb)
   enddo

   hdec=hdec(indices)
   absrx=absrx(indices)
   apmaskr=apmask(indices)

   apmask_w=0_int64
   do r=1,min(64,k)
      if(iand(int(apmaskr(r)),1).eq.1) apmask_w(1)=ibset(apmask_w(1),r-1)
   enddo
   do r=65,k
      if(iand(int(apmaskr(r)),1).eq.1) apmask_w(2)=ibset(apmask_w(2),r-65)
   enddo

   hdec_w=0_int64
   do c=1,N
      if(hdec(c).ne.0_1) then
         iw=shiftr(c-1,6)+1
         bit=shiftl(1_int64,iand(c-1,63))
         hdec_w(iw)=ior(hdec_w(iw),bit)
      endif
   enddo

! Encode order-0 codeword c0 = G * m0 where m0 = hdec(1:k).
   c0_w=0_int64
   do r=1,k
      if(hdec(r).ne.0_1) then
         c0_w(1)=ieor(c0_w(1),row_w(1,r))
         c0_w(2)=ieor(c0_w(2),row_w(2,r))
         c0_w(3)=ieor(c0_w(3),row_w(3,r))
         c0_w(4)=ieor(c0_w(4),row_w(4,r))
      endif
   enddo

   nxor0_w=ieor(c0_w,hdec_w)
   nxor_sub=0_int64
   ce1=0_int64
   ce2=0_int64
   ce3=0_int64
   nhardmin=pc64(nxor0_w(1))+pc64(nxor0_w(2))+pc64(nxor0_w(3))+pc64(nxor0_w(4))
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
   dmin=dist240_full(nxor0_w,absrx)

   if(ndeep.le.0) goto 998
   ndeep_eff=min(ndeep,6)
   nord=0
   npre1=0
   npre2=0
   nt=40
   ntheta=12
   ntau=14
   if(ndeep_eff.eq.1) then
      nord=1
      npre1=0
      npre2=0
      nt=40
      ntheta=12
   elseif(ndeep_eff.eq.2) then
      nord=1
      npre1=1
      npre2=0
      nt=40
      ntheta=12
   elseif(ndeep_eff.eq.3) then
      nord=1
      npre1=1
      npre2=1
      nt=40
      ntheta=12
      ntau=14
   elseif(ndeep_eff.eq.4) then
      nord=2
      npre1=1
      npre2=1
      nt=40
      ntheta=12
      ntau=17
   elseif(ndeep_eff.eq.5) then
      nord=3
      npre1=1
      npre2=1
      nt=40
      ntheta=12
      ntau=15
   elseif(ndeep_eff.eq.6) then
      nord=4
      npre1=1
      npre2=1
      nt=95
      ntheta=12
      ntau=15
   endif

   if(nt.eq.40) then
      nt_mask1=shiftr(-1_int64,64-40)
      nt_mask2=0_int64
   else
      nt_mask1=-1_int64
      nt_mask2=shiftr(-1_int64,64-(nt-64))
   endif

   e20_w(1)=ior(shiftr(nxor0_w(2),sb),shiftl(nxor0_w(3),64-sb))
   e20_w(2)=ior(shiftr(nxor0_w(3),sb),shiftl(nxor0_w(4),64-sb))
   e20_w(3)=shiftr(nxor0_w(4),sb)

! First preprocessing rule: iorder = 1..nord (plus one extra bit n1 < iflag).
! Order 1
   iend=1
   if(nord.eq.1 .and. npre1.eq.0) iend=-1
   do i1=k,1,-1
      if(ap_blocked(i1)) cycle
      e2sub_w=ieor(e20_w,p_w(:,i1))
      d1=absrx(i1)
      nd1kpt=screen_weight(e2sub_w)+1
      if(nd1kpt.le.ntheta) then
         if(systematic) then
            dp=dist_par_full(e2sub_w,absrx(k+1:N),npar)
            dd=d1+dp
            if(dd.lt.dmin) then
               dmin=dd
               cw_w=ieor(c0_w,row_w(:,i1))
               nhardmin=1+pc64(e2sub_w(1))+pc64(e2sub_w(2))+pc64(e2sub_w(3))
            endif
         else
            nxor_w=ieor(nxor0_w,row_w(:,i1))
            dd=dist240_full(nxor_w,absrx)
            if(dd.lt.dmin) then
               dmin=dd
               cw_w=ieor(nxor_w,hdec_w)
               nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
            endif
         endif
      endif
      if(iend.eq.1) then
         if(.not.systematic) nxor_sub=ieor(nxor0_w,row_w(:,i1))
         do n1=i1-1,1,-1
            if(ap_blocked(n1)) cycle
            e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
            if(nt_mask2.ne.0_int64) then
               e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
               nd1kpt=pc64(e2_w(1))+pc64(iand(e2_w(2),nt_mask2))+2
            else
               nd1kpt=pc64(iand(e2_w(1),nt_mask1))+2
            endif
            if(nd1kpt.le.ntheta) then
               if(systematic) then
                  if(nt_mask2.eq.0_int64) e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                  e2_w(3)=ieor(e2sub_w(3),p_w(3,n1))
                  dp=dist_par_full(e2_w,absrx(k+1:N),npar)
                  dd=(d1+absrx(n1))+dp
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(ieor(c0_w,row_w(:,i1)),row_w(:,n1))
                     nhardmin=2+pc64(e2_w(1))+pc64(e2_w(2))+pc64(e2_w(3))
                  endif
               else
                  nxor_w=ieor(nxor_sub,row_w(:,n1))
                  dd=dist240_full(nxor_w,absrx)
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(nxor_w,hdec_w)
                     nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                  endif
               endif
            endif
         enddo
      endif
   enddo

! Order 2
   if(nord.ge.2) then
      do i1=k-1,1,-1
         if(ap_blocked(i1)) cycle
         p1=ieor(e20_w,p_w(:,i1))
         d1_1=absrx(i1)
         if(.not.systematic) ce1=ieor(nxor0_w,row_w(:,i1))
         do i2=k,i1+1,-1
            if(ap_blocked(i2)) cycle
            e2sub_w=ieor(p1,p_w(:,i2))
            d1=d1_1+absrx(i2)
            nd1kpt=screen_weight(e2sub_w)+1
            if(nd1kpt.le.ntheta) then
               if(systematic) then
                  dp=dist_par_full(e2sub_w,absrx(k+1:N),npar)
                  dd=d1+dp
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2))
                     nhardmin=2+pc64(e2sub_w(1))+pc64(e2sub_w(2))+pc64(e2sub_w(3))
                  endif
               else
                  nxor_w=ieor(ce1,row_w(:,i2))
                  dd=dist240_full(nxor_w,absrx)
                  if(dd.lt.dmin) then
                     dmin=dd
                     cw_w=ieor(nxor_w,hdec_w)
                     nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                  endif
               endif
            endif
            if(.not.systematic) nxor_sub=ieor(ce1,row_w(:,i2))
            do n1=i1-1,1,-1
               if(ap_blocked(n1)) cycle
               e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
               if(nt_mask2.ne.0_int64) then
                  e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                  nd1kpt=pc64(e2_w(1))+pc64(iand(e2_w(2),nt_mask2))+2
               else
                  nd1kpt=pc64(iand(e2_w(1),nt_mask1))+2
               endif
               if(nd1kpt.le.ntheta) then
                  if(systematic) then
                     if(nt_mask2.eq.0_int64) e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                     e2_w(3)=ieor(e2sub_w(3),p_w(3,n1))
                     dp=dist_par_full(e2_w,absrx(k+1:N),npar)
                     dd=(d1+absrx(n1))+dp
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,n1))
                        nhardmin=3+pc64(e2_w(1))+pc64(e2_w(2))+pc64(e2_w(3))
                     endif
                  else
                     nxor_w=ieor(nxor_sub,row_w(:,n1))
                     dd=dist240_full(nxor_w,absrx)
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(nxor_w,hdec_w)
                        nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                     endif
                  endif
               endif
            enddo
         enddo
      enddo
   endif

! Order 3
   if(nord.ge.3) then
      do i1=k-2,1,-1
         if(ap_blocked(i1)) cycle
         p1=ieor(e20_w,p_w(:,i1))
         d1_1=absrx(i1)
         if(.not.systematic) ce1=ieor(nxor0_w,row_w(:,i1))
         do i2=k-1,i1+1,-1
            if(ap_blocked(i2)) cycle
            p2=ieor(p1,p_w(:,i2))
            d1_2=d1_1+absrx(i2)
            if(.not.systematic) ce2=ieor(ce1,row_w(:,i2))
            do i3=k,i2+1,-1
               if(ap_blocked(i3)) cycle
               e2sub_w=ieor(p2,p_w(:,i3))
               d1=d1_2+absrx(i3)
               nd1kpt=screen_weight(e2sub_w)+1
               if(nd1kpt.le.ntheta) then
                  if(systematic) then
                     dp=dist_par_full(e2sub_w,absrx(k+1:N),npar)
                     dd=d1+dp
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,i3))
                        nhardmin=3+pc64(e2sub_w(1))+pc64(e2sub_w(2))+pc64(e2sub_w(3))
                     endif
                  else
                     nxor_w=ieor(ce2,row_w(:,i3))
                     dd=dist240_full(nxor_w,absrx)
                     if(dd.lt.dmin) then
                        dmin=dd
                        cw_w=ieor(nxor_w,hdec_w)
                        nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                     endif
                  endif
               endif
               if(.not.systematic) nxor_sub=ieor(ce2,row_w(:,i3))
               do n1=i1-1,1,-1
                  if(ap_blocked(n1)) cycle
                  e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
                  if(nt_mask2.ne.0_int64) then
                     e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                     nd1kpt=pc64(e2_w(1))+pc64(iand(e2_w(2),nt_mask2))+2
                  else
                     nd1kpt=pc64(iand(e2_w(1),nt_mask1))+2
                  endif
                  if(nd1kpt.le.ntheta) then
                     if(systematic) then
                        if(nt_mask2.eq.0_int64) e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                        e2_w(3)=ieor(e2sub_w(3),p_w(3,n1))
                        dp=dist_par_full(e2_w,absrx(k+1:N),npar)
                        dd=(d1+absrx(n1))+dp
                        if(dd.lt.dmin) then
                           dmin=dd
                           cw_w=ieor(ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,i3)),row_w(:,n1))
                           nhardmin=4+pc64(e2_w(1))+pc64(e2_w(2))+pc64(e2_w(3))
                        endif
                     else
                        nxor_w=ieor(nxor_sub,row_w(:,n1))
                        dd=dist240_full(nxor_w,absrx)
                        if(dd.lt.dmin) then
                           dmin=dd
                           cw_w=ieor(nxor_w,hdec_w)
                           nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                        endif
                     endif
                  endif
               enddo
            enddo
         enddo
      enddo
   endif

! Order 4
   if(nord.ge.4) then
      do i1=k-3,1,-1
         if(ap_blocked(i1)) cycle
         p1=ieor(e20_w,p_w(:,i1))
         d1_1=absrx(i1)
         if(.not.systematic) ce1=ieor(nxor0_w,row_w(:,i1))
         do i2=k-2,i1+1,-1
            if(ap_blocked(i2)) cycle
            p2=ieor(p1,p_w(:,i2))
            d1_2=d1_1+absrx(i2)
            if(.not.systematic) ce2=ieor(ce1,row_w(:,i2))
            do i3=k-1,i2+1,-1
               if(ap_blocked(i3)) cycle
               p3=ieor(p2,p_w(:,i3))
               d1_3=d1_2+absrx(i3)
               if(.not.systematic) ce3=ieor(ce2,row_w(:,i3))
               do i4=k,i3+1,-1
                  if(ap_blocked(i4)) cycle
                  e2sub_w=ieor(p3,p_w(:,i4))
                  d1=d1_3+absrx(i4)
                  nd1kpt=screen_weight(e2sub_w)+1
                  if(nd1kpt.le.ntheta) then
                     if(systematic) then
                        dp=dist_par_full(e2sub_w,absrx(k+1:N),npar)
                        dd=d1+dp
                        if(dd.lt.dmin) then
                           dmin=dd
                           cw_w=ieor(ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,i3)),row_w(:,i4))
                           nhardmin=4+pc64(e2sub_w(1))+pc64(e2sub_w(2))+pc64(e2sub_w(3))
                        endif
                     else
                        nxor_w=ieor(ce3,row_w(:,i4))
                        dd=dist240_full(nxor_w,absrx)
                        if(dd.lt.dmin) then
                           dmin=dd
                           cw_w=ieor(nxor_w,hdec_w)
                           nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                        endif
                     endif
                  endif
                  if(.not.systematic) nxor_sub=ieor(ce3,row_w(:,i4))
                  do n1=i1-1,1,-1
                     if(ap_blocked(n1)) cycle
                     e2_w(1)=ieor(e2sub_w(1),p_w(1,n1))
                     if(nt_mask2.ne.0_int64) then
                        e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                        nd1kpt=pc64(e2_w(1))+pc64(iand(e2_w(2),nt_mask2))+2
                     else
                        nd1kpt=pc64(iand(e2_w(1),nt_mask1))+2
                     endif
                     if(nd1kpt.le.ntheta) then
                        if(systematic) then
                           if(nt_mask2.eq.0_int64) e2_w(2)=ieor(e2sub_w(2),p_w(2,n1))
                           e2_w(3)=ieor(e2sub_w(3),p_w(3,n1))
                           dp=dist_par_full(e2_w,absrx(k+1:N),npar)
                           dd=(d1+absrx(n1))+dp
                           if(dd.lt.dmin) then
                              dmin=dd
                              cw_w=ieor(ieor(ieor(ieor(ieor(c0_w,row_w(:,i1)),row_w(:,i2)),row_w(:,i3)), &
                                   row_w(:,i4)),row_w(:,n1))
                              nhardmin=5+pc64(e2_w(1))+pc64(e2_w(2))+pc64(e2_w(3))
                           endif
                        else
                           nxor_w=ieor(nxor_sub,row_w(:,n1))
                           dd=dist240_full(nxor_w,absrx)
                           if(dd.lt.dmin) then
                              dmin=dd
                              cw_w=ieor(nxor_w,hdec_w)
                              nhardmin=pc64(nxor_w(1))+pc64(nxor_w(2))+pc64(nxor_w(3))+pc64(nxor_w(4))
                           endif
                        endif
                     endif
                  enddo
               enddo
            enddo
         enddo
      enddo
   endif

! Second preprocessing rule: pair bucket table with O(1) reverse-head insertion.
   if(npre2.eq.1) then
      call work%ensure_boxes()
      do j=1,k
         ckey(j)=rev_bits(int(iand(p_w(1,j),shiftr(-1_int64,64-ntau))),ntau)
      enddo
      ntotal=0
      do i1=k,1,-1
         do i2=i1-1,1,-1
            ntotal=ntotal+1
            pkey(ntotal)=ieor(ckey(i1),ckey(i2))
            pi1(ntotal)=i1
            pi2(ntotal)=i2
         enddo
      enddo
      nbuckets=ishft(1,ntau)
      work%box_first(0:nbuckets-1)=0
      do i=ntotal,1,-1
         nxt(i)=work%box_first(pkey(i))
         work%box_first(pkey(i))=i
      enddo
      e20=rev_bits(int(iand(e20_w(1),shiftr(-1_int64,64-ntau))),ntau)

      lastpat=-1
      inext=0
      if(nord.eq.1) then
         do i1=k,1,-1
            ekey=ieor(e20,ckey(i1))
            call probe_buckets_n(ekey,1,[i1,0,0,0])
         enddo
      elseif(nord.eq.2) then
         do i1=k-1,1,-1
            ekey1=ieor(e20,ckey(i1))
            do i2=k,i1+1,-1
               ekey=ieor(ekey1,ckey(i2))
               call probe_buckets_n(ekey,2,[i1,i2,0,0])
            enddo
         enddo
      elseif(nord.eq.3) then
         do i1=k-2,1,-1
            ekey1=ieor(e20,ckey(i1))
            do i2=k-1,i1+1,-1
               ekey2=ieor(ekey1,ckey(i2))
               do i3=k,i2+1,-1
                  ekey=ieor(ekey2,ckey(i3))
                  call probe_buckets_n(ekey,3,[i1,i2,i3,0])
               enddo
            enddo
         enddo
      elseif(nord.eq.4) then
         do i1=k-3,1,-1
            ekey1=ieor(e20,ckey(i1))
            do i2=k-2,i1+1,-1
               ekey2=ieor(ekey1,ckey(i2))
               do i3=k-1,i2+1,-1
                  ekey3=ieor(ekey2,ckey(i3))
                  do i4=k,i3+1,-1
                     ekey=ieor(ekey3,ckey(i4))
                     call probe_buckets_n(ekey,4,[i1,i2,i3,i4])
                  enddo
               enddo
            enddo
         enddo
      endif
   endif

998 continue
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
   message101=cw(1:101)
   call get_crc24(message101,101,nbadcrc)
   if(nbadcrc.ne.0) nhardmin=-nhardmin

   return

contains

   pure logical function ap_blocked(idx)
      integer, intent(in) :: idx
      if(idx.le.64) then
         ap_blocked=btest(apmask_w(1),idx-1)
      else
         ap_blocked=btest(apmask_w(2),idx-65)
      endif
   end function ap_blocked

   pure integer function screen_weight(ew)
      integer(int64), intent(in) :: ew(3)
      if(nt_mask2.eq.0_int64) then
         screen_weight=pc64(iand(ew(1),nt_mask1))
      else
         screen_weight=pc64(ew(1))+pc64(iand(ew(2),nt_mask2))
      endif
   end function screen_weight

   subroutine probe_buckets_n(ekey_in,n_ord,idx)
      integer, intent(in) :: ekey_in,n_ord,idx(4)
      integer :: kbit,pat,p,p1i,p2i,m
      integer(int64) :: base_nxor(4),nw(4)
      logical :: have_base,ap_sub
      real :: cand_d

      have_base=.false.
      ap_sub=.false.
      base_nxor=0_int64
      do kbit=0,ntau
         pat=ekey_in
         if(kbit.gt.0) pat=ieor(pat,ishft(1,ntau-kbit))
         p=work%box_first(pat)
         if(p.eq.0) then
            lastpat=pat
            inext=0
            cycle
         endif
         if(.not.have_base) then
            base_nxor=nxor0_w
            do m=1,n_ord
               base_nxor=ieor(base_nxor,row_w(:,idx(m)))
               if(ap_blocked(idx(m))) ap_sub=.true.
            enddo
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
            if(ap_sub .or. ap_blocked(p1i) .or. ap_blocked(p2i)) exit
            if(any(idx(1:n_ord).eq.p1i) .or. any(idx(1:n_ord).eq.p2i)) exit
            nw(1)=ieor(ieor(base_nxor(1),row_w(1,p1i)),row_w(1,p2i))
            nw(2)=ieor(ieor(base_nxor(2),row_w(2,p1i)),row_w(2,p2i))
            nw(3)=ieor(ieor(base_nxor(3),row_w(3,p1i)),row_w(3,p2i))
            nw(4)=ieor(ieor(base_nxor(4),row_w(4,p1i)),row_w(4,p2i))
            cand_d=dist240_bounded(nw,absrx,dmin)
            if(cand_d.lt.dmin) then
               dmin=cand_d
               cw_w=ieor(nw,hdec_w)
               nhardmin=pc64(nw(1))+pc64(nw(2))+pc64(nw(3))+pc64(nw(4))
            endif
         enddo
      enddo
   end subroutine probe_buckets_n

   pure integer function rev_bits(v,nbits)
      integer, intent(in) :: v,nbits
      integer :: b,res
      res=0
      do b=0,nbits-1
         if(btest(v,b)) res=ibset(res,nbits-1-b)
      enddo
      rev_bits=res
   end function rev_bits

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
      u=ibclr(v,63)
      y=u-iand(shiftr(u,1),int(z'5555555555555555',int64))
      y=iand(y,int(z'3333333333333333',int64))+iand(shiftr(y,2),int(z'3333333333333333',int64))
      y=iand(y+shiftr(y,4),int(z'0F0F0F0F0F0F0F0F',int64))
      y=y+shiftr(y,8)
      y=y+shiftr(y,16)
      y=y+shiftr(y,32)
      pc64=int(iand(y,127_int64))+int(shiftr(v,63))
   end function pc64

   pure real function dist_par_full(w,wabs,np_len)
      integer(int64), intent(in) :: w(3)
      integer, intent(in) :: np_len
      real, intent(in) :: wabs(np_len)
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
      dist_par_full=s
   end function dist_par_full

   pure real function dist240_full(w,wabs)
      integer(int64), intent(in) :: w(4)
      real, intent(in) :: wabs(240)
      integer(int64) :: v
      integer :: word_i,base,tz
      real :: s
      s=0.0
      do word_i=1,4
         v=w(word_i)
         base=(word_i-1)*64+1
         do while(v.ne.0_int64)
            tz=trailz(v)
            s=s+wabs(base+tz)
            v=ibclr(v,tz)
         enddo
      enddo
      dist240_full=s
   end function dist240_full

   pure real function dist240_bounded(w,wabs,limit)
      integer(int64), intent(in) :: w(4)
      real, intent(in) :: wabs(240),limit
      integer(int64) :: v
      integer :: word_i,base,tz
      real :: s
      s=0.0
      do word_i=1,4
         v=w(word_i)
         base=(word_i-1)*64+1
         do while(v.ne.0_int64)
            tz=trailz(v)
            s=s+wabs(base+tz)
            v=ibclr(v,tz)
         enddo
         if(s.ge.limit) exit
      enddo
      dist240_bounded=s
   end function dist240_bounded

end subroutine osd240_101_owned

end module osd240_101_module

subroutine osd240_101(llr,k,apmask,ndeep,message101,cw,nhardmin,dmin)
   use osd240_101_module, only: osd240_101_owned
   use fst4_osd_workspace, only: fst4_osd_workspace_type
   implicit none
   type(fst4_osd_workspace_type), save :: legacy
   real llr(240),dmin
   integer k,ndeep,nhardmin
   integer*1 apmask(240),message101(101),cw(240)
   call osd240_101_owned(legacy,llr,k,apmask,ndeep,message101,cw,nhardmin,dmin)
end subroutine
