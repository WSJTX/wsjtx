! SPDX-License-Identifier: GPL-3.0-or-later
! Shared CLI argument parsing, validation, and usage formatting for jt9 and wsjt-codec.

module jt9_cli
  use options, only: option, getopt_cursor, getopt_argv
  use jt9_input_validation, only: parse_integer, parse_real, parse_fixed_text, submode_limit
  use jt9_params_init, only: cli_args_t, cli_tolerance, cli_exp_decode, normalize_station_options
  use streaming_control, only: MODE_WSPR
  use, intrinsic :: iso_c_binding, only: c_int
  implicit none

  include 'constants.f90'

  private
  public :: JT9_ACTION_DECODE_WAV, JT9_ACTION_STREAM, JT9_ACTION_SHMEM
  public :: JT9_ACTION_HELP, JT9_ACTION_VERSION, JT9_ACTION_WSPR_UNAVAILABLE
  public :: JT9_ACTION_ERROR, JT9_ACTION_USAGE_ERROR
  public :: jt9_cli_config, jt9_long_options, parse_jt9_cli, print_jt9_help

  integer, parameter :: JT9_ACTION_DECODE_WAV       = 1
  integer, parameter :: JT9_ACTION_STREAM           = 2
  integer, parameter :: JT9_ACTION_SHMEM            = 3
  integer, parameter :: JT9_ACTION_HELP             = 4
  integer, parameter :: JT9_ACTION_VERSION          = 5
  integer, parameter :: JT9_ACTION_WSPR_UNAVAILABLE = 6
  integer, parameter :: JT9_ACTION_ERROR            = 7
  integer, parameter :: JT9_ACTION_USAGE_ERROR      = 8

  character(len=*), parameter :: JT9_SHORT_OPTIONS = &
       'hvs:e:a:b:r:m:p:d:f:F:w:t:98765430WYqklMUZL:S:H:c:G:x:g:X:Q:C:R:N:E:D:1:2O:'

  type(option), parameter :: jt9_long_options(47) = [                       &
    option ('help', .false., 'h', 'Display this help message', ''),          &
    option ('version', .false., 'v', 'Display version and build revision', ''),&
    option ('shmem',.true.,'s','Use native shared memory for sample data','NAME'), &
    option ('ipc-lock', .true., '1', 'Shared-memory worker lifetime lock', 'PATH'), &
    option ('stream', .false., '0',                                          &
        'Read framed PCM and control frames from stdin',                     &
        ''),                                                                 &
    option ('tr-period', .true., 'p', 'Tx/Rx period, default SECONDS=60',    &
        'SECONDS'),                                                          &
    option ('executable-path', .true., 'e',                                  &
        'Location of subordinate executables, default PATH="."',            &
        'PATH'),                                                             &
    option ('data-path', .true., 'a',                                        &
        'Location of writeable data files, default PATH="."', 'PATH'),       &
    option ('temp-path', .true., 't',                                        &
        'Temporary files path, default PATH="."', 'PATH'),                   &
    option ('share-path', .true., 'r',                                       &
        'Location of read-only data files (ALLCALL7.TXT), default PATH="."', &
        'PATH'),                                                             &
    option ('lowest', .true., 'L',                                           &
        'Lower search frequency, default HERTZ=200', 'HERTZ'),               &
    option ('highest', .true., 'H',                                          &
        'Highest frequency decoded, default HERTZ=4000', 'HERTZ'),           &
    option ('split', .true., 'S',                                            &
        'JT9 lower search frequency override, 2700 uses --lowest', 'HERTZ'), &
    option ('rx-frequency', .true., 'f',                                     &
        'Receive frequency offset, default HERTZ=1500', 'HERTZ'),            &
    option ('freq-tolerance', .true., 'F',                                   &
        'Receive frequency tolerance, default HERTZ=20', 'HERTZ'),           &
    option ('patience', .true., 'w',                                         &
        'FFTW3 planing patience (0-4), default PATIENCE=1', 'PATIENCE'),     &
    option ('fft-threads', .true., 'm',                                      &
        'Number of threads to process large FFTs, default THREADS=1',        &
        'THREADS'),                                                          &
    option ('multithreadft8', .false., 'M', 'Use Multithread FT8 Decoder',   &
        ''),                                                                 &
    option ('MTft8-cycles', .true., 'C',                                     &
        'Number of cycles for MTft8 decoder (1-3), default CYCLES=3',        &
        'CYCLES'),                                                           &
    option ('MTft8-hidedupes', .false., 'U', 'Hide MTft8 Dupes',             &
        ''),                                                                 &
    option ('MTft8-RxFreqSens', .true., 'R',                                 &
        'RxFreqSensitivity for MTft8 decoder (1-3), default RXFREQSENS=3',   &
        'RXFREQSENS'),                                                       &
    option ('MTft8-NumThreads', .true., 'N',                                 &
        'Number of threads for MTft8 decoder (0-12), default NUMTHREADS=0',  &
        'NUMTHREADS'),                                                       &
    option ('MTft8-DecSens', .true., 'E',                                    &
        'MTft8 decoder sensitivity (1-3), default SENSITIVITY=3',            &
        'SENSITIVITY'),                                                      &
    option ('MTft8-StartTime', .true., 'D',                                  &
        'MTft8 decoder start (0-4), default START_TIME=3 (Normal)',          &
        'START_TIME'),                                                       &
    option ('Skip-MTft8-WideDxCallSearch', .false., 'Z',                     &
        'SKIP MTft8 Wideband DX Call Search', ''),                           &
    option ('q65', .false., '3', 'Q65 mode', ''),                            &
    option ('jt4', .false., '4', 'JT4 mode', ''),                            &
    option ('ft4', .false., '5', 'FT4 mode', ''),                            &
    option ('jt65', .false.,'6', 'JT65 mode', ''),                           &
    option ('fst4', .false., '7', 'FST4 mode', ''),                          &
    option ('fst4w', .false., 'W', 'FST4W mode', ''),                        &
    option ('fst4w-hash', .false., 'Y', 'FST4W mode, print hash22 values', ''), &
    option ('ft8', .false., '8', 'FT8 mode', ''),                            &
    option ('jt9', .false., '9', 'JT9 mode', ''),                            &
    option ('wspr', .false., '2', 'WSPR mode; .wav and .c2 files are '//     &
        'decoded and logged in the data path as wsprd does', ''),            &
    option ('dial', .true., 'O', 'WSPR files'' dial frequency, default the file''s own, else 0', 'MHZ'), &
    option ('quiet', .false., 'q', 'Quiet mode, no <DecodeFinished>', ''),   &
    option ('msk144', .false., 'k', 'MSK144 mode', ''),                      &
    option ('QSOprog', .true., 'Q', 'QSO progress (0-5), default PROGRESS=0',&
        'QSOprogress'),                                                      &
    option ('sub-mode', .true., 'b',                                         &
        'Sub mode (mode-dependent A-H), default SUBMODE=A', 'SUBMODE'),      &
    option ('depth', .true., 'd',                                            &
        'Decoding depth (1-3), default DEPTH=1', 'DEPTH'),                   &
    option ('low-sidelobes', .false., 'l',                                   &
        'Low-sidelobe (Nuttall) window on JT9 spectra when decoding files', ''), &
    option ('my-call', .true., 'c', 'my callsign', 'CALL'),                  &
    option ('my-grid', .true., 'G', 'my grid locator', 'GRID'),              &
    option ('his-call', .true., 'x', 'his callsign', 'CALL'),                &
    option ('his-grid', .true., 'g', 'his grid locator', 'GRID'),            &
    option ('experience-decode', .true., 'X',                                &
        'experience based decoding flags (1..n), default FLAGS=0, or '//     &
        '768 (noise blanker 0) in FST4 and FST4W and on the stream',         &
        'FLAGS') ]

  type :: jt9_cli_config
     integer :: action = JT9_ACTION_HELP
     integer :: mode = 0
     real(8) :: trperiod = 60.d0
     real(8) :: wspr_dial = 0.d0
     integer(c_int) :: wspr_dial_given = 0
     integer :: npatience = 1
     integer :: nthreads = 1
     integer :: offset = 0
     integer :: remain = 0
     integer :: ndecoderstart = 3
     integer :: nmtft8decsens = 3
     logical :: lquiet = .false.
     logical :: stream_mode = .false.
     character(len=80)  :: shm_key = ' '
     character(len=500) :: ipc_lock_path = ''
     character(len=500) :: exe_dir = '.'
     character(len=500) :: data_dir = '.'
     character(len=500) :: temp_dir = '.'
     character(len=500) :: share_dir = '.'
     type(cli_args_t)   :: args
     character(len=512) :: error_message = ''
  end type jt9_cli_config

