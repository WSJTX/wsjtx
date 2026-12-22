subroutine encode174_91_nocrc(message,codeword)
!
! Encode a 91-bit message and return a 174-bit codeword.
!
   use, intrinsic :: iso_c_binding
   use iso_c_binding, only: c_loc,c_size_t
   use crc
   use ldpc_174_91_generator, only: gen=>ldpc_174_91_parity

   integer, parameter:: N=174, K=91, M=N-K
   integer*1 codeword(N)
   integer*1 message(K)
   integer*1 pchecks(M)

   do i=1,M
      nsum=0
      do j=1,K
         nsum=nsum+message(j)*gen(i,j)
      enddo
      pchecks(i)=mod(nsum,2)
   enddo

   codeword(1:K)=message
   codeword(K+1:N)=pchecks

   return
end subroutine encode174_91_nocrc
