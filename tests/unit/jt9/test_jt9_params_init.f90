module jt9_params_test_types
  include 'jt9com.f90'
end module jt9_params_test_types

program test_jt9_params_init
  use jt9_params_init, only: cli_args_t, init_default_params, init_streaming_extra_fields, &
       cli_tolerance, cli_exp_decode, normalize_station_options, standard_call
  use jt9_params_test_types, only: params_block
  implicit none

  type(params_block) :: params
  type(cli_args_t) :: args

  call assert_cli_defaults()
  call assert_standard_calls()

  args%mycall = 'PJ4/K1ABC'
  args%hiscall = 'W9XYZ/P'
  args%mygrid = 'FN20ab'
  args%hisgrid = 'EN37'
  call init_default_params(params, 8, 15.d0, args)
  call assert_baseline(params)
  call assert_true(params%nmode == 8 .and. params%ntr == 15, 'mode and period are initialized')
  call assert_true(params%nfqso == 1500 .and. params%nfa == 200 .and. params%nfb == 4000, &
       'receive and search frequencies retain CLI defaults')
  call assert_true(logical(params%newdat .and. params%lft8apon .and. params%ljt65apon), &
       'common decode flags retain their defaults')
  call assert_true(transfer(params%mycall, args%mycall) == args%mycall .and. &
       transfer(params%hiscall, args%hiscall) == args%hiscall .and. &
       transfer(params%mygrid, args%mygrid) == args%mygrid .and. &
       transfer(params%hisgrid, args%hisgrid) == args%hisgrid, 'station identity is copied literally')
  call assert_true(logical(.not. params%lmycallstd .and. params%lhiscallstd), &
       'a compound own call is not standard and a partner call with /P is')

  args%nrxfreq = 1743
  args%ncycles = 2
  args%nmt = 4
  args%nft8rxfsens = 1
  args%ndecoderstart = 2
  args%hidedupes = .true.
  args%lwidedxcsearch = .false.
  call init_streaming_extra_fields(params, args)
  call assert_true(params%nftx == 1743 .and. params%minw == 1, 'streaming transmit and window defaults apply')
  call assert_true(params%nft8cycles == 2 .and. params%nmt == 4 .and. params%nft8rxfsens == 1 .and. &
       params%ndecoderstart == 2, 'streaming tuning options override baseline zeros')
  call assert_true(logical(params%lft8lowth .and. params%lft8subpass .and. params%lhideft8dupes .and. &
       params%lenabledxcsearch .and. params%lcommonft8b), 'streaming enables its decode flags')
  call assert_true(logical(.not. params%lmycallstd .and. params%lhiscallstd), &
       'streaming keeps the standard-call flags the calls give')
  call assert_true(logical(.not. params%lwidedxcsearch), 'streaming preserves the wide-search option')
  call assert_true(params%ncandthin == 100 .and. params%nprepass == 4 .and. params%nsdecatt == 1, &
       'streaming algorithm defaults override baseline zeros')

  params%max_drift = 19
  params%listutc = 123456
  params%yymmdd = 261027
  params%mybcall = 'X'
  params%hisbcall = 'Y'
  params%ntrials10 = 25
  params%ntrialsrxf10 = 30
  params%ntopfreq65 = 1234
  params%nft4depth = 3
  params%fmaskact = .true.
  params%ltxing = .true.
  params%lmultinst = .true.
  call init_default_params(params, 8, 15.d0, args)
  call assert_baseline(params)

  call init_default_params(params, 66, 60.d0, args)
  call assert_true(params%ntol == 10 .and. params%emedelay == 2.5, 'Q65 keeps its tolerance and EME delay')
  args%have_ntol = .true.
  args%ntol = 75
  call init_default_params(params, 66, 30.d0, args)
  call assert_true(params%ntol == 75 .and. params%emedelay == 0., 'explicit Q65 tolerance survives initialization')
  args%have_ntol = .false.
  args%ntol = 1000
  call init_default_params(params, 241, 120.d0, args)
  call assert_true(params%ntol == 100, 'FST4W tolerance is capped')
  call init_default_params(params, 240, 60.d0, args)
  call assert_true(params%kin == 720000, 'FST4 keeps its sample window')
  call init_default_params(params, 4, 60.d0, args)
  call assert_true(params%kin == 624000 .and. params%minw == 0 .and. params%minsync == 0, &
       'JT4 keeps its sample window and synchronization defaults')
  call init_streaming_extra_fields(params, args)
  call assert_true(params%minw == 0, 'streaming preserves the JT4A window default')
  args%nsubmode = 1
  call init_default_params(params, 4, 60.d0, args)
  call init_streaming_extra_fields(params, args)
  call assert_true(params%minw == 1, 'other streaming JT4 submodes use the streaming window default')
  args%fsplit = 1800
  call init_default_params(params, 9, 60.d0, args)
  call assert_true(params%nfa == 1800, 'JT9 uses an explicit split as its low search frequency')
  args%mycall = 'K1ABC'
  args%hiscall = ' '
  call init_default_params(params, 8, 15.d0, args)
  call assert_true(logical(params%lmycallstd .and. .not. params%lhiscallstd), &
       'a standard own call is standard and no partner call is not')
  args%hiscall = 'K1AB/M'
  call init_default_params(params, 8, 15.d0, args)
  call assert_true(logical(params%lmycallstd .and. .not. params%lhiscallstd), 'a partner call with /M is not standard')

