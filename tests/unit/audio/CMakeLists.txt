add_executable (test_bwf_file test_bwf_file.cpp)
target_link_libraries (test_bwf_file wsjt_qtmm wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_bwf_file test_bwf_file)

if (WSJT_BUILD_UTILS)
  add_executable (test_echosim_wav_trailer test_echosim_wav_trailer.cpp)
  target_link_libraries (test_echosim_wav_trailer wsjt_qtmm ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
  target_compile_definitions (test_echosim_wav_trailer PRIVATE
    ECHOSIM_EXECUTABLE="$<TARGET_FILE:echosim>")
  add_dependencies (test_echosim_wav_trailer echosim)
  wsjt_add_qt_test (test_echosim_wav_trailer test_echosim_wav_trailer)
  if (WSJT_ENABLE_TSAN)
    set_property (TEST test_echosim_wav_trailer APPEND PROPERTY ENVIRONMENT
      "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
  endif ()
endif ()

add_executable (test_wspr_recording
  test_wspr_recording.cpp
  ${CMAKE_SOURCE_DIR}/WSPR/WsprRecording.cpp)
target_include_directories (test_wspr_recording PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_wspr_recording
  wsjt_qtmm wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_wspr_recording test_wspr_recording)

add_executable (test_wav_input_loading
  test_wav_input_loading.cpp
  ${CMAKE_SOURCE_DIR}/Audio/WavInputLoader.cpp)
target_link_libraries (test_wav_input_loading
  wsjt_qtmm wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_wav_input_loading test_wav_input_loading)

add_executable (test_wav_load_coordinator
  test_wav_load_coordinator.cpp
  ${CMAKE_SOURCE_DIR}/Audio/WavLoadCoordinator.cpp)
target_link_libraries (test_wav_load_coordinator wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_wav_load_coordinator test_wav_load_coordinator)
set_tests_properties (test_wav_load_coordinator PROPERTIES TIMEOUT 15)

add_executable (test_tx_playback_diagnostics
  test_tx_playback_diagnostics.cpp
  ${CMAKE_SOURCE_DIR}/Audio/TxPlaybackDiagnostics.cpp)
target_link_libraries (test_tx_playback_diagnostics ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tx_playback_diagnostics test_tx_playback_diagnostics)

add_executable (test_rx_audio_buffer_policy test_rx_audio_buffer_policy.cpp)
target_link_libraries (test_rx_audio_buffer_policy ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_rx_audio_buffer_policy test_rx_audio_buffer_policy)

add_executable (test_tx_request test_tx_request.cpp)
target_link_libraries (test_tx_request ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tx_request test_tx_request)

add_executable (test_tx_audio_queue
  test_tx_audio_queue.cpp
  ${CMAKE_SOURCE_DIR}/Audio/TxAudioQueue.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/JttyPcmFifo.cpp)
target_link_libraries (test_tx_audio_queue ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tx_audio_queue test_tx_audio_queue)

add_executable (test_rx_stream_conditioner
  test_rx_stream_conditioner.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp)
target_link_libraries (test_rx_stream_conditioner
  wsjt_fort_common ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
target_include_directories (test_rx_stream_conditioner PRIVATE ${CMAKE_BINARY_DIR})
wsjt_add_qt_test (test_rx_stream_conditioner test_rx_stream_conditioner)
set_tests_properties (test_rx_stream_conditioner PROPERTIES
  TIMEOUT 30 LABELS "receive-handoff")

add_executable (test_audio_input_stream_descriptor
  test_audio_input_stream_descriptor.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioInputSource.hpp
  ${CMAKE_SOURCE_DIR}/Audio/FixtureAudioInput.cpp
  ${CMAKE_SOURCE_DIR}/DecDataMutex.cpp
  ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp
  ${CMAKE_SOURCE_DIR}/Detector/Detector.cpp)
target_link_libraries (test_audio_input_stream_descriptor
  wsjt_qtmm ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_audio_input_stream_descriptor
  test_audio_input_stream_descriptor)

add_executable (test_detector_d2_capacity
  test_detector_d2_capacity.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/DecDataMutex.cpp
  ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp
  ${CMAKE_SOURCE_DIR}/Detector/Detector.cpp)
target_link_libraries (test_detector_d2_capacity
  ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_detector_d2_capacity test_detector_d2_capacity)
set_tests_properties (test_detector_d2_capacity PROPERTIES TIMEOUT 30)

add_executable (test_sound_input
  test_sound_input.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioInputSource.hpp
  ${CMAKE_SOURCE_DIR}/Audio/soundin.cpp
  ${CMAKE_SOURCE_DIR}/Logger.cpp)
target_link_libraries (test_sound_input
  wsjt_qtmm wsjt_qt Boost::log_setup ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_sound_input test_sound_input)

add_executable (test_fixture_audio_output
  test_fixture_audio_output.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp
  ${CMAKE_SOURCE_DIR}/Audio/FixtureSoundOutput.cpp)
target_link_libraries (test_fixture_audio_output
  wsjt_qtmm ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_fixture_audio_output test_fixture_audio_output)

add_executable (test_sound_output
  test_sound_output.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp
  ${CMAKE_SOURCE_DIR}/Audio/soundout.cpp
  ${CMAKE_SOURCE_DIR}/Logger.cpp)
target_link_libraries (test_sound_output wsjt_qt Boost::log_setup ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
if (WSJTX_QT_MAJOR STREQUAL "6")
  find_package (Qt6 COMPONENTS MultimediaPrivate QUIET)
  if (TARGET Qt6::MultimediaPrivate)
    target_link_libraries (test_sound_output Qt6::MultimediaPrivate)
    target_compile_definitions (test_sound_output PRIVATE WSJTX_HAVE_QT6_MULTIMEDIA_PRIVATE=1)
  endif ()
endif ()
if (WSJTX_QT_MAJOR STREQUAL "5")
  add_library (sound_output_test_plugin MODULE sound_output_test_plugin.cpp)
  target_link_libraries (sound_output_test_plugin ${WSJT_QT_PACKAGE}::Multimedia)
  set (sound_output_test_plugin_root "${CMAKE_CURRENT_BINARY_DIR}/sound-output-plugins/$<CONFIG>")
  set_target_properties (sound_output_test_plugin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${sound_output_test_plugin_root}/audio"
    RUNTIME_OUTPUT_DIRECTORY "${sound_output_test_plugin_root}/audio")
  target_compile_definitions (test_sound_output PRIVATE
    SOUND_OUTPUT_TEST_PLUGIN_ROOT="${sound_output_test_plugin_root}")
  add_dependencies (test_sound_output sound_output_test_plugin)
endif ()
wsjt_add_qt_test (test_sound_output test_sound_output)

add_executable (test_modulator
  test_modulator.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/Modulator.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp)
target_link_libraries (test_modulator
  wsjt_fort_common ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_modulator test_modulator)

add_executable (test_receive_audio_handoff
  test_receive_audio_handoff.cpp
  receive_reference_probe.f90
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/DecDataMutex.cpp
  ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp
  ${CMAKE_SOURCE_DIR}/Detector/Detector.cpp)
target_link_libraries (test_receive_audio_handoff
  wsjt_fort_common ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
target_include_directories (test_receive_audio_handoff PRIVATE ${CMAKE_BINARY_DIR})
set (receive_handoff_scenarios
    arrival_jitter_preserves_committed_prefix
    arrival_clock_tracks_independent_rate
    arrival_backlog_keeps_counted_positions
    arrival_stall_waits_for_counted_catchup
    arrival_catchup_discards_uncertain_pending_audio
    arrival_catchup_setting_changes
    arrival_catchup_context_cancellation_does_not_compress_time
    arrival_catchup_repeated_stall_preserves_accepted_prefix
    arrival_continuous_catchup_preserves_segment
    disciplined_large_gap_uses_corrected_rate
    arrival_pause_requires_current_drain_at_recovery
    arrival_holdover_expires_without_drainage
    arrival_counted_gap_accounts_for_read_timeout
    clock_resampler_preserves_packetization_and_gaps
    arrival_finish_flushes_only_captured_tail
    disciplined_continuous_segment_boundaries
    positioned_late_start
    positioned_late_start_skips_reference_prefix
    wspr_downsample_silence_resets_and_matches_replay
    positioned_late_start_blocked_resets_positioning
    echo_capture_starts_at_first_sample
    echo_quarantine_recovers_without_utc_boundary
    positioned_fractional_period_crosses_midnight
    positioned_downsampling_keeps_boundary_history
    unknown_gap_retains_prefix_and_recovers_at_boundary
    recovery_requires_new_drainage_after_more_loss
    unreasonable_count_seals_prefix
    positioned_continuous_gaps
    positioned_continuous_context_keeps_sample_time
    recovery_waits_for_an_available_boundary
    positioned_counted_gaps
    positioned_period_boundaries
    positioned_write_splits_boundaries
    positioned_replay_reanchors_live_input
    positioned_block_size_change_reanchors_partial_input
    block_size_changes_preserve_captured_partial_audio
    continuous_end_overflow_keeps_original_session
    continuous_detached_batch_excludes_later_publications
    continuous_receive_preserves_partial_block_across_clock_wrap
    continuous_stop_flushes_only_captured_downsampled_audio
    continuous_mailbox_overrun_is_explicit_and_rearms_notification
    downsamplersRetainIndependentHistory
    detectorTracksInputRateAcrossSources
    continuousRateChangeFlushesOldGeometry
    producersRemainIsolatedAcrossSourceSwitch
    queued_prefix_without_reuse
    handoff_rejects_gaps_and_disk_stale_work
    queued_period_must_retain_identity
    reference_input_packetization
    echo_metadata_vs_append
    echo_metadata_vs_reset
    stale_echo_metadata_must_not_modify_next_period)
wsjt_add_qt_test (test_receive_audio_handoff
  test_receive_audio_handoff ${receive_handoff_scenarios})

# refspectrum has saved accumulation state, so keep DSP cases in fresh
# processes.
set (receive_handoff_isolated_scenarios
    reference_measurement_vs_append
    reference_measurement_vs_reset
    reference_application_preserves_uncommitted_suffix
    reference_application_packetization
    reference_measurement_packetization
    reference_measurement_survives_unwritable_file)
set (receive_handoff_tests test_receive_audio_handoff)
foreach (scenario IN LISTS receive_handoff_isolated_scenarios)
  wsjt_add_qt_test (test_receive_${scenario}
    test_receive_audio_handoff ${scenario})
  list (APPEND receive_handoff_tests test_receive_${scenario})
endforeach ()
set_tests_properties (${receive_handoff_tests} PROPERTIES
  TIMEOUT 30 LABELS "receive-handoff")
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_receive_audio_handoff PROPERTIES TIMEOUT 180)
  # Do not inherit GUI event-dispatch suppressions: they can hide the very
  # application callback accesses that these tests are intended to expose.
  set_tests_properties (${receive_handoff_tests} PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:exitcode=66")
  # Reference file I/O triggers a libgfortran-internal lock-order warning.
  set_tests_properties (
    test_receive_reference_application_preserves_uncommitted_suffix
    test_receive_reference_application_packetization
    test_receive_reference_measurement_packetization PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:exitcode=66:detect_deadlocks=0")
endif ()

add_executable (test_fast_decode_ownership
  test_fast_decode_ownership.cpp
  ${CMAKE_SOURCE_DIR}/FastDecode.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/DecDataMutex.cpp
  ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp
  ${CMAKE_SOURCE_DIR}/Detector/Detector.cpp)
target_link_libraries (test_fast_decode_ownership
  wsjt_fort_common ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
target_include_directories (test_fast_decode_ownership PRIVATE ${CMAKE_BINARY_DIR})
wsjt_add_qt_test (test_fast_decode_ownership test_fast_decode_ownership
  captures_submission_inputs capture_does_not_race_live_append
  overlapping_jobs_retain_submission_identity)
set_tests_properties (test_fast_decode_ownership PROPERTIES
  TIMEOUT 30 LABELS "receive-handoff;fast-decode-ownership")
if (WSJT_ENABLE_TSAN)
  wsjt_add_qt_test (test_fast_decode_overlap_does_not_race_decoder
    test_fast_decode_ownership
      overlapping_submission_does_not_race_decoder)
  set_tests_properties (test_fast_decode_ownership
    test_fast_decode_overlap_does_not_race_decoder PROPERTIES
    TIMEOUT 30 LABELS "receive-handoff;fast-decode-ownership"
    ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:exitcode=66")
endif ()

# The codec's slot-mode pack and render against the GUI's generators and its
# Modulator. One process per mode, so each starts from a fresh GUI's and a
# fresh codec's transmit hash tables.
add_executable (test_wsjt_codec_slot_encode
  test_wsjt_codec_slot_encode.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/Modulator.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp)
target_include_directories (test_wsjt_codec_slot_encode PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_wsjt_codec_slot_encode
  wsjt_fort_common ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
target_compile_definitions (test_wsjt_codec_slot_encode PRIVATE
  WSJT_CODEC_EXECUTABLE="$<TARGET_FILE:wsjt-codec>")
add_dependencies (test_wsjt_codec_slot_encode wsjt-codec)
# The GUI's stack: the test runs the GUI's Fox generation, foxfilt's 2.4 MB array, in process.
if (WIN32)
  set_property (TARGET test_wsjt_codec_slot_encode APPEND_STRING PROPERTY LINK_FLAGS " -Wl,--stack,16777216")
endif ()
# Without a console (a Windows runner) QtTest writes to the debugger, not to ctest.
set (slot_encode_environment "QT_FORCE_STDERR_LOGGING=1")
if (WSJT_ENABLE_TSAN)
  list (APPEND slot_encode_environment "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()
foreach (function ft8 ft4 ft4PhaseWrap fst4 fst4w q65 msk144 jt4 jt9 jt65 wspr tune echo singleTones fastJt9 cwId
    ranges fst4Long retunes lateStart rangeStates heard msk144Tables cwIdStation foxSlots foxTransmitState foxSequences superFox transmitState jttyUnchanged
    readyListsEncodes decodesItsOwnRender renderAfterDecode refusals accepted)
  wsjt_add_qt_test (test_wsjt_codec_slot_encode_${function}
    test_wsjt_codec_slot_encode ${function})
  set_tests_properties (test_wsjt_codec_slot_encode_${function} PROPERTIES
    LABELS "streaming;encode;runtime" TIMEOUT 300 ENVIRONMENT "${slot_encode_environment}")
endforeach ()

file (MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/fixwav_modules)
add_executable (fixwav_test_driver
  ${CMAKE_SOURCE_DIR}/lib/wavhdr.f90
  ${CMAKE_SOURCE_DIR}/lib/fixwav.f90)
set_target_properties (fixwav_test_driver PROPERTIES
  AUTOMOC OFF
  Fortran_MODULE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/fixwav_modules)
target_include_directories (fixwav_test_driver PRIVATE
  ${CMAKE_CURRENT_BINARY_DIR}/fixwav_modules)

add_executable (test_fixwav test_fixwav.cpp)
target_link_libraries (test_fixwav ${WSJT_QT_PACKAGE}::Test)
target_compile_definitions (test_fixwav PRIVATE
  FIXWAV_EXECUTABLE="$<TARGET_FILE:fixwav_test_driver>")
add_dependencies (test_fixwav fixwav_test_driver)
wsjt_add_qt_test (test_fixwav test_fixwav)
set_tests_properties (test_fixwav PROPERTIES TIMEOUT 30)


add_executable (test_audio_source_router
  test_audio_source_router.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioInputSource.hpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioSourceRouter.cpp
  ${CMAKE_SOURCE_DIR}/Audio/soundin.cpp
  ${CMAKE_SOURCE_DIR}/Logger.cpp)
target_link_libraries (test_audio_source_router
  wsjt_qtmm wsjt_qt Boost::log_setup ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
target_include_directories (test_audio_source_router PRIVATE ${CMAKE_BINARY_DIR})
add_test (NAME test_audio_source_router COMMAND test_audio_source_router)
set_tests_properties (test_audio_source_router PROPERTIES TIMEOUT 60)


add_executable (test_sound_output_router
  test_sound_output_router.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioDevice.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp
  ${CMAKE_SOURCE_DIR}/Audio/SoundOutputRouter.cpp
  ${CMAKE_SOURCE_DIR}/Audio/soundout.cpp
  ${CMAKE_SOURCE_DIR}/Logger.cpp)
target_link_libraries (test_sound_output_router
  wsjt_qtmm wsjt_qt Boost::log_setup ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
add_test (NAME test_sound_output_router COMMAND test_sound_output_router)
set_tests_properties (test_sound_output_router PROPERTIES TIMEOUT 90)
if (HAVE_HAMLIB_STREAM_API)
  find_package (Threads REQUIRED)
  add_executable (test_hamlib_stream_session
    test_hamlib_stream_session.cpp
    ${CMAKE_SOURCE_DIR}/Transceiver/HamlibStreamSession.cpp
    ${CMAKE_SOURCE_DIR}/Transceiver/HamlibStreamSessionFailure.cpp)
  target_link_libraries (test_hamlib_stream_session
    Hamlib::Hamlib Threads::Threads ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
  target_include_directories (test_hamlib_stream_session PRIVATE ${CMAKE_BINARY_DIR})
  add_test (NAME test_hamlib_stream_session COMMAND test_hamlib_stream_session)
  set_tests_properties (test_hamlib_stream_session PROPERTIES TIMEOUT 30)
endif ()

add_executable (test_hamlib_audio_input
  test_hamlib_audio_input.cpp
  ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp
  ${CMAKE_SOURCE_DIR}/Detector/Detector.cpp
  ${CMAKE_SOURCE_DIR}/Logger.cpp)
target_link_libraries (test_hamlib_audio_input
  wsjt_qtmm wsjt_qt Boost::log_setup ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia
  ${WSJT_QT_PACKAGE}::Network)
target_include_directories (test_hamlib_audio_input PRIVATE ${CMAKE_BINARY_DIR})
if (RIGCTLD_EXE)
  target_compile_definitions (test_hamlib_audio_input PRIVATE
    WSJT_TEST_RIGCTLD="${RIGCTLD_EXE}")
endif ()
add_test (NAME test_hamlib_audio_input COMMAND test_hamlib_audio_input)
set_tests_properties (test_hamlib_audio_input PROPERTIES TIMEOUT 90)

if (HAVE_HAMLIB_STREAM_API)
  add_executable (test_hamlib_audio_decode
    test_hamlib_audio_decode.cpp
    ${CMAKE_SOURCE_DIR}/Audio/RxStreamConditioner.cpp
    ${CMAKE_SOURCE_DIR}/Detector/Detector.cpp
    ${CMAKE_SOURCE_DIR}/Logger.cpp)
  target_link_libraries (test_hamlib_audio_decode
    wsjt_qtmm wsjt_qt test_decoder_engine_signal Boost::log_setup ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
  target_include_directories (test_hamlib_audio_decode PRIVATE ${CMAKE_BINARY_DIR})
  add_test (NAME test_hamlib_audio_decode COMMAND test_hamlib_audio_decode)
  set_tests_properties (test_hamlib_audio_decode PROPERTIES TIMEOUT 30)

endif ()

add_executable (test_hamlib_audio_output
  test_hamlib_audio_output.cpp
  ${CMAKE_SOURCE_DIR}/Audio/SoundOutputRouter.cpp
  ${CMAKE_SOURCE_DIR}/Audio/soundout.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/Modulator.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/JttyTxStream.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp
  ${CMAKE_SOURCE_DIR}/Logger.cpp)
target_link_libraries (test_hamlib_audio_output
  wsjt_qt wsjt_fort_common Boost::log_setup ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
target_include_directories (test_hamlib_audio_output PRIVATE ${CMAKE_BINARY_DIR})
add_test (NAME test_hamlib_audio_output COMMAND test_hamlib_audio_output)
set_tests_properties (test_hamlib_audio_output PROPERTIES TIMEOUT 60)
add_executable (test_iq_channelizer
  test_iq_channelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp)
target_link_libraries (test_iq_channelizer ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_channelizer test_iq_channelizer)

add_executable (test_iq_decode_merge
  test_iq_decode_merge.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqDecodeMerge.cpp)
target_link_libraries (test_iq_decode_merge ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_decode_merge test_iq_decode_merge)

add_executable (test_iq_time_anchor
  test_iq_time_anchor.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_time_anchor ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_time_anchor test_iq_time_anchor)

add_executable (test_iq_tx_antenna test_iq_tx_antenna.cpp)
target_include_directories (test_iq_tx_antenna PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_iq_tx_antenna ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_tx_antenna test_iq_tx_antenna)

add_executable (test_iq_receive_pipeline
  test_iq_receive_pipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_receive_pipeline ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_receive_pipeline test_iq_receive_pipeline)

add_executable (test_iq_receive_writer
  test_iq_receive_writer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceiveWriter.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_receive_writer ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_receive_writer test_iq_receive_writer)

add_executable (test_iq_spectrum
  test_iq_spectrum.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqSpectrum.cpp)
target_link_libraries (test_iq_spectrum ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_spectrum test_iq_spectrum)

add_executable (test_iq_multi_channel_rx
  test_iq_multi_channel_rx.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiChannelRx.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_multi_channel_rx ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_multi_channel_rx test_iq_multi_channel_rx)
set_tests_properties (test_iq_multi_channel_rx PROPERTIES TIMEOUT 10)

add_executable (test_iq_stream_rate
  test_iq_stream_rate.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiChannelRx.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqSpectrum.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_stream_rate ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_stream_rate test_iq_stream_rate)
set_tests_properties (test_iq_stream_rate PROPERTIES TIMEOUT 10)

add_executable (test_iq_waterfall_clicks
  test_iq_waterfall_clicks.cpp
  ${CMAKE_SOURCE_DIR}/widgets/IqWaterfall.cpp
  ${CMAKE_SOURCE_DIR}/widgets/WindowGeometryGuard.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqSpectrum.cpp)
target_link_libraries (test_iq_waterfall_clicks ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_waterfall_clicks test_iq_waterfall_clicks)
set_tests_properties (test_iq_waterfall_clicks PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

add_executable (test_iq_hunt_panel
  test_iq_hunt_panel.cpp
  ${CMAKE_SOURCE_DIR}/widgets/IqHuntPanel.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntScheduler.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntQueue.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntRun.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqDecodeText.cpp)
target_link_libraries (test_iq_hunt_panel ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_hunt_panel test_iq_hunt_panel)
set_tests_properties (test_iq_hunt_panel PROPERTIES TIMEOUT 30)

add_executable (test_iq_multi_decoder
  test_iq_multi_decoder.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiDecoder.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqDecodeText.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqDecodeMerge.cpp)
target_link_libraries (test_iq_multi_decoder ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_multi_decoder test_iq_multi_decoder)
set_tests_properties (test_iq_multi_decoder PROPERTIES TIMEOUT 10)

add_executable (test_iq_center
  test_iq_center.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqCenter.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiChannelRx.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_center ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_center test_iq_center)
set_tests_properties (test_iq_center PROPERTIES TIMEOUT 10)

add_executable (test_iq_hunt_slots
  test_iq_hunt_slots.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntSlots.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiChannelRx.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_hunt_slots ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_hunt_slots test_iq_hunt_slots)
set_tests_properties (test_iq_hunt_slots PROPERTIES TIMEOUT 10)

add_executable (test_iq_multi_channel_hub
  test_iq_multi_channel_hub.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiChannelHub.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqMultiChannelRx.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqReceivePipeline.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqChannelizer.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqTimeAnchor.cpp)
target_link_libraries (test_iq_multi_channel_hub ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_multi_channel_hub test_iq_multi_channel_hub)
set_tests_properties (test_iq_multi_channel_hub PROPERTIES TIMEOUT 20)

add_executable (test_iq_hunt_queue_run
  test_iq_hunt_queue_run.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntQueue.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntRun.cpp)
target_link_libraries (test_iq_hunt_queue_run ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_hunt_queue_run test_iq_hunt_queue_run)
set_tests_properties (test_iq_hunt_queue_run PROPERTIES TIMEOUT 10)

add_executable (test_iq_hunt_scheduler
  test_iq_hunt_scheduler.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntScheduler.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntQueue.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqHuntRun.cpp
  ${CMAKE_SOURCE_DIR}/Audio/IqDecodeText.cpp)
target_link_libraries (test_iq_hunt_scheduler ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_iq_hunt_scheduler test_iq_hunt_scheduler)
set_tests_properties (test_iq_hunt_scheduler PROPERTIES TIMEOUT 30)
