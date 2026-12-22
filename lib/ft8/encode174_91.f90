subroutine encode174_91(message77,codeword)
!
! Add a 14-bit CRC to a 77-bit message and return a 174-bit codeword
!
   use crc, only: crc14
   use ldpc_174_91_generator, only: gen=>ldpc_174_91_parity

   integer, parameter:: N=174, K=91, M=N-K
   integer*1 codeword(N)
   integer*1 message77(77),message(K)
   integer*1 pchecks(M),crc_bits(96)

! Add 14-bit CRC to form 91-bit message+CRC14
   crc_bits=0
   crc_bits(1:77)=message77
   ncrc14=crc14(crc_bits)
   message(1:77)=message77
   do i=1,14
      message(77+i)=ibits(ncrc14,14-i,1)
   enddo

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
end subroutine encode174_91