contains

  subroutine assert_cli_defaults()
    integer :: i, mode
    integer, parameter :: fst_modes(*) = [240, 241, 242]
    character(len=12) :: mycall, hiscall
    character(len=6) :: hisgrid

    call assert_true(cli_tolerance(66, 75, .false.) == 10, 'Q65 defaults to tolerance 10 without -F')
    call assert_true(cli_tolerance(66, 75, .true.) == 75, 'Q65 preserves explicit tolerance')
    call assert_true(cli_tolerance(66, 1001, .true.) == 1000, 'explicit Q65 tolerance is capped at 1000')
    call assert_true(cli_tolerance(66, -1, .true.) == -1, 'explicit negative Q65 tolerance is preserved')
    call assert_true(cli_tolerance(240, 1001, .false.) == 1000, 'FST4 tolerance uses the ordinary cap')
    call assert_true(cli_tolerance(8, 1000, .false.) == 1000, 'ordinary tolerance keeps the cap boundary')
    call assert_true(cli_tolerance(8, 1001, .true.) == 1000, 'ordinary tolerance is capped above the boundary')
    call assert_true(cli_tolerance(8, -1, .false.) == -1, 'ordinary tolerance has no lower clamp')
    do i = 2, size(fst_modes)
       mode = fst_modes(i)
       call assert_true(cli_tolerance(mode, 99, .true.) == 99, 'FST4W keeps tolerance below its cap')
       call assert_true(cli_tolerance(mode, 100, .false.) == 100, 'FST4W keeps its cap boundary')
       call assert_true(cli_tolerance(mode, 101, .true.) == 100, 'FST4W tolerance is capped above the boundary')
       call assert_true(cli_tolerance(mode, -1, .false.) == -1, 'FST4W tolerance has no lower clamp')
    end do
    do i = 1, size(fst_modes)
       mode = fst_modes(i)
       call assert_true(cli_exp_decode(mode, 0, .false.) == 768, 'FST4 family defaults to experiment flags 768')
       call assert_true(cli_exp_decode(mode, 0, .true.) == 0, 'explicit FST4 experiment flags zero survives')
       call assert_true(cli_exp_decode(mode, 800, .true.) == 800, 'explicit FST4 experiment flags survive')
    end do
    call assert_true(cli_exp_decode(8, 0, .false.) == 0, 'other modes retain zero experiment flags')
    call assert_true(cli_exp_decode(65, 64, .false.) == 64, 'other modes retain nonzero experiment flags')
    ! The stream can switch to FST4 or FST4W from any mode.
    call assert_true(cli_exp_decode(8, 0, .false., stream=.true.) == 768, 'the stream defaults to 768 in FT8')
    call assert_true(cli_exp_decode(8, 0, .true., stream=.true.) == 0, 'explicit stream experiment flags zero survives')
    call assert_true(cli_exp_decode(8, 64, .true., stream=.true.) == 64, 'explicit stream experiment flags survive')
    call assert_true(cli_exp_decode(8, 0, .false., stream=.false.) == 0, 'a file decode keeps zero outside FST4')

    mycall = 'b'
    hiscall = 'W9XYZ/P'
    hisgrid = 'EN37'
    call normalize_station_options(mycall, hiscall, hisgrid)
    call assert_true(mycall == ' ' .and. hiscall == 'W9XYZ/P' .and. hisgrid == 'EN37', &
         'own-call sentinel preserves partner identity')
    mycall = 'PJ4/K1ABC'
    hiscall = 'b'
    call normalize_station_options(mycall, hiscall, hisgrid)
    call assert_true(mycall == 'PJ4/K1ABC' .and. hiscall == ' ' .and. hisgrid == ' ', &
         'partner sentinel clears the partner call and grid')
    mycall = 'B'
    hiscall = 'B'
    hisgrid = 'EN37'
    call normalize_station_options(mycall, hiscall, hisgrid)
    call assert_true(mycall == 'B' .and. hiscall == 'B' .and. hisgrid == 'EN37', &
         'uppercase calls do not act as blank sentinels')
    mycall = ' '
    hiscall = ' '
    call normalize_station_options(mycall, hiscall, hisgrid)
    call assert_true(mycall == ' ' .and. hiscall == ' ' .and. hisgrid == 'EN37', &
         'an already blank partner call does not clear the grid')
  end subroutine assert_cli_defaults

  ! Standard means FT8 sends the call, as given, in a standard (type 1 or 2) "CQ <call>" (ft8code upper-cases first).
  subroutine assert_standard_calls()
    integer :: i
    character(len=12), parameter :: standard(*) = [character(len=12) :: &
         'K1ABC', 'K1ABC/P', 'K1ABC/R', 'K1AB/P', 'W9XYZ/R', '2E0ABC', 'G4A']
    character(len=12), parameter :: nonstandard(*) = [character(len=12) :: &
         ' ', 'K1AB/M', 'K1A/M', 'G4A/MM', 'W1/MM', 'K1ABC/MM', 'W9XYZ/M', 'PJ4/K1ABC', 'K1ABC/QRP', 'Q1ABC', &
         'KH6', 'KH6/P', '<K1ABC>', 'k1abc', ' K1ABC']

    do i = 1, size(standard)
       call assert_true(standard_call(standard(i)), trim(standard(i)) // ' is a standard call')
    end do
    do i = 1, size(nonstandard)
       call assert_true(.not. standard_call(nonstandard(i)), '"' // trim(nonstandard(i)) // '" is not a standard call')
    end do
  end subroutine assert_standard_calls

  subroutine assert_baseline(value)
    type(params_block), intent(in) :: value

    call assert_true(all([value%nftx, value%minw, value%minsync, value%nlist, value%max_drift, &
         value%yymmdd, value%ncandthin, value%ndtcenter, value%nft8cycles, value%ntrials10, &
         value%ntrialsrxf10, value%nharmonicsdepth, value%ntopfreq65, value%nprepass, value%nsdecatt, &
         value%nlasttx, value%ndelay, value%nmt, value%nft8rxfsens, value%nft4depth, &
         value%nsecbandchanged, value%ndecoderstart] == 0), 'unused numeric fields have a zero baseline')
    call assert_true(all(value%listutc == 0), 'unused decode-list times have a zero baseline')
    call assert_true(all(value%mybcall == ' ') .and. all(value%hisbcall == ' '), &
         'unused base calls are blank padded')
    call assert_true(.not. any(logical([value%nagainfil, value%nstophint, value%nhint, value%fmaskact, &
         value%lft8lowth, value%lft8subpass, value%ltxing, value%lhideft8dupes, value%lhound, &
         value%lcommonft8b, value%lapmyc, value%lmodechanged, &
         value%lbandchanged, value%lenabledxcsearch, value%lwidedxcsearch, value%lmultinst, value%lskiptx1])), &
         'unused logical fields have a false baseline')
  end subroutine assert_baseline

  subroutine assert_true(condition, message)
    logical, intent(in) :: condition
    character(len=*), intent(in) :: message

    if (.not. condition) then
      write(*, '(A)') message
      error stop 1
    end if
  end subroutine assert_true

end program test_jt9_params_init
