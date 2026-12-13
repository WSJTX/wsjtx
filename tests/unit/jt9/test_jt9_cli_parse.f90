! SPDX-License-Identifier: GPL-3.0-or-later
! Direct unit tests for JT9 / wsjt-codec CLI parsing, validation, and request handoff.

program test_jt9_cli_parse
  use, intrinsic :: iso_c_binding, only: c_int64_t
  use jt9_cli, only: JT9_ACTION_DECODE_WAV, JT9_ACTION_STREAM, JT9_ACTION_SHMEM, &
       JT9_ACTION_HELP, JT9_ACTION_VERSION, JT9_ACTION_WSPR_UNAVAILABLE, &
       JT9_ACTION_ERROR, JT9_ACTION_USAGE_ERROR, &
       jt9_cli_config, parse_jt9_cli
  use jt9_wav_request, only: build_wav_request
  use decoder_engine, only: attempt_request
  implicit none

  call test_help_and_version()
  call test_mtft8_scheduling_ranges()
  call test_scalar_and_split_options()
  call test_fst4w_and_retired_options()
  call test_station_options()
  call test_submode_matrix()
  call test_stream_and_wspr_startup()
  call test_cli_to_wav_request_boundary()

contains

  subroutine parse_cli(cfg, program_name, stream_available, stdin_is_terminal, &
       a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, &
       a19, a20, a21, a22, len2)
    type(jt9_cli_config), intent(out) :: cfg
    character(len=*), intent(in) :: program_name
    logical, intent(in) :: stream_available, stdin_is_terminal
    character(len=*), intent(in), optional :: a1, a2, a3, a4, a5, a6, a7, a8, a9, a10
    character(len=*), intent(in), optional :: a11, a12, a13, a14, a15, a16, a17, a18
    character(len=*), intent(in), optional :: a19, a20, a21, a22
    integer, intent(in), optional :: len2

    character(len=500) :: argv(22)
    integer :: arg_lengths(22)
    integer :: n

    argv = ' '
    arg_lengths = 0
    n = 0
    call push_tok(argv, arg_lengths, n, a1);  call push_tok(argv, arg_lengths, n, a2)
    call push_tok(argv, arg_lengths, n, a3);  call push_tok(argv, arg_lengths, n, a4)
    call push_tok(argv, arg_lengths, n, a5);  call push_tok(argv, arg_lengths, n, a6)
    call push_tok(argv, arg_lengths, n, a7);  call push_tok(argv, arg_lengths, n, a8)
    call push_tok(argv, arg_lengths, n, a9);  call push_tok(argv, arg_lengths, n, a10)
    call push_tok(argv, arg_lengths, n, a11); call push_tok(argv, arg_lengths, n, a12)
    call push_tok(argv, arg_lengths, n, a13); call push_tok(argv, arg_lengths, n, a14)
    call push_tok(argv, arg_lengths, n, a15); call push_tok(argv, arg_lengths, n, a16)
    call push_tok(argv, arg_lengths, n, a17); call push_tok(argv, arg_lengths, n, a18)
    call push_tok(argv, arg_lengths, n, a19); call push_tok(argv, arg_lengths, n, a20)
    call push_tok(argv, arg_lengths, n, a21); call push_tok(argv, arg_lengths, n, a22)
    if (present(len2) .and. n >= 2) arg_lengths(2) = len2

    call parse_jt9_cli(argv, arg_lengths, n, program_name, stream_available, &
         stdin_is_terminal, cfg)
  end subroutine parse_cli

  subroutine push_tok(argv, arg_lengths, n, tok)
    character(len=500), intent(inout) :: argv(:)
    integer, intent(inout) :: arg_lengths(:)
    integer, intent(inout) :: n
    character(len=*), intent(in), optional :: tok
    if (.not. present(tok)) return
    n = n + 1
    argv(n) = tok
    arg_lengths(n) = len(tok)
  end subroutine push_tok

  subroutine assert_true(cond, msg)
    logical, intent(in) :: cond
    character(len=*), intent(in) :: msg
    if (.not. cond) then
       write(*, '(A)') 'FAIL: ' // msg
       error stop 1
    end if
  end subroutine assert_true

  subroutine test_help_and_version()
    type(jt9_cli_config) :: cfg
    character(len=16), parameter :: opts(4) = [character(len=16) :: '--help', '-h', '--version', '-v']
    integer :: i, p
    logical :: stream_avail
    character(len=10) :: pname

    do p = 1, 2
       stream_avail = (p == 2)
       pname = merge('wsjt-codec', 'jt9       ', stream_avail)
       do i = 1, size(opts)
          call parse_cli(cfg, trim(pname), stream_avail, .false., '-D', '5', '-E', '4', trim(opts(i)), 'missing.wav')
          if (i <= 2) then
             call assert_true(cfg%action == JT9_ACTION_HELP, 'help with out-of-range -D/-E and WAV')
          else
             call assert_true(cfg%action == JT9_ACTION_VERSION, 'version with out-of-range -D/-E and WAV')
          end if
       end do

       call parse_cli(cfg, trim(pname), stream_avail, .false., 'missing.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
            index(cfg%error_message, 'WAV decoding requires a mode') > 0, 'missing mode rejected')
    end do
  end subroutine test_help_and_version

  subroutine test_mtft8_scheduling_ranges()
    type(jt9_cli_config) :: cfg
    character(len=20), parameter :: d_opts(2) = [character(len=20) :: '-D', '--MTft8-StartTime']
    character(len=20), parameter :: e_opts(2) = [character(len=20) :: '-E', '--MTft8-DecSens']
    character(len=4), parameter :: e_bad(2) = [character(len=4) :: '0', '4']
    character(len=4), parameter :: d_ok(2) = [character(len=4) :: '0', '4']
    character(len=4), parameter :: e_ok(2) = [character(len=4) :: '1', '3']
    integer :: i, j

    do i = 1, 2
       call parse_cli(cfg, 'jt9', .false., .false., '--ft8', trim(d_opts(i)), '5', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
            index(cfg%error_message, 'invalid value for -D: 5') > 0 .and. &
            index(cfg%error_message, 'between 0 and 4') > 0, '-D 5 rejected for FT8 WAV')

       call parse_cli(cfg, 'jt9', .false., .false., '--jt65', trim(d_opts(i)), '5', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
            index(cfg%error_message, 'invalid value for -D: 5') > 0, '-D 5 rejected for JT65 WAV')

       call parse_cli(cfg, 'jt9', .false., .false., trim(d_opts(i)), '5', '--version')
       call assert_true(cfg%action == JT9_ACTION_VERSION, '-D 5 allowed with --version')

       do j = 1, 2
          call parse_cli(cfg, 'jt9', .false., .false., '--ft8', trim(d_opts(i)), trim(d_ok(j)), 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, '-D valid boundary accepted')
       end do
    end do

    do i = 1, 2
       do j = 1, 2
          call parse_cli(cfg, 'jt9', .false., .false., '--ft8', '-M', trim(e_opts(i)), trim(e_bad(j)), 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
               index(cfg%error_message, 'invalid value for -E: ' // trim(e_bad(j))) > 0 .and. &
               index(cfg%error_message, 'between 1 and 3') > 0, '-E out-of-range rejected for MTD')

          call parse_cli(cfg, 'jt9', .false., .false., '--jt65', trim(e_opts(i)), trim(e_bad(j)), 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
               index(cfg%error_message, 'invalid value for -E:') > 0, '-E out-of-range rejected for JT65')

          call parse_cli(cfg, 'jt9', .false., .false., trim(e_opts(i)), trim(e_bad(j)), '--version')
          call assert_true(cfg%action == JT9_ACTION_VERSION, '-E out-of-range allowed with --version')
       end do

       do j = 1, 2
          call parse_cli(cfg, 'jt9', .false., .false., '--ft8', trim(e_opts(i)), trim(e_ok(j)), 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, '-E valid boundary accepted')
       end do
    end do
  end subroutine test_mtft8_scheduling_ranges

  subroutine test_scalar_and_split_options()
    type(jt9_cli_config) :: cfg
    character(len=16), parameter :: split_opts(2) = [character(len=16) :: '-S', '--split']
    character(len=16), parameter :: pat_opts(2) = [character(len=16) :: '--patience', '-w']
    integer :: i

    call parse_cli(cfg, 'jt9', .false., .false., '-Q', '6')
    call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, 'jt9: invalid value') > 0, '-Q 6')
    call parse_cli(cfg, 'jt9', .false., .false., '-Q', 'invalid')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '-Q invalid')
    call parse_cli(cfg, 'jt9', .false., .false., '-N', '25')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '-N 25')
    call parse_cli(cfg, 'jt9', .false., .false., '-N', '13')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '-N 13')
    call parse_cli(cfg, 'jt9', .false., .false., '-N', '24')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '-N 24')
    call parse_cli(cfg, 'jt9', .false., .false., '-p', 'invalid')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '-p invalid')
    call parse_cli(cfg, 'jt9', .false., .false., '-m', 'invalid')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '-m invalid')
    call parse_cli(cfg, 'jt9', .false., .false., '--tr-period', 'invalid')
    call assert_true(cfg%action == JT9_ACTION_ERROR, '--tr-period invalid')

    call parse_cli(cfg, 'jt9', .false., .false., '--ft8', '-S', '2700', 'x.wav')
    call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%args%fsplit == 2700, '-S 2700 consumes value')

    do i = 1, 2
       call parse_cli(cfg, 'jt9', .false., .false., '-9', trim(split_opts(i)), '1800', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%args%fsplit == 1800, &
            'split sets fsplit=1800')
       call parse_cli(cfg, 'jt9', .false., .false., trim(split_opts(i)), 'invalid')
       call assert_true(cfg%action == JT9_ACTION_ERROR, 'split rejects invalid')
    end do

    do i = 1, 2
       call parse_cli(cfg, 'jt9', .false., .false., trim(pat_opts(i)), '0', '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%npatience == 0, &
            'patience 0 sets npatience=0 and consumes value once')
    end do
  end subroutine test_scalar_and_split_options

  subroutine test_fst4w_and_retired_options()
    type(jt9_cli_config) :: cfg
    character(len=16), parameter :: fst4w_opts(4) = [character(len=16) :: '-W', '--fst4w', '-Y', '--fst4w-hash']
    integer, parameter :: fst4w_modes(4) = [241, 241, 242, 242]
    character(len=16), parameter :: retired(2) = [character(len=16) :: '-T', '--tx-jt9']
    integer :: i

    do i = 1, 4
       call parse_cli(cfg, 'jt9', .false., .false., trim(fst4w_opts(i)), 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%mode == fst4w_modes(i), &
            'FST4W option maps to expected mode')
    end do

    do i = 1, 2
       call parse_cli(cfg, 'jt9', .false., .false., trim(retired(i)), '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_USAGE_ERROR .and. &
            index(cfg%error_message, 'error: unrecognised option: ' // trim(retired(i))) > 0, &
            'retired -T/--tx-jt9 rejected')
    end do
  end subroutine test_fst4w_and_retired_options

  subroutine test_station_options()
    type(jt9_cli_config) :: cfg
    character(len=16), parameter :: call_opts(4) = [character(len=16) :: '-c', '--my-call', '-x', '--his-call']
    character(len=16), parameter :: grid_opts(4) = [character(len=16) :: '-G', '--my-grid', '-g', '--his-grid']
    character(len=16), parameter :: short_station(4) = [character(len=16) :: '-c', '-x', '-G', '-g']
    character(len=500) :: over500
    integer :: i

    over500 = repeat('K', 500)

    do i = 1, 4
       call parse_cli(cfg, 'jt9', .false., .false., trim(call_opts(i)), achar(9) // 'PJ4/K1ABC' // achar(9), '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'trimmed call accepted')
       if (i <= 2) then
          call assert_true(cfg%args%mycall == 'PJ4/K1ABC', 'mycall normalized')
       else
          call assert_true(cfg%args%hiscall == 'PJ4/K1ABC', 'hiscall normalized')
       end if

       call parse_cli(cfg, 'jt9', .false., .false., trim(call_opts(i)), 'K1ABC/P123456')
       call assert_true(cfg%action == JT9_ACTION_ERROR, 'overlong call rejected')
    end do

    do i = 1, 4
       call parse_cli(cfg, 'jt9', .false., .false., trim(grid_opts(i)), achar(9) // 'EN37aa ', '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'trimmed grid accepted')
       if (i <= 2) then
          call assert_true(cfg%args%mygrid == 'EN37aa', 'mygrid normalized')
       else
          call assert_true(cfg%args%hisgrid == 'EN37aa', 'hisgrid normalized')
       end if

       call parse_cli(cfg, 'jt9', .false., .false., trim(grid_opts(i)), 'EN37abc')
       call assert_true(cfg%action == JT9_ACTION_ERROR, 'overlong grid rejected')
    end do

    do i = 1, 4
       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), '', '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'empty station option accepted')

       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), ' ' // achar(9) // ' ', '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'whitespace-only station option accepted')
    end do

    do i = 1, 2
       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), ' b ', '--ft8', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'padded blank sentinel accepted')
       if (i == 1) then
          call assert_true(cfg%args%mycall == ' ', 'mycall blank sentinel cleared')
       else
          call assert_true(cfg%args%hiscall == ' ', 'hiscall blank sentinel cleared')
       end if

       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), 'K1 ABC')
       call assert_true(cfg%action == JT9_ACTION_ERROR, 'call with space rejected')

       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), over500, len2=501)
       call assert_true(cfg%action == JT9_ACTION_ERROR, '501-char call rejected before truncation')
    end do

    do i = 3, 4
       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), 'EN 37')
       call assert_true(cfg%action == JT9_ACTION_ERROR, 'grid with space rejected')

       call parse_cli(cfg, 'jt9', .false., .false., trim(short_station(i)), 'EN' // achar(9) // '37')
       call assert_true(cfg%action == JT9_ACTION_ERROR, 'grid with tab rejected')
    end do
  end subroutine test_station_options

  subroutine test_submode_matrix()
    type(jt9_cli_config) :: cfg
    character(len=12), parameter :: b_opts(2) = [character(len=12) :: '-b', '--sub-mode']
    character(len=1), parameter :: valid_letters(8) = ['A', 'B', 'C', 'D', 'E', 'F', 'G', 'H']
    character(len=4), parameter :: bad_tokens(11) = [character(len=4) :: &
         '', 'a', 'h', 'AA', 'AB', 'A ', '1', 'I', 'Z', '@', '/']
    integer, parameter :: bad_lengths(11) = [0, 1, 1, 2, 2, 2, 1, 1, 1, 1, 1]
    character(len=8), parameter :: jt65_modes(2) = [character(len=8) :: '-6', '--jt65']
    character(len=4), parameter :: q65_periods(5) = [character(len=4) :: '15', '30', '60', '120', '300']
    integer, parameter :: q65_max_letters(5) = [4, 5, 6, 6, 6]
    character(len=20), parameter :: q65_limits(5) = [character(len=20) :: &
         'A-D for Q65 at 15 s', 'A-E for Q65 at 30 s', 'A-F for Q65', 'A-F for Q65', 'A-F for Q65']
    integer :: o, i, j

    do o = 1, 2
       do i = 1, size(valid_letters)
          call parse_cli(cfg, 'jt9', .false., .false., trim(b_opts(o)), valid_letters(i), '-9', 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%args%nsubmode == i - 1, &
               'valid submode letter accepted')
       end do

       do i = 1, size(bad_tokens)
          call parse_cli(cfg, 'jt9', .false., .false., trim(b_opts(o)), bad_tokens(i), len2=bad_lengths(i))
          call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
               index(cfg%error_message, 'invalid value for -b:') > 0, 'invalid submode token rejected')
       end do

       do i = 1, 2
          call parse_cli(cfg, 'jt9', .false., .false., trim(jt65_modes(i)), trim(b_opts(o)), 'C', 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'JT65 accepts C')
          call parse_cli(cfg, 'jt9', .false., .false., trim(jt65_modes(i)), trim(b_opts(o)), 'D', 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
               index(cfg%error_message, 'A-C for JT65') > 0, 'JT65 rejects D')
          call parse_cli(cfg, 'jt9', .false., .false., trim(b_opts(o)), 'D', trim(jt65_modes(i)), 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
               index(cfg%error_message, 'A-C for JT65') > 0, 'JT65 rejects D regardless of order')
       end do

       call parse_cli(cfg, 'jt9', .false., .false., '-4', trim(b_opts(o)), 'G', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'JT4 accepts G')
       call parse_cli(cfg, 'jt9', .false., .false., '-4', trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, 'A-G for JT4') > 0, 'JT4 rejects H')
       call parse_cli(cfg, 'jt9', .false., .false., trim(b_opts(o)), 'H', '-4', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, 'A-G for JT4') > 0, 'JT4 order')

       call parse_cli(cfg, 'jt9', .false., .false., '-9', trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'JT9 accepts H')

       do i = 1, size(q65_periods)
          call parse_cli(cfg, 'jt9', .false., .false., '--q65', '-p', trim(q65_periods(i)), trim(b_opts(o)), &
               valid_letters(q65_max_letters(i)), 'x.wav')
          call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%args%nsubmode == q65_max_letters(i) - 1, &
               'Q65 accepts the widest submode at ' // trim(q65_periods(i)) // ' s')
          do j = q65_max_letters(i) + 1, 7
             call parse_cli(cfg, 'jt9', .false., .false., '--q65', '-p', trim(q65_periods(i)), trim(b_opts(o)), &
                  valid_letters(j), 'x.wav')
             call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, trim(q65_limits(i))) > 0, &
                  'Q65 rejects submode ' // valid_letters(j) // ' at ' // trim(q65_periods(i)) // ' s')
             call parse_cli(cfg, 'jt9', .false., .false., trim(b_opts(o)), valid_letters(j), '-p', trim(q65_periods(i)), &
                  '--q65', 'x.wav')
             call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, trim(q65_limits(i))) > 0, &
                  'Q65 rejects submode ' // valid_letters(j) // ' at ' // trim(q65_periods(i)) // ' s regardless of order')
          end do
       end do

       call parse_cli(cfg, 'jt9', .false., .false., trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
            index(cfg%error_message, 'WAV decoding requires a mode') > 0, 'submode without mode rejected')
       call parse_cli(cfg, 'jt9', .false., .false., '-6', '-9', trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%mode == 9, '-6 -9 selects JT9')
       call parse_cli(cfg, 'jt9', .false., .false., '-9', '-6', trim(b_opts(o)), 'D', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, 'A-C for JT65') > 0, '-9 -6 selects JT65')
       call parse_cli(cfg, 'jt9', .false., .false., '-8', '-6', trim(b_opts(o)), 'D', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. index(cfg%error_message, 'A-C for JT65') > 0, '-8 -6 selects JT65')
       call parse_cli(cfg, 'jt9', .false., .false., '-6', '-8', trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%mode == 8, '-6 -8 selects FT8')
       call parse_cli(cfg, 'jt9', .false., .false., '-8', trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, '-8 accepts H')
       call parse_cli(cfg, 'jt9', .false., .false., '-k', trim(b_opts(o)), 'H', 'x.wav')
       call assert_true(cfg%action == JT9_ACTION_DECODE_WAV .and. cfg%mode == 144, '-k accepts H')
    end do
  end subroutine test_submode_matrix

  subroutine test_stream_and_wspr_startup()
    type(jt9_cli_config) :: cfg
    character(len=8), parameter :: pairs(2, 4) = reshape([character(len=8) :: &
         '-6', '-9', '-9', '-6', '--jt65', '--jt9', '--jt9', '--jt65'], [2, 4])
    integer :: i

    call parse_cli(cfg, 'wsjt-codec', .true., .false., '--stream', 'x.wav')
    call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
         index(cfg%error_message, 'WAV decoding requires a mode') > 0, 'wsjt-codec --stream with WAV needs mode')

    call parse_cli(cfg, 'wsjt-codec', .true., .false., '-b', 'D', '--jt65')
    call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
         index(cfg%error_message, 'A-C for JT65') > 0, 'wsjt-codec rejects invalid startup submode')

    do i = 1, 4
       call parse_cli(cfg, 'wsjt-codec', .true., .false., trim(pairs(1, i)), trim(pairs(2, i)))
       call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
            index(cfg%error_message, '-6 and -9 cannot be combined') > 0, 'wsjt-codec rejects combined -6/-9')
    end do

    call parse_cli(cfg, 'wsjt-codec', .true., .true.)
    call assert_true(cfg%action == JT9_ACTION_HELP, 'wsjt-codec on terminal shows help')

    call parse_cli(cfg, 'wsjt-codec', .true., .false., '-D', '5', '-E', '0')
    call assert_true(cfg%action == JT9_ACTION_STREAM .and. cfg%mode == 8, &
         'WAV-only -D/-E ranges do not reject stream startup')

    call parse_cli(cfg, 'jt9', .false., .false., '-2', '-p', '60', 'x.wav')
    call assert_true(cfg%action == JT9_ACTION_WSPR_UNAVAILABLE, 'jt9 rejects WSPR before period check')

    call parse_cli(cfg, 'wsjt-codec', .true., .false., '-2', '-p', '60', 'x.wav')
    call assert_true(cfg%action == JT9_ACTION_ERROR .and. &
         index(cfg%error_message, 'must be 120 seconds for WSPR') > 0, 'wsjt-codec rejects non-120s WSPR')
  end subroutine test_stream_and_wspr_startup

  subroutine test_cli_to_wav_request_boundary()
    type(jt9_cli_config) :: cfg
    type(attempt_request) :: req

    call parse_cli(cfg, 'jt9', .false., .false., '-9', '--split', '1800', '-H', '3200', '-b', 'C', '-l', 'x.wav')
    call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'JT9 split CLI parses')
    call build_wav_request(cfg%args, cfg%mode, cfg%trperiod, 1234, 50, .false., 1_c_int64_t, 1, 0, req)
    call assert_true(req%mode == 9 .and. req%jt9%search_low_hz == 1800 .and. &
         req%jt9%search_high_hz == 3200 .and. req%jt9%submode == 2 .and. req%jt9%low_sidelobes == 1, &
         'JT9 CLI options propagate into attempt_request')

    call parse_cli(cfg, 'jt9', .false., .false., '--ft8', '-M', '-C', '1', '-E', '1', '-R', '1', '-N', '2', &
         '-Z', '-L', '1100', '-H', '1300', '-c', 'PJ4/K1ABC', '-x', 'W9XYZ', '-g', 'EN37', 'x.wav')
    call assert_true(cfg%action == JT9_ACTION_DECODE_WAV, 'MTD FT8 CLI parses')
    call build_wav_request(cfg%args, cfg%mode, cfg%trperiod, 133430, 49, .true., 1_c_int64_t, 1, 0, req)
    call assert_true(req%mode == 8 .and. req%ft8%mtd == 1 .and. req%ft8%cycles == 1 .and. &
         req%ft8%threads == 2 .and. req%ft8%receive_sensitivity == 1 .and. &
         req%ft8%wide_dx_search == 0 .and. req%ft8%search_low_hz == 1100 .and. &
         req%ft8%search_high_hz == 1300, 'MTD FT8 CLI options propagate into attempt_request')
  end subroutine test_cli_to_wav_request_boundary

end program test_jt9_cli_parse
