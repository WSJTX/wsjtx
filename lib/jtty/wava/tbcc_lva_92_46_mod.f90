module tbcc_lva_92_46_mod
    use, intrinsic :: iso_fortran_env, only: real32, int32
    implicit none
    private
    public :: tbcc_wava_lva_decode

    ! Architectural Constraints matching user parameters
    integer(int32), parameter :: MEMORY_NU   = 11
    integer(int32), parameter :: NUM_STATES  = 2048 ! 2^11 States
    integer(int32), parameter :: PAYLOAD_BITS = 34
    integer(int32), parameter :: CRC_BITS     = 12
    integer(int32), parameter :: TOTAL_K     = PAYLOAD_BITS + CRC_BITS ! 46 bits
    
    ! Hex Generator Configurations
    integer(int32), parameter :: G0_OCT = Z"B6F"  ! 5537 octal converted to hex/bin
    integer(int32), parameter :: G1_OCT = Z"EA5"  ! 7245 octal converted to hex/bin
    integer(int32), parameter :: CRC_POLY = Z"80F" ! Standard CRC-12

    ! Structure to hold candidates in sorted order 
    type candidate_t
        real(real32) :: metric
        integer(int32) :: bits(TOTAL_K)
    end type candidate_t

contains

    subroutine tbcc_wava_lva_decode(rx_llrs, list_size, max_wava_iters, final_payload, success)
        real(real32), intent(in)     :: rx_llrs(2, TOTAL_K) ! 2 LLRs per information bit (92 total)
        integer(int32), intent(in)   :: list_size           ! L-depth parameter for candidate checking
        integer(int32), intent(in)   :: max_wava_iters      ! Iterations to ensure circular state convergence
        integer(int32), intent(out)  :: final_payload(PAYLOAD_BITS)
        logical, intent(out)         :: success

        ! Dynamic state storage allocation to balance 2048 states across memory footprint safely
        real(real32), allocatable    :: prev_metrics(:), curr_metrics(:)
        integer(int16), allocatable  :: traceback_table(:,:) ! Array dimensions: (NUM_STATES, TOTAL_K)
        type(candidate_t), allocatable :: sorted_list(:)

        integer(int32) :: iter, t, s, bit_in, prev_s0, prev_s1, best_state
        integer(int32) :: g0_out, g1_out, out_b0, out_b1, l, i, crc_reg
        real(real32)   :: bm0, bm1, m0, m1, max_val

        success = .false.
        allocate(prev_metrics(0:NUM_STATES-1))
        allocate(curr_metrics(0:NUM_STATES-1))
        allocate(traceback_table(0:NUM_STATES-1, TOTAL_K))
        allocate(sorted_list(list_size))

        ! Initialize structures
        prev_metrics = -1.0e30_real32
        prev_metrics(0) = 0.0_real32 ! Initial structural assumption
        
        do l = 1, list_size
            sorted_list(l)%metric = -1.0e30_real32
            sorted_list(l)%bits = 0
        end do

        ! =====================================================================
        ! 1. WRAP-AROUND VITERBI (WAVA) METRIC CONVERGENCE LOOP
        ! =====================================================================
        do iter = 1, max_wava_iters
            do t = 1, TOTAL_K
                curr_metrics = -1.0e30_real32
                
                ! Extract channel LLR metrics for time step t
                bm0 = rx_llrs(1, t)
                bm1 = rx_llrs(2, t)

                ! Standard rate-1/2 state butterfly transition space (2048 States)
                do s = 0, NUM_STATES-1
                    ! Target state parsing via shifts matching constraint memory
                    prev_s0 = iand(ishft(s, 1), NUM_STATES-1)
                    prev_s1 = ior(prev_s0, 1)

                    ! Evaluate metrics for input bit '0' merging into state 's'
                    g0_out = iand(prev_s0, G0_OCT)
                    g1_out = iand(prev_s0, G1_OCT)
                    out_b0 = ieor(parity(g0_out), 0) ! Simple logic parity check equivalent
                    out_b1 = ieor(parity(g1_out), 0)
                    
                    m0 = prev_metrics(prev_s0) + &
                         (merge(bm0, -bm0, out_b0 == 1) + merge(bm1, -bm1, out_b1 == 1))

                    ! Evaluate metrics for input bit '1' merging into state 's'
                    g0_out = iand(prev_s1, G0_OCT)
                    g1_out = iand(prev_s1, G1_OCT)
                    out_b0 = ieor(parity(g0_out), 0)
                    out_b1 = ieor(parity(g1_out), 0)
                    
                    m1 = prev_metrics(prev_s1) + &
                         (merge(bm0, -bm0, out_b0 == 1) + merge(bm1, -bm1, out_b1 == 1))

                    ! Select Maximum Likelihood survivor pathway
                    if (m0 > m1) then
                        curr_metrics(s) = m0
                        traceback_table(s, t) = int(0, int16)
                    else
                        curr_metrics(s) = m1
                        traceback_table(s, t) = int(1, int16)
                    end if
                end do
                prev_metrics = curr_metrics
            end do
            ! At loop boundaries, tail metrics overwrite starting metrics to wrap memory context
        end do

        ! =====================================================================
        ! 2. LIST GENERATION: EXTRACT HIGHEST PERFORMING CYCLIC CANDIDATES
        ! =====================================================================
        ! Evaluate ending state nodes to build a sorted queue of distinct paths
        do s = 0, NUM_STATES-1
            ! Circular verification step: Verify if Start State matches End State
            best_state = s
            bit_in = int(traceback_table(best_state, TOTAL_K), int32)
            
            ! Construct a temporary placeholder path
            real(real32) :: path_m
            integer(int32) :: tmp_bits(TOTAL_K)
            integer(int32) :: curr_s
            
            path_m = curr_metrics(s)
            curr_s = s
            
            do t = TOTAL_K, 1, -1
                bit_in = int(traceback_table(curr_s, t), int32)
                tmp_bits(t) = bit_in
                ! Trace backwards to parent register state
                curr_s = ior(ishft(curr_s, -1), ishft(bit_in, MEMORY_NU-1))
            end do

            ! Verify Tail-Biting constraint match: Ending state must equal Starting state
            if (curr_s == s) then
                ! Insert path into the ordered array list based on metric sorting order
                do l = 1, list_size
                    if (path_m > sorted_list(l)%metric) then
                        ! Cascade downward entries
                        do i = list_size, l+1, -1
                            sorted_list(i) = sorted_list(i-1)
                        end do
                        sorted_list(l)%metric = path_m
                        sorted_list(l)%bits = tmp_bits
                        exit
                    end if
                end do
            end if
        end do

        ! =====================================================================
        ! 3. SERIAL CRC FILTERING STEP
        ! =====================================================================
        do l = 1, list_size
            if (sorted_list(l)%metric <= -1.0e29_real32) cycle
            
            ! Compute standard CRC-12 check validation
            crc_reg = 0
            do i = 1, TOTAL_K
                crc_reg = ieor(crc_reg, ishft(sorted_list(l)%bits(i), 11))
                if (iand(crc_reg, Z"800") /= 0) then
                    crc_reg = ieor(ishft(crc_reg, 1), CRC_POLY)
                else
                    crc_reg = ishft(crc_reg, 1)
                end if
                crc_reg = iand(crc_reg, Z"FFF")
            end do

            ! Code block matches analytical boundaries if remainder checks clean
            if (crc_reg == 0) then
                final_payload = sorted_list(l)%bits(1:PAYLOAD_BITS)
                success = .true.
                exit ! Best candidate found, stop decoding pass
            end if
        end do

        ! Memory cleanup operations
        deallocate(prev_metrics, curr_metrics, traceback_table, sorted_list)

    end subroutine tbcc_wava_lva_decode

    ! Local helper function to return the binary parity population count (POPCNT mod 2)
    pure integer(int32) function parity(val)
        integer(int32), intent(in) :: val
        integer(int32) :: temp, p
        temp = val
        p = 0
        do while (temp > 0)
            if (iand(temp, 1) /= 0) p = ieor(p, 1)
            temp = ishft(temp, -1)
        end do
        parity = p
    end function parity

end module tbcc_lva_92_46_mod