contains

  subroutine parse_jt9_cli(argv, arg_lengths, nargs, program_name, stream_available, &
       stdin_is_terminal, cfg)
    character(len=*), intent(in) :: argv(:)
    integer, intent(in) :: arg_lengths(:)
    integer, intent(in) :: nargs
    character(len=*), intent(in) :: program_name
    logical, intent(in) :: stream_available, stdin_is_terminal
    type(jt9_cli_config), intent(out) :: cfg

    type(getopt_cursor) :: cursor
    character :: c
    character(len=500) :: optarg, trperiod_text, getopt_err
    integer :: arglen, stat, offset, remain
    integer :: mode, wav_mode, validation_mode
    integer :: flow, fsplit, fhigh, nrxfreq, ndepth, ntol, nexp_decode, nQSOProg
    integer :: ncycles, nft8rxfsens, nmt, nmtft8decsens, ndecoderstart, nsubmode
    logical :: read_files, jt65_selected, jt9_selected
    logical :: display_help, display_version, nexp_decode_set, have_ntol
    logical :: multift8, hidedupes, lwidedxcsearch, low_sidelobes, stream_mode
    logical :: failed
    character(len=12) :: mycall, hiscall
    character(len=6) :: mygrid, hisgrid

    cfg = jt9_cli_config()
    cursor = getopt_cursor(1)
    mode = 0
    wav_mode = 0
    flow = 200
    fsplit = 2700
    fhigh = 4000
    nrxfreq = 1500
    ndepth = 1
    ntol = 20
    nexp_decode = 0
    nQSOProg = 0
    ncycles = 3
    nft8rxfsens = 3
    nmt = 0
    nmtft8decsens = 3
    ndecoderstart = 3
    nsubmode = 0
    trperiod_text = ' '
    getopt_err = ' '
    read_files = .true.
    jt65_selected = .false.
    jt9_selected = .false.
    display_help = .false.
    display_version = .false.
    nexp_decode_set = .false.
    have_ntol = .false.
    multift8 = .false.
    hidedupes = .false.
    lwidedxcsearch = .true.
    low_sidelobes = .false.
    stream_mode = .false.
    ! No QSO partner unless -x/-g name one, as in WSJT-X: a partner adds AP decoding (FT8's a8 pass).
    mycall = 'K1ABC'
    hiscall = ''
    mygrid = ''
    hisgrid = ''
    failed = .false.

    do
       call getopt_argv(argv, arg_lengths, nargs, cursor, JT9_SHORT_OPTIONS, &
            jt9_long_options, c, optarg, arglen, stat, offset, remain, err=.false., &
            err_msg=getopt_err)
       if (stat /= 0) exit
       ! Clamp slice length to optarg buffer for scalar/path options; station options
       ! pass the full arglen to parse_fixed_text so >500-char inputs are rejected.
       select case (c)
          case ('h')
             display_help = .true.
          case ('v')
             display_version = .true.
          case ('s')
             read_files = .false.
             cfg%shm_key = optarg(:min(arglen, len(optarg)))
          case ('1')
             cfg%ipc_lock_path = optarg(:min(arglen, len(optarg)))
          case ('0')
             stream_mode = .true.
          case ('e')
             cfg%exe_dir = optarg(:min(arglen, len(optarg)))
          case ('a')
             cfg%data_dir = optarg(:min(arglen, len(optarg)))
          case ('r')
             cfg%share_dir = optarg(:min(arglen, len(optarg)))
          case ('b')
             if (arglen /= 1 .or. optarg(:1) < 'A' .or. optarg(:1) > 'H') then
                call set_invalid_option('b', optarg, 'must be one uppercase letter A-H')
                return
             end if
             nsubmode = ichar(optarg(:1)) - ichar('A')
          case ('t')
             cfg%temp_dir = optarg(:min(arglen, len(optarg)))
          case ('m')
             call require_integer('m', optarg(:min(arglen, len(optarg))), cfg%nthreads, failed)
             if (failed) return
          case ('p')
             call require_real('p', optarg(:min(arglen, len(optarg))), cfg%trperiod, failed)
             if (failed) return
             if (cfg%trperiod <= 0.d0 .or. cfg%trperiod > dble(NTMAX)) then
                call set_invalid_option('p', optarg(:min(arglen, len(optarg))), 'must be between 0 and 1800 seconds')
                return
             end if
             trperiod_text = optarg(:min(arglen, len(optarg)))
          case ('d')
             call require_integer('d', optarg(:min(arglen, len(optarg))), ndepth, failed)
             if (failed) return
          case ('f')
             call require_integer('f', optarg(:min(arglen, len(optarg))), nrxfreq, failed)
             if (failed) return
          case ('F')
             call require_integer('F', optarg(:min(arglen, len(optarg))), ntol, failed)
             if (failed) return
             have_ntol = .true.
          case ('L')
             call require_integer('L', optarg(:min(arglen, len(optarg))), flow, failed)
             if (failed) return
          case ('S')
             call require_integer('S', optarg(:min(arglen, len(optarg))), fsplit, failed)
             if (failed) return
          case ('H')
             call require_integer('H', optarg(:min(arglen, len(optarg))), fhigh, failed)
             if (failed) return
          case ('M')
             multift8 = .true.
          case ('C')
             call require_integer('C', optarg(:min(arglen, len(optarg))), ncycles, failed)
             if (failed) return
          case ('U')
             hidedupes = .true.
          case ('R')
             call require_integer('R', optarg(:min(arglen, len(optarg))), nft8rxfsens, failed)
             if (failed) return
          case ('N')
             call require_integer('N', optarg(:min(arglen, len(optarg))), nmt, failed)
             if (failed) return
             ! The FT8 kernel runs a count above 12 on one thread.
             if (nmt < 0 .or. nmt > 12) then
                call set_invalid_option('N', optarg(:min(arglen, len(optarg))), 'must be between 0 and 12')
                return
             end if
          case ('E')
             call require_integer('E', optarg(:min(arglen, len(optarg))), nmtft8decsens, failed)
             if (failed) return
          case ('D')
             call require_integer('D', optarg(:min(arglen, len(optarg))), ndecoderstart, failed)
             if (failed) return
          case ('Z')
             lwidedxcsearch = .false.
          case ('l')
             low_sidelobes = .true.
          case ('q')
             cfg%lquiet = .true.
          case ('k')
             mode = 144
             wav_mode = mode
          case ('Q')
             call require_integer('Q', optarg(:min(arglen, len(optarg))), nQSOProg, failed)
             if (failed) return
             if (nQSOProg < 0 .or. nQSOProg > 5) then
                call set_invalid_option('Q', optarg(:min(arglen, len(optarg))), 'must be between 0 and 5')
                return
             end if
          case ('3')
             mode = 66
             wav_mode = mode
          case ('4')
             mode = 4
             wav_mode = mode
          case ('5')
             mode = 5
             wav_mode = mode
          case ('6')
             jt65_selected = .true.
             mode = 65
             wav_mode = 65
          case ('7')
             mode = 240
             wav_mode = mode
          case ('8')
             mode = 8
             wav_mode = mode
          case ('9')
             jt9_selected = .true.
             mode = 9
             wav_mode = 9
          case ('2')
             mode = MODE_WSPR
             wav_mode = mode
          case ('O')
             call require_real('O', optarg(:min(arglen, len(optarg))), cfg%wspr_dial, failed)
             if (failed) return
             cfg%wspr_dial_given = 1
          case ('w')
             call require_integer('w', optarg(:min(arglen, len(optarg))), cfg%npatience, failed)
             if (failed) return
          case ('W')
             mode = 241
             wav_mode = mode
          case ('Y')
             mode = 242
             wav_mode = mode
          case ('c')
             call require_text('c', optarg, arglen, mycall, failed)
             if (failed) return
          case ('G')
             call require_text('G', optarg, arglen, mygrid, failed)
             if (failed) return
          case ('x')
             call require_text('x', optarg, arglen, hiscall, failed)
             if (failed) return
          case ('g')
             call require_text('g', optarg, arglen, hisgrid, failed)
             if (failed) return
          case ('X')
             call require_integer('X', optarg(:min(arglen, len(optarg))), nexp_decode, failed)
             if (failed) return
             nexp_decode_set = .true.
       end select
    end do

    cfg%offset = offset
    cfg%remain = remain

    if (display_version) then
       cfg%action = JT9_ACTION_VERSION
       return
    end if

    ! wsjt-codec runs the stream whenever it has no file and no -s; --stream and -0 change nothing.
    if (stream_available) stream_mode = read_files .and. remain < 1
    if (stream_mode) then
       read_files = .false.
       if (stream_available .and. stdin_is_terminal) display_help = .true.
    end if

    if (display_help .or. stat < 0                        &
         .or. (.not. read_files .and. remain > 0)         &
         .or. (read_files .and. remain < 1)) then
       if (stat < 0) then
          cfg%action = JT9_ACTION_USAGE_ERROR
          cfg%error_message = getopt_err
       else
          cfg%action = JT9_ACTION_HELP
       end if
       return
    end if

    if (stream_mode .and. jt65_selected .and. jt9_selected) then
       cfg%action = JT9_ACTION_ERROR
       cfg%error_message = trim(program_name) // ': -6 and -9 cannot be combined'
       return
    end if

    ! WAV decoding selects the last mode.
    if (read_files) mode = wav_mode
    if (read_files .and. mode == 0) then
       cfg%action = JT9_ACTION_ERROR
       cfg%error_message = trim(program_name) // ': WAV decoding requires a mode (for example, --ft8)'
       return
    end if

    if (read_files .or. stream_mode) then
       validation_mode = mode
       if (stream_mode .and. validation_mode == 0) validation_mode = 8
       call require_mode_submode(validation_mode, failed)
       if (failed) return
    end if

    if (mode == MODE_WSPR) then
       if (.not. stream_available) then
          cfg%action = JT9_ACTION_WSPR_UNAVAILABLE
          return
       end if
       if (trperiod_text /= ' ' .and. cfg%trperiod /= 120.d0) then
          call set_invalid_option('p', trperiod_text, 'must be 120 seconds for WSPR')
          return
       end if
       cfg%trperiod = 120.d0
    end if

    if (read_files) then
       if (ndecoderstart < 0 .or. ndecoderstart > 4) then
          write(optarg, '(I0)') ndecoderstart
          call set_invalid_option('D', optarg, 'must be between 0 and 4')
          return
       end if
       if (nmtft8decsens < 1 .or. nmtft8decsens > 3) then
          write(optarg, '(I0)') nmtft8decsens
          call set_invalid_option('E', optarg, 'must be between 1 and 3')
          return
       end if
    end if

    cfg%ndecoderstart = ndecoderstart
    cfg%nmtft8decsens = nmtft8decsens
    cfg%stream_mode = stream_mode

    if (.not. read_files) then
       if (stream_mode) then
          if (mode == 0) mode = 8
          if (mode == 8  .and. cfg%trperiod == 60.d0) cfg%trperiod = 15.d0
          if (mode == 5  .and. cfg%trperiod == 60.d0) cfg%trperiod = 7.5d0
          if (mode == 144 .and. cfg%trperiod == 60.d0) cfg%trperiod = 30.d0

          ntol = cli_tolerance(mode, ntol, have_ntol)
          nexp_decode = cli_exp_decode(mode, nexp_decode, nexp_decode_set, stream=.true.)
          call normalize_station_options(mycall, hiscall, hisgrid)
          cfg%mode = mode
          cfg%args = cli_args_t(                                                &
               flow=flow, fsplit=fsplit, fhigh=fhigh, nrxfreq=nrxfreq,          &
               ndepth=ndepth, ntol=ntol, nQSOProg=nQSOProg,                     &
               nexp_decode=nexp_decode, ncycles=ncycles,                        &
               nft8rxfsens=nft8rxfsens, nmt=nmt, ndecoderstart=ndecoderstart,   &
               nsubmode=nsubmode, mycall=mycall, hiscall=hiscall,               &
               mygrid=mygrid, hisgrid=hisgrid,                                  &
               datetime='2026-Apr-25 00:00   ',                                 &
               multift8=.false., hidedupes=.true.,                              &
               lft8lowth=.true., lft8subpass=.true.,                            &
               lwidedxcsearch=lwidedxcsearch, have_ntol=have_ntol,              &
               nexp_decode_set=nexp_decode_set)
          cfg%action = JT9_ACTION_STREAM
       else
          cfg%mode = mode
          cfg%action = JT9_ACTION_SHMEM
       end if
       return
    end if

    call normalize_station_options(mycall, hiscall, hisgrid)
    ntol = cli_tolerance(mode, ntol, have_ntol)
    nexp_decode = cli_exp_decode(mode, nexp_decode, nexp_decode_set)
    cfg%mode = mode
    cfg%args = cli_args_t(                                                     &
         flow=flow, fsplit=fsplit, fhigh=fhigh, nrxfreq=nrxfreq,               &
         ndepth=ndepth, ntol=ntol, nQSOProg=nQSOProg,                          &
         low_sidelobes=low_sidelobes,                                          &
         nexp_decode=nexp_decode, ncycles=ncycles,                             &
         nft8rxfsens=nft8rxfsens, nmt=nmt,                                     &
         nsubmode=nsubmode, mycall=mycall, hiscall=hiscall,                    &
         mygrid=mygrid, hisgrid=hisgrid,                                       &
         multift8=multift8, hidedupes=hidedupes,                               &
         lwidedxcsearch=lwidedxcsearch, have_ntol=have_ntol)
    cfg%action = JT9_ACTION_DECODE_WAV

  contains

    subroutine require_mode_submode(selected_mode, err)
      integer, intent(in) :: selected_mode
      logical, intent(out) :: err

      integer :: default_maximum, maximum, period
      character(len=16) :: mode_name
      character(len=64) :: reason

      err = .false.
      default_maximum = submode_limit(selected_mode)
      maximum = default_maximum
      period = nint(cfg%trperiod)
      if (selected_mode == 66 .and. cfg%trperiod == real(period, kind=8)) &
           maximum = submode_limit(selected_mode, period)
      if (nsubmode <= maximum) return
      select case (selected_mode)
      case (4)
         mode_name = 'JT4'
      case (65)
         mode_name = 'JT65'
      case (66)
         mode_name = 'Q65'
      case default
         mode_name = 'selected mode'
      end select
      if (maximum < default_maximum) then
         write(reason, '(A,A,A,I0,A)') 'must be A-', achar(iachar('A') + maximum), &
              ' for Q65 at ', period, ' s'
      else
         reason = 'must be A-' // achar(iachar('A') + maximum) // ' for ' // trim(mode_name)
      end if
      call set_invalid_option('b', achar(iachar('A') + nsubmode), trim(reason))
      err = .true.
    end subroutine require_mode_submode

    subroutine require_text(option_name, text, text_length, value, err)
      character(len=*), intent(in) :: option_name, text
      integer, intent(in) :: text_length
      character(len=*), intent(out) :: value
      logical, intent(out) :: err

      logical :: ok
      character(len=96) :: reason

      err = .false.
      call parse_fixed_text(text, text_length, value, ok)
      if (.not. ok) then
         write(reason, '(A,I0,A)') 'must be at most ', len(value), ' characters with no internal whitespace'
         call set_invalid_option(option_name, text, trim(reason))
         err = .true.
      end if
    end subroutine require_text

    subroutine require_integer(option_name, text, value, err)
      character(len=*), intent(in) :: option_name, text
      integer, intent(out) :: value
      logical, intent(out) :: err

      logical :: ok

      err = .false.
      call parse_integer(text, value, ok)
      if (.not. ok) then
         call set_invalid_option(option_name, text, 'must be an integer')
         err = .true.
      end if
    end subroutine require_integer

    subroutine require_real(option_name, text, value, err)
      character(len=*), intent(in) :: option_name, text
      real(kind=8), intent(out) :: value
      logical, intent(out) :: err

      logical :: ok

      err = .false.
      call parse_real(text, value, ok)
      if (.not. ok) then
         call set_invalid_option(option_name, text, 'must be a finite number')
         err = .true.
      end if
    end subroutine require_real

    subroutine set_invalid_option(option_name, text, reason)
      character(len=*), intent(in) :: option_name, text, reason

      cfg%action = JT9_ACTION_ERROR
      cfg%error_message = trim(program_name) // ': invalid value for -' // trim(option_name) // ': ' // &
           trim(text) // ' (' // trim(reason) // ')'
    end subroutine set_invalid_option

  end subroutine parse_jt9_cli

  subroutine print_jt9_help(unit, program_name, stream_available)
    integer, intent(in) :: unit
    character(len=*), intent(in) :: program_name
    logical, intent(in) :: stream_available
    integer :: i

    write(unit, *) 'Usage: '//trim(program_name)//' [OPTIONS] file1 [file2 ...]'
    write(unit, *) '       Reads data from *.wav files; select a mode (for example, --ft8).'
    write(unit, *) ''
    if (stream_available) then
       write(unit, *) '       cat <pcm-stream> | '//trim(program_name)//' [OPTIONS]'
       write(unit, *) '       Reads framed PCM and control frames from stdin.'
    else
       write(unit, *) '       '//trim(program_name)//                                   &
            ' -s <key> [-w patience] [-m threads] [-e path] [-a path] [-t path] [-r path]'
       write(unit, *) '       Gets data from the native shared memory name supplied with -s'
    end if
    write(unit, *) ''
    write(unit, *) 'OPTIONS:'
    write(unit, *) ''
    do i = 1, size(jt9_long_options)
       select case (trim(jt9_long_options(i)%name))
       case ('stream')
          cycle
       case ('shmem', 'ipc-lock')
          if (stream_available) cycle
       case ('wspr', 'dial')
          if (.not. stream_available) cycle
       end select
       call jt9_long_options(i)%print(unit)
    end do
  end subroutine print_jt9_help

end module jt9_cli
