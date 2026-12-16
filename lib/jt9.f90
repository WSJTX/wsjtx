program jt9

! Decoder for JT9.  Can run stand-alone, reading data from *.wav files;
! or as the back end of wsjt-x, with data placed in a shared memory region.

  use prog_args
  use, intrinsic :: iso_c_binding
  use FFTW3
  use timer_module, only: timer
  use timer_impl, only: init_timer, fini_timer
  use readwav
  use jt9_input_validation, only: parse_wav_filename_nutc, adjust_wav_nutc
  use, intrinsic :: iso_fortran_env, only: error_unit
  use streaming_emit, only: streaming_emit_set_enabled
  use jt9_params_init, only: init_default_params, init_streaming_extra_fields, cli_args_t
  use jt9_cli, only: JT9_ACTION_DECODE_WAV, JT9_ACTION_STREAM, JT9_ACTION_SHMEM, &
       JT9_ACTION_HELP, JT9_ACTION_VERSION, JT9_ACTION_WSPR_UNAVAILABLE, &
       JT9_ACTION_ERROR, JT9_ACTION_USAGE_ERROR, &
       jt9_cli_config, parse_jt9_cli, print_jt9_help
  use decode_completion_module, only: decode_completion_result, write_decode_completion
  use decoder_engine, only: attempt_request, host_decode_context, engine_host_decode_request
  use jt9_wav_request, only: build_wav_request
  use jt9_wav_policy, only: WAV_BLOCK_SAMPLES, wav_read_plan, wav_decode_pass, wav_pass_plan, &
       plan_wav_read, plan_wav_passes
  use msk144_file, only: msk144_file_options, decode_msk144_file
  use fftw_wisdom, only: save_wisdom
  use streaming_control, only: MODE_WSPR

  include 'jt9com.f90'

  interface
     subroutine jt9_print_version() bind(C, name='jt9_print_version')
     end subroutine jt9_print_version
     ! True in wsjt-codec (lib/streaming_io.f90), false in jt9 (lib/jt9_stream_stub.f90).
     logical function jt9_stream_available()
     end function jt9_stream_available
     ! wsjt-codec's is in lib/stream_setmode.c; jt9's stub is never asked.
     function stream_stdin_is_terminal() bind(C, name='stream_stdin_is_terminal')
       import :: c_int
       integer(c_int) :: stream_stdin_is_terminal
     end function stream_stdin_is_terminal
     ! wsjt-codec's is in lib/codec_wspr_file.c; jt9's stub refuses (lib/jt9_wspr_stub.f90).
     function wspr_file(infile, data_dir, dial_mhz, dial_given, depth, decode_finished) &
          bind(C, name='wsjt_codec_wspr_file')
       import :: c_char, c_double, c_int
       character(kind=c_char), intent(in) :: infile(*), data_dir(*)
       real(c_double), value :: dial_mhz
       integer(c_int), value :: dial_given, depth, decode_finished
       integer(c_int) :: wspr_file
     end function wspr_file
     function wspr_data_dir(data_dir) bind(C, name='wsjt_codec_wspr_data_dir')
       import :: c_char, c_int
       character(kind=c_char), intent(in) :: data_dir(*)
       integer(c_int) :: wspr_data_dir
     end function wspr_data_dir
  end interface

  type(jt9_cli_config) :: cfg
  type(cli_args_t) :: args
  type(decode_completion_result) :: msk_completion
  type(msk144_file_options) :: msk_options
  type(wav_read_plan) :: read_plan
  type(wav_pass_plan) :: pass_plan
  integer :: ipass, prefix_samples, nargs, i
  integer*2 id2a(180000)
  integer(c_short), allocatable :: wav_samples(:)
  character(len=500), allocatable :: argv(:)
  integer, allocatable :: arg_lengths(:)
  integer(C_INT) iret
  type(wav_header) wav
  real*8 TRperiod
  integer(c_int) :: engine_attempt_no, engine_valid_samples
  integer(c_int64_t) :: engine_input_id

  character(len=500) optarg, infile
  character wisfile*256
  character(len=10) :: program_name

  integer :: arglen, offset, remain, mode, samples_read, wav_status
  logical :: stream_available, stdin_is_terminal, use_mtd_fft_plans, wav_utc_has_seconds
  logical :: fftw_initialized

  type(dec_data), allocatable :: shared_data
  common/patience/npatience,nthreads
  common/decstats/ntry65a,ntry65b,n65a,n65b,num9,numfano
  data npatience/1/,nthreads/1/,wisfile/' '/

  stream_available = jt9_stream_available()
  program_name = 'jt9'
  if (stream_available) program_name = 'wsjt-codec'
  stdin_is_terminal = .false.
  if (stream_available) stdin_is_terminal = stream_stdin_is_terminal() /= 0
  use_mtd_fft_plans = .false.
  fftw_initialized = .false.

  nargs = command_argument_count()
  allocate(argv(max(1, nargs)), arg_lengths(max(1, nargs)))
  argv = ' '
  arg_lengths = 0
  do i = 1, nargs
     call get_command_argument(i, argv(i), arg_lengths(i))
  end do
  call parse_jt9_cli(argv, arg_lengths, nargs, trim(program_name), stream_available, &
       stdin_is_terminal, cfg)
  deallocate(argv, arg_lengths)

  select case (cfg%action)
  case (JT9_ACTION_VERSION)
     call jt9_print_version()
     stop
  case (JT9_ACTION_HELP)
     call print_jt9_help(6, trim(program_name), stream_available)
     stop
  case (JT9_ACTION_USAGE_ERROR)
     write(error_unit, *) trim(cfg%error_message)
     call print_jt9_help(6, trim(program_name), stream_available)
     stop
  case (JT9_ACTION_ERROR)
     write(error_unit, '(A)') trim(cfg%error_message)
     stop 2
  case (JT9_ACTION_WSPR_UNAVAILABLE)
     iret = wspr_file(c_null_char, c_null_char, 0.d0, 0, 0, 0)
     stop 2
  end select

  shm_key = cfg%shm_key
  ipc_lock_path = cfg%ipc_lock_path
  exe_dir = cfg%exe_dir
  data_dir = cfg%data_dir
  temp_dir = cfg%temp_dir
  share_dir = cfg%share_dir
  lquiet = cfg%lquiet
  npatience = cfg%npatience
  nthreads = cfg%nthreads
  mode = cfg%mode
  TRperiod = cfg%trperiod
  offset = cfg%offset
  remain = cfg%remain
  args = cfg%args

  ntry65a=0
  ntry65b=0
  n65a=0
  n65b=0
  num9=0
  numfano=0

  if (cfg%action /= JT9_ACTION_DECODE_WAV) then
     if (cfg%action == JT9_ACTION_STREAM) then
        call streaming_emit_set_enabled(.true.)
        allocate(shared_data)
        ! jt9's stub refuses here, before anything is written.
        if (.not. stream_available) call jt9_stream(shared_data, mode, TRperiod)
        call init_fftw()
        call init_timer (trim(data_dir)//'/timer.out')
        shared_data%id2 = 0

        ! Common params first, then streaming-only fields.
        call init_default_params(shared_data%params, mode, TRperiod, args)
        call init_streaming_extra_fields(shared_data%params, args)

        ! Without -F the stream starts at WSJT-X's F Tol for the mode, which
        ! it sets from this NTOL_UNSET (lib/streaming_apply.f90).
        if (.not. args%have_ntol) shared_data%params%ntol = -999999

        call jt9_stream(shared_data, mode, TRperiod)
     else
        if (.not. stream_available) call init_fftw()
        call jt9a()       !We're running under control of WSJT-X (shared memory)
     end if
     go to 999
  endif

  nflatten=0
  ! -a is checked as wsprd checks it, before timer.out opens there, so an
  ! unusable one gets wsprd's message and status 1, as wsprd gives.
  if (mode == MODE_WSPR) then
     if (wspr_data_dir(trim(data_dir)//c_null_char) /= 0) stop 1
  end if
  do iarg = offset + 1, offset + remain
     call get_command_argument (iarg, optarg, arglen)
     infile = optarg(:min(arglen, len(optarg)))
     if (mode == MODE_WSPR) then
        ! wsprd reads the file itself; its lines go out through C's stdout.
        if (iarg .eq. offset + 1) then
           call init_fftw()
           call init_timer (trim(data_dir)//'/timer.out')
           call timer('jt9     ',0)
        endif
        call flush(6)
        if (wspr_file(infile(:min(arglen, len(infile)))//c_null_char,                &
             trim(data_dir)//c_null_char, cfg%wspr_dial, cfg%wspr_dial_given,        &
             int(args%ndepth, c_int), merge(0, 1, lquiet)) /= 0) stop 1
        cycle
     end if
     call wav%read (infile, wav_status, optarg)
     if (wav_status /= 0) then
        write(error_unit, '(A)') trim(program_name) // ': cannot read WAV file ' // trim(infile) // &
             ': ' // trim(optarg)
        call stop_wav_error()
     end if
     nfsample=wav%audio_format%sample_rate
     if (nfsample /= 12000 .and. .not. (mode == 4 .and. nfsample == 11025)) then
        close(unit=wav%lun)
        write(error_unit, '(A,I0,A)') trim(program_name) // ': unsupported ',nfsample, &
             ' Hz WAV sample rate for the selected mode'
        call stop_wav_error()
     end if
     call parse_wav_filename_nutc(infile, nutc, wav_utc_has_seconds)
     nutc=adjust_wav_nutc(mode,nutc,wav_utc_has_seconds)
     read_plan=plan_wav_read(mode,TRperiod,nfsample)
     kstep=WAV_BLOCK_SAMPLES
     k=0
     engine_valid_samples=0
     nhsym=0
     if(iarg .eq. offset + 1) then
        call init_fftw()
        allocate(wav_samples(NMAX))
        call init_timer (trim(data_dir)//'/timer.out')
        call timer('jt9     ',0)
     endif
     wav_samples=0          ! Fixed-window decoders and gates need silence beyond this file.
     do iblk=1,read_plan%block_count
        k0=(iblk-1)*kstep
        k=min(iblk*kstep,read_plan%sample_count)
        if(k.gt.read_plan%read_limit) exit
        call timer('read_wav',0)
        call wav%read_samples(wav_samples(k0+1:k), samples_read, &
             wav_status, optarg)
        call timer('read_wav',1)
        if (wav_status /= 0) then
           close(unit=wav%lun)
           write(error_unit, '(A)') trim(program_name) // ': cannot read WAV file ' // &
                trim(infile) // ': ' // trim(optarg)
           call stop_wav_error()
        end if
        if (samples_read == 0) then
           if(mode.ne.9.or.engine_valid_samples.eq.0) print*,'EOF on input file ',trim(infile)
           exit
        end if
        engine_valid_samples=k0+samples_read
        nhsym=(k-2048)/kstep
        if(read_plan%half_symbol_limit>0 .and. nhsym>=read_plan%half_symbol_limit) exit
        if (samples_read < k-k0) then
           if(mode.ne.9) print*,'EOF on input file ',trim(infile)
           exit
        end if
     enddo
     close(unit=wav%lun)
     engine_input_id=int(iarg-offset,c_int64_t)
     engine_attempt_no=0

     if (mode.eq.144) then
        msk_options=msk144_file_options(int(TRperiod),nutc,args%ntol,args%nrxfreq,args%ndepth, &
             args%mycall,args%hiscall)
        call decode_msk144_file(wav_samples, msk_options, data_dir, msk_completion)
        if (.not. lquiet) call write_decode_completion(msk_completion)
        call flush(6)
        cycle
     endif

     pass_plan=plan_wav_passes(mode,args%multift8,cfg%ndecoderstart,cfg%nmtft8decsens,nhsym, &
          engine_valid_samples)
     args%lft8lowth=pass_plan%low_threshold
     args%lft8subpass=pass_plan%subtract_pass
     do ipass=1,pass_plan%count
        if(pass_plan%passes(ipass)%prefix_copy) then
           prefix_samples=pass_plan%passes(ipass)%stage*WAV_BLOCK_SAMPLES
           id2a(:prefix_samples)=wav_samples(:prefix_samples)
           id2a(prefix_samples+1:)=0
           call run_engine_wav(id2a,pass_plan%passes(ipass))
        else
           call run_engine_wav(wav_samples,pass_plan%passes(ipass))
        endif
     enddo
  enddo

  call timer('jt9     ',1)
  call timer('jt9     ',101)

999 continue

! Output decoder statistics
  call fini_timer ()

! Save FFTW wisdom (jt9, the GUI's worker, in place) and free memory
  if (fftw_initialized) then
     if(len(trim(wisfile)).gt.0) then
        if(.not.stream_available) then
           iret=fftwf_export_wisdom_to_filename(wisfile)
        else if(.not.save_wisdom(wisfile)) then
           write(error_unit,'(4a)') trim(program_name),                         &
                ': could not save the FFTW wisdom to ',trim(data_dir),          &
                '/jt9_wisdom.dat; the old file stays'
        endif
     endif
     if (allocated(wav_samples)) then
        use_mtd_fft_plans=mode.eq.8 .and. args%multift8
     else if (allocated(shared_data)) then
        use_mtd_fft_plans=mode.eq.8 .and. shared_data%params%lmultift8
     endif
     if(use_mtd_fft_plans) then
        call four2avar(a,-1,1,1,1)
        call filbigvar(-1.,0,0.,0,0.,0.,0)       !used for FFT plans for FT8 multithread detector
     else
        call four2a(a,-1,1,1,1)
     endif
     call fftwf_cleanup_threads()
     call fftwf_cleanup()
  end if
  if (allocated(wav_samples)) deallocate(wav_samples)
  if (allocated(shared_data)) deallocate(shared_data)

contains

  subroutine init_fftw()
    if (fftw_initialized) return
    iret=fftwf_init_threads()            !Initialize FFTW threading
    ! Default to 1 thread, but use nthreads for the big ones
    call fftwf_plan_with_nthreads(1)
    ! Import FFTW wisdom, if available
    wisfile=trim(data_dir)//'/jt9_wisdom.dat'// C_NULL_CHAR
    iret=fftwf_import_wisdom_from_filename(wisfile)
    fftw_initialized=.true.
  end subroutine init_fftw

  subroutine stop_wav_error()
    if (allocated(wav_samples)) deallocate(wav_samples)
    stop 2
  end subroutine stop_wav_error

  subroutine run_engine_wav(samples, pass)
    integer*2, intent(inout) :: samples(*)
    type(wav_decode_pass), intent(in) :: pass
    type(decode_completion_result) :: completion
    type(attempt_request) :: wav_request
    type(host_decode_context) :: wav_context
    integer :: now
    intrinsic :: time

    now=0
    if(mode==66) now=time()
    engine_attempt_no=engine_attempt_no+1
    call build_wav_request(args,mode,TRperiod,nutc,pass%stage,pass%mtd, &
         engine_input_id,engine_attempt_no,now,wav_request)
    wav_context=host_decode_context(legacy_mode=mode,utc=nutc,half_symbol_stage=pass%stage, &
         print_hash22=mode.eq.242)
    call engine_host_decode_request(samples,wav_request,wav_context,nfsample,completion,0, &
         pass%sample_count)
    if(.not.completion%available) return
    if(.not.lquiet) call write_decode_completion(completion)
    call flush(6)
  end subroutine run_engine_wav

end program jt9
