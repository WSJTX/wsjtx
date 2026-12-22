module jt65_pipeline_callback

  use jt65_decode
  implicit none

  integer :: callback_count
  integer :: callback_freq, callback_nflip
  real :: callback_sync, callback_dt, callback_width
  character(len=22) :: callback_message

contains

  subroutine capture_callback(this, sync, snr, dt, freq, drift, nflip, width, &
       decoded, ft, qual, nsmo, nsum, minsync)
    class(jt65_decoder), intent(inout) :: this
    real, intent(in) :: sync, dt, width
    integer, intent(in) :: snr, freq, drift, nflip, ft, qual, nsmo, nsum, minsync
    character(len=22), intent(in) :: decoded

    callback_count = callback_count + 1
    callback_sync = sync
    callback_dt = dt
    callback_freq = freq
    callback_nflip = nflip
    callback_width = width
    callback_message = decoded
  end subroutine capture_callback

end module jt65_pipeline_callback

program test_jt65_decode_pipeline

  use iso_fortran_env, only: real32
  use, intrinsic :: ieee_arithmetic, only: ieee_is_finite
  use jt65_decode
  use jt65_pipeline_callback
  use jt65_mod, only: s1, s3a
  use jt65_test_fixture
  use jt65_test_vectors
  implicit none

  real(real32), allocatable :: samples(:)
  allocate(samples(jt65_sample_count))
  call test_clean_modes_and_reuse(samples)
  call test_ooo_signal(samples)
  call test_duplicate_average_cursor
  deallocate(samples)
  print '(a)', 'JT65 decoder pipeline tests passed'

contains

  subroutine require(condition, description)
    logical, intent(in) :: condition
    character(len=*), intent(in) :: description

    if (.not. condition) then
       print '(a)', 'FAIL: '//description
       error stop 1
    end if
  end subroutine require

  subroutine decode_signal(decoder_to_use, waveform, submode, receive_frequency, vhf)
    type(jt65_decoder), intent(inout) :: decoder_to_use
    real(real32), intent(in) :: waveform(:)
    integer, intent(in) :: submode
    integer, intent(in), optional :: receive_frequency
    logical, intent(in), optional :: vhf
    integer, parameter :: single_decode = 32, vhf_profile = 64
    integer :: nfqso, flags

    nfqso = 1500
    if (present(receive_frequency)) nfqso = receive_frequency
    flags = single_decode
    if (present(vhf)) then
       if (vhf) flags = ior(flags, vhf_profile)
    end if

    callback_count = 0
    call decoder_to_use%decode(capture_callback, waveform, 52 * jt65_sample_rate, &
         newdat=.true., nutc=1, nf1=1300, nf2=2100, nfqso=nfqso, ntol=20, &
         nsubmode=submode, minsync=0, nagain=.true., n2pass=1, nrobust=.false., &
         ntrials=1000, naggressive=5, ndepth=2, emedelay=-999.9, clearave=.true., &
         mycall='K1ABC       ', hiscall='W9XYZ       ', hisgrid='FN42  ', &
         nexp_decode=flags, nQSOProgress=6, ljt65apon=.false.)
  end subroutine decode_signal

  subroutine require_decode(expected_message, description)
    character(len=*), intent(in) :: expected_message, description
    character(len=22) :: expected

    expected = padded_message(expected_message)
    call require(callback_count == 1, description//' emits exactly one callback')
    call require(callback_message == expected, description//' message')
    call require(abs(real(callback_freq) - 1500.0) <= 4.0, description//' frequency')
    call require(abs(callback_dt) <= 1.0, description//' timing')
    call require(callback_sync > 0.0, description//' sync metric')
    call require(ieee_is_finite(callback_sync), description//' finite sync metric')
    call require(ieee_is_finite(callback_dt), description//' finite timing')
    call require(ieee_is_finite(callback_width), description//' finite width metric')
  end subroutine require_decode

  subroutine test_clean_modes_and_reuse(waveform)
    real(real32), intent(out) :: waveform(:)
    type(jt65_decoder) :: decoder
    real(real32), allocatable :: silence(:)

    call make_jt65_wave(waveform, standard_tones, 1, 1500.0_real64)
    ! The broad search band contains the signal even when the tuned window misses it.
    call decode_signal(decoder, waveform, 0, receive_frequency=1900)
    call require(callback_count == 0, 'HF signal outside the tuned window produces no callback')

    call decode_signal(decoder, waveform, 0)
    call require_decode('K1ABC W9XYZ FN42', 'JT65A in the tuned window')

    allocate(silence(size(waveform)), source=0.0_real32)
    call decode_signal(decoder, silence, 0)
    call require(callback_count == 0, 'reused decoder silence produces no callback')

    call decode_signal(decoder, waveform, 0)
    call require_decode('K1ABC W9XYZ FN42', 'JT65A after silence')

    call make_jt65_wave(waveform, standard_tones, 4, 1500.0_real64)
    call decode_signal(decoder, waveform, 2)
    call require_decode('K1ABC W9XYZ FN42', 'JT65C after JT65A')
  end subroutine test_clean_modes_and_reuse

  subroutine test_ooo_signal(waveform)
    real(real32), intent(inout) :: waveform(:)
    type(jt65_decoder) :: ooo_decoder

    call make_jt65_wave(waveform, ooo_tones, 1, 1500.0_real64)
    call decode_signal(ooo_decoder, waveform, 0, vhf=.true.)
    call require_decode('K1ABC W9XYZ FN42', 'JT65A VHF OOO signal')
    call require(callback_nflip < 0, 'JT65A VHF OOO signal polarity')

    call decode_signal(ooo_decoder, waveform, 0)
    call require(callback_count == 0, 'JT65A HF OOO signal is rejected')
  end subroutine test_ooo_signal

  subroutine test_duplicate_average_cursor
    integer :: nsave, ndepth, neme, nftt, nsum, ndeepave, nQSOProgress
    integer :: ntrials, naggressive
    logical :: clear_avg65, ljt65apon
    character(len=12) :: mycall, hiscall
    character(len=6) :: hisgrid
    character(len=22) :: avemsg, deepave
    real :: qave

    s1=0.0
    s3a=0.0
    nsave=0
    ndepth=3
    neme=0
    nftt=-1
    nsum=-1
    ndeepave=0
    nQSOProgress=0
    ntrials=1000
    naggressive=5
    clear_avg65=.true.
    ljt65apon=.false.
    mycall='K1ABC       '
    hiscall='W9XYZ       '
    hisgrid='FN42  '

    call avg65(1,nsave,1.0,0.0,1,1500,1,100,ndepth,.false.,ntrials, &
         naggressive,clear_avg65,neme,mycall,hiscall,hisgrid,nftt,avemsg, &
         qave,deepave,nsum,ndeepave,nQSOProgress,ljt65apon)
    call require(nsave == 1 .and. nsum == 1, &
         'first average observation occupies the initial slot')

    nsave=2
    call avg65(1,nsave,1.0,0.0,1,1500,1,100,ndepth,.false.,ntrials, &
         naggressive,clear_avg65,neme,mycall,hiscall,hisgrid,nftt,avemsg, &
         qave,deepave,nsum,ndeepave,nQSOProgress,ljt65apon)
    call require(nsave == 1 .and. nsum == 1 .and. nftt == 0, &
         'duplicate average observation does not advance the ring')
  end subroutine test_duplicate_average_cursor

end program test_jt65_decode_pipeline
