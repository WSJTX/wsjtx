program test_osd174_91_distance
  use iso_fortran_env, only: int64
  use osd174_91_packed, only: prepare_osd_basis
  use osd174_91var_mod, only: osd174_91var,osd_pair_workspace
  implicit none
  integer, parameter :: n=174, k=91
  integer*1 :: unit(k), row(n), cw(n), message(k), apmask(n)
  integer, parameter :: weights(2)=[2,128], pair_depths(2)=[3,5]
  integer :: i, profile, weight, depth, nhard, failures, level
  real :: llr(n), dmin
  type(osd_pair_workspace), allocatable :: ws

  ! Keep the first 90 identity columns in order. Rank all remaining
  ! columns with a zero in row 91 ahead of every possible last pivot.
  unit=0
  unit(k)=1
  call encode174_91_nocrc(unit,row)
  if (count(row(k:n)==0)<21) error stop 'fixture does not exhaust the pivot window'

  call check_displaced_unit()
  call check_missing_pivot_before_success()

  apmask=0
  failures=0
  depth=2
  allocate(ws)
  ! At weight 2, charging for the input flip misreports the distance.
  ! At weight 128, the same charge can keep a better candidate from winning.
  do profile=1,size(weights)
     weight=weights(profile)
     llr=merge(1.0,-real(weight),row==1)
     do i=1,k-1
        llr(i)=-real(512-i)
     enddo
     llr(k)=-1.0

     ! Flipping message bit 91 reaches row. In the second profile,
     ! also reverse hard decision 90 so reaching row takes a pair of flips.
     if (profile==2) llr(k-1)=real(weight+1)

     call osd174_91var(llr,apmask,depth,message(1:77),cw,nhard,dmin,1,0,ws)
     call check_distance('var')
     call osd174_91(llr,k,apmask,depth,message,cw,nhard,dmin)
     call check_distance('packed')
     call osd174_91_slow(llr,k,apmask,depth,message,cw,nhard,dmin)
     call check_distance('slow')
     do level=1,size(pair_depths)
        depth=pair_depths(level)
        call osd174_91var(llr,apmask,depth,message(1:77),cw,nhard,dmin,1,0,ws)
        call check_distance('var with pairs')
     enddo
     depth=2
  enddo
  if (failures/=0) error stop 'incorrect OSD candidate distance'

contains

  subroutine check_displaced_unit()
    use ldpc_174_91_generator, only: generator=>ldpc_174_91_systematic
    integer, parameter :: pivot=64
    integer :: indices(n), order(n), col, parity, displaced, bit
    integer*1 :: hard(n), baseline(n)
    integer(int64) :: cols(2,n), prefix(k), mismatch
    real :: reliability(n), ordered_weights(n)
    logical :: systematic

    ! Replace just unit 64 with a parity column that has its high bit set.
    ! The remaining unit pivots need no swaps, even with ties in the tail.
    parity=k+findloc(generator(pivot,k+1:n),1_1,dim=1)
    if (parity==k) error stop 'fixture needs a parity pivot'
    reliability=[(real(mod(col,5)),col=1,n)]
    reliability(1:k)=[(real(n-col),col=1,k)]
    reliability(parity)=reliability(pivot)
    reliability(pivot)=2.0
    call indexx(reliability,n,order)
    call prepare_osd_basis(reliability,k,indices,ordered_weights,hard,cols,baseline,prefix,mismatch,systematic)
    if (.not.systematic.or.any(indices/=order(n:1:-1))) error stop 'reliability order changed at a tied tail'

    ! The single row operation exchanges the unit vector and the parity vector.
    displaced=findloc(indices,pivot,dim=1)
    do bit=1,k
       if (btest(cols((bit-1)/64+1,displaced),mod(bit-1,64)).neqv.(generator(bit,parity)==1)) &
            error stop 'displaced unit column lost its parity vector'
    enddo
  end subroutine check_displaced_unit

  subroutine check_missing_pivot_before_success()
    use ldpc_174_91_generator, only: generator=>ldpc_174_91_systematic
    integer, parameter :: missing=80, later=missing+1, bit=later-65
    integer :: indices(n), col, row, offset
    integer*1 :: unit_row(k), generator_row(n), hard(n), baseline(n)
    integer(int64) :: cols(2,n), prefix(k), mismatch, parity_rows(2,k)
    real :: reliability(n), ordered_weights(n)
    logical :: systematic

    ! Unit columns before row 80 leave its generator row unchanged.
    ! Rank enough zero entries ahead of every possible pivot in row 80.
    unit_row=0
    unit_row(missing)=1
    call encode174_91_nocrc(unit_row,generator_row)
    if (count(generator_row(missing:n)==0)<k+21-missing) error stop 'fixture has a pivot in row 80'
    do col=1,n
       reliability(col)=real(n+1-col)
       if (col<missing.or.generator_row(col)==0) reliability(col)=reliability(col)+n
    enddo

    call prepare_osd_basis(reliability,k,indices,ordered_weights,hard,cols,baseline,prefix,mismatch,systematic,parity_rows)
    if (systematic.or.indices(missing)/=later.or.cols(1,later)/=0.or. &
         cols(2,later)/=shiftl(1_int64,bit)) error stop 'fixture did not miss row 80 and pivot row 81'
    ! Row operations are invertible, so two different columns cannot become equal.
    if (all(generator(:,indices(missing))==generator(:,indices(later)))) error stop 'fixture has equal columns'
    if (all(cols(:,missing)==cols(:,later))) error stop 'later pivot did not update the unpivoted column'

    do col=k+1,n
       offset=col-k-1
       do row=1,k
          if (btest(parity_rows(offset/64+1,row),mod(offset,64)).neqv. &
               btest(cols((row-1)/64+1,col),mod(row-1,64))) error stop 'packed parity row differs from reduced basis'
       enddo
    enddo
    if (any(iand(parity_rows(1,:),shiftl(1_int64,40)-1).ne.prefix)) error stop 'packed parity screen changed'
  end subroutine check_missing_pivot_before_success

  subroutine check_distance(decoder)
    character(*), intent(in) :: decoder
    logical :: mismatch(n)
    real :: actual, challenger

    mismatch=(cw==1) .neqv. (llr>=0)
    actual=sum(abs(llr),mask=mismatch)
    challenger=sum(abs(llr),mask=(row==1) .neqv. (llr>=0))
    ! All weights and sums are exactly representable integers.
    if (dmin==actual .and. actual<=challenger .and. abs(nhard)==count(mismatch)) return
    print *,decoder, ' weight, reported, actual, challenger, hard errors:',weight,dmin,actual,challenger,nhard
    failures=failures+1
  end subroutine check_distance
end program test_osd174_91_distance
