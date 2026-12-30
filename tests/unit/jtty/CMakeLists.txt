add_executable (test_jtty_pack test_jtty_pack.f90)
target_include_directories (test_jtty_pack PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_pack)

add_executable (test_jtty_genjtty_text test_jtty_genjtty_text.f90)
target_include_directories (test_jtty_genjtty_text PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_genjtty_text)
add_test (NAME test_jtty_genjtty_text COMMAND test_jtty_genjtty_text)
set_tests_properties (test_jtty_genjtty_text PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_genjtty_text: all checks passed"
  TIMEOUT 60
)

add_executable (test_jtty_transmit_text test_jtty_transmit_text.cpp)
target_link_libraries (test_jtty_transmit_text PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_transmit_text)
wsjt_add_qt_test (test_jtty_transmit_text test_jtty_transmit_text)
set_tests_properties (test_jtty_transmit_text PROPERTIES TIMEOUT 60)

add_executable (test_jtty_transmit_encoder test_jtty_transmit_encoder.cpp)
target_link_libraries (test_jtty_transmit_encoder PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_transmit_encoder)
wsjt_add_qt_test (test_jtty_transmit_encoder test_jtty_transmit_encoder)
set_tests_properties (test_jtty_transmit_encoder PROPERTIES TIMEOUT 120)

add_executable (test_jtty_transmit_host test_jtty_transmit_host.cpp)
target_link_libraries (test_jtty_transmit_host PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_transmit_host)
wsjt_add_qt_test (test_jtty_transmit_host test_jtty_transmit_host)
set_tests_properties (test_jtty_transmit_host PROPERTIES TIMEOUT 120)

add_executable (test_jtty_source_codec test_jtty_source_codec.f90)
target_include_directories (test_jtty_source_codec PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_source_codec)
add_test (NAME test_jtty_source_codec COMMAND test_jtty_source_codec)
set_tests_properties (test_jtty_source_codec PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_source_codec: all checks passed"
)

add_executable (test_tbcc test_tbcc.f90)
target_include_directories (test_tbcc PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_tbcc)
add_test (NAME test_tbcc COMMAND test_tbcc)
set_tests_properties (test_tbcc PROPERTIES
  PASS_REGULAR_EXPRESSION "test_tbcc: all checks passed"
)

add_executable (test_jtty_block_pow test_jtty_block_pow.f90)
target_include_directories (test_jtty_block_pow PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_block_pow)
add_test (NAME test_jtty_block_pow COMMAND test_jtty_block_pow)
set_tests_properties (test_jtty_block_pow PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_block_pow: all checks passed"
)

add_executable (test_jtty_message_matching test_jtty_message_matching.f90)
target_include_directories (test_jtty_message_matching PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_message_matching)
add_test (NAME test_jtty_message_matching COMMAND test_jtty_message_matching)
set_tests_properties (test_jtty_message_matching PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_message_matching: all checks passed"
)

add_executable (test_jtty_receive_state test_jtty_receive_state.f90)
target_include_directories (test_jtty_receive_state PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_receive_state)
add_test (NAME test_jtty_receive_state COMMAND test_jtty_receive_state)
set_tests_properties (test_jtty_receive_state PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_receive_state: all checks passed"
)

add_executable (test_jtty_adjacent_decode test_jtty_adjacent_decode.f90)
target_include_directories (test_jtty_adjacent_decode PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_adjacent_decode)
add_test (NAME test_jtty_adjacent_decode COMMAND test_jtty_adjacent_decode)
# These decoder tests are compute-heavy under ARM emulation. Their timeouts
# include headroom for hosted-runner variability.
set_tests_properties (test_jtty_adjacent_decode PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_adjacent_decode: all checks passed"
  TIMEOUT 180
)

add_executable (test_jtty_wide_channel_search test_jtty_wide_channel_search.f90)
target_include_directories (test_jtty_wide_channel_search PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_wide_channel_search)
add_test (NAME test_jtty_wide_channel_search COMMAND test_jtty_wide_channel_search)
set_tests_properties (test_jtty_wide_channel_search PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_wide_channel_search: all checks passed"
  TIMEOUT 180
)

add_executable (test_jtty_structured_decode
  test_jtty_structured_decode.f90
  jtty_cpp_n1mm_smoke.cpp)
target_include_directories (test_jtty_structured_decode PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_structured_decode)
target_link_libraries (test_jtty_structured_decode PRIVATE ${WSJT_QT_PACKAGE}::Core)
add_test (NAME test_jtty_structured_decode COMMAND test_jtty_structured_decode)
set_tests_properties (test_jtty_structured_decode PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_structured_decode: all checks passed"
  TIMEOUT 240
)

add_executable (test_jtty_overlap_decode test_jtty_overlap_decode.f90)
target_include_directories (test_jtty_overlap_decode PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_overlap_decode)
add_test (NAME test_jtty_overlap_decode COMMAND test_jtty_overlap_decode)
set_tests_properties (test_jtty_overlap_decode PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_overlap_decode: all checks passed"
  TIMEOUT 180
)

add_test (NAME test_jtty_overlap_decode_480 COMMAND test_jtty_overlap_decode 480)
set_tests_properties (test_jtty_overlap_decode_480 PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_overlap_decode: all checks passed"
  TIMEOUT 240
)

add_executable (test_jtty_alias_decode test_jtty_alias_decode.f90)
target_include_directories (test_jtty_alias_decode PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_alias_decode)
add_test (NAME test_jtty_alias_decode COMMAND test_jtty_alias_decode --routine)
set_tests_properties (test_jtty_alias_decode PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_alias_decode: all checks passed"
  TIMEOUT 180
)

add_executable (test_jtty_sticky_retry test_jtty_sticky_retry.f90)
target_include_directories (test_jtty_sticky_retry PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_sticky_retry)
add_test (NAME test_jtty_sticky_retry COMMAND test_jtty_sticky_retry)
set_tests_properties (test_jtty_sticky_retry PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_sticky_retry: all checks passed"
  TIMEOUT 60
)

add_executable (test_jtty_windowed_decode test_jtty_windowed_decode.f90)
target_include_directories (test_jtty_windowed_decode PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_windowed_decode)
add_test (NAME test_jtty_windowed_decode COMMAND test_jtty_windowed_decode)
set_tests_properties (test_jtty_windowed_decode PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_windowed_decode: all checks passed"
  TIMEOUT 180
)

add_executable (test_jtty_gap_merge test_jtty_gap_merge.f90)
target_include_directories (test_jtty_gap_merge PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_gap_merge)
add_test (NAME test_jtty_gap_merge COMMAND test_jtty_gap_merge)
set_tests_properties (test_jtty_gap_merge PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_gap_merge: all checks passed"
  TIMEOUT 180
)

configure_file(${CMAKE_SOURCE_DIR}/tests/fixtures/jtty/jtty_msgs.txt "${CMAKE_CURRENT_BINARY_DIR}/jtty_msgs.txt" COPYONLY)

add_test (NAME test_jtty_pack COMMAND test_jtty_pack)
set_tests_properties (test_jtty_pack PROPERTIES
  WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
  PASS_REGULAR_EXPRESSION "^ 3     3    67 14     NOW IS THE TIME FOR ALL GOOD MEN TO COME TO THE AID OF THEIR PARTY\.;^ 3     3    52 11     THE QUICK BROWN FOX JUMPED OVER THE LAZY DOG, TWICE\.;\nTotal messages: 36   Number of errors:  0\n$"
)

add_executable (test_jtty_frequency_window test_jtty_frequency_window.f90)
wsjt_link_common_fortran (test_jtty_frequency_window)
add_test (NAME test_jtty_frequency_window COMMAND test_jtty_frequency_window)

add_executable (test_jtty_surface_ranges test_jtty_surface_ranges.f90)
wsjt_link_common_fortran (test_jtty_surface_ranges)
add_test (NAME test_jtty_surface_ranges COMMAND test_jtty_surface_ranges)
set_tests_properties (test_jtty_surface_ranges PROPERTIES TIMEOUT 180)

add_executable (test_jtty_surface_cache test_jtty_surface_cache.f90)
wsjt_link_common_fortran (test_jtty_surface_cache)
add_test (NAME test_jtty_surface_cache COMMAND test_jtty_surface_cache)
set_tests_properties (test_jtty_surface_cache PROPERTIES TIMEOUT 180)

add_executable (test_jtty_display_layout test_jtty_display_layout.f90)
target_include_directories (test_jtty_display_layout PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_display_layout)
add_test (NAME test_jtty_display_layout COMMAND test_jtty_display_layout)
set_tests_properties (test_jtty_display_layout PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_display_layout: all checks passed"
  TIMEOUT 120
)

add_executable (test_jtty_final_window test_jtty_final_window.f90)
target_include_directories (test_jtty_final_window PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_final_window)
add_test (NAME test_jtty_final_window COMMAND test_jtty_final_window)
set_tests_properties (test_jtty_final_window PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_final_window: all checks passed"
  TIMEOUT 180
)

add_executable (test_jtty_get_updates test_jtty_get_updates.f90)
target_include_directories (test_jtty_get_updates PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_get_updates)
add_test (NAME test_jtty_get_updates COMMAND test_jtty_get_updates)
set_tests_properties (test_jtty_get_updates PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_get_updates: all checks passed"
)

add_executable (test_jtty_txstream
  test_jtty_txstream.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/JttyPcmFifo.cpp
  ${CMAKE_SOURCE_DIR}/Audio/TxAudioQueue.cpp
  ${CMAKE_SOURCE_DIR}/Modulator/JttyTxStream.cpp
  ${CMAKE_SOURCE_DIR}/Audio/AudioOutputSink.hpp)
target_link_libraries (test_jtty_txstream wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_jtty_txstream test_jtty_txstream)
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_jtty_txstream PROPERTIES
    ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;TSAN_OPTIONS=${wsjt_tsan_gui_options}")
endif ()

add_executable (test_jtty_messages test_jtty_messages.cpp)
target_link_libraries (test_jtty_messages PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_messages)
wsjt_add_qt_test (test_jtty_messages test_jtty_messages)

add_executable (test_jtty_filler test_jtty_filler.cpp)
target_link_libraries (test_jtty_filler PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_filler)
wsjt_add_qt_test (test_jtty_filler test_jtty_filler)
set_tests_properties (test_jtty_filler PROPERTIES TIMEOUT 60)

add_executable (test_jtty_continuous_decode test_jtty_continuous_decode.f90)
target_include_directories (test_jtty_continuous_decode PRIVATE ${CMAKE_BINARY_DIR})
wsjt_link_common_fortran (test_jtty_continuous_decode)
add_test (NAME test_jtty_continuous_decode COMMAND test_jtty_continuous_decode)
set_tests_properties (test_jtty_continuous_decode PROPERTIES
  PASS_REGULAR_EXPRESSION "test_jtty_continuous_decode: all checks passed"
  TIMEOUT 300
)

add_executable (test_jtty_spectrum
  test_jtty_spectrum.cpp
  ${CMAKE_SOURCE_DIR}/widgets/JttySpectrum.cpp)
target_link_libraries (test_jtty_spectrum PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_spectrum)
wsjt_add_qt_test (test_jtty_spectrum test_jtty_spectrum)

add_executable (test_jtty_waterfall
  test_jtty_waterfall.cpp
  ${CMAKE_SOURCE_DIR}/widgets/plotter.cpp)
target_link_libraries (test_jtty_waterfall PRIVATE wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_waterfall)
wsjt_add_qt_test (test_jtty_waterfall test_jtty_waterfall)
set_tests_properties (test_jtty_waterfall PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_jtty_recording
  test_jtty_recording.cpp
  ${CMAKE_SOURCE_DIR}/JttyRecording.cpp)
target_link_libraries (test_jtty_recording wsjt_qtmm wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Multimedia)
wsjt_add_qt_test (test_jtty_recording test_jtty_recording)

add_executable (test_jtty_receive_history test_jtty_receive_history.cpp)
target_link_libraries (test_jtty_receive_history ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_jtty_receive_history test_jtty_receive_history)

add_executable (test_jtty_receive_line test_jtty_receive_line.cpp)
target_link_libraries (test_jtty_receive_line ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_jtty_receive_line test_jtty_receive_line)
set_tests_properties (test_jtty_receive_line PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_jtty_receive_results
  test_jtty_receive_results.cpp
  ${CMAKE_SOURCE_DIR}/JttyReceiveResultController.cpp
  ${CMAKE_SOURCE_DIR}/Radio.cpp)
target_link_libraries (test_jtty_receive_results ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_jtty_receive_results test_jtty_receive_results)
set_tests_properties (test_jtty_receive_results PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_jtty_tx_lifecycle test_jtty_tx_lifecycle.cpp)
target_link_libraries (test_jtty_tx_lifecycle ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_jtty_tx_lifecycle test_jtty_tx_lifecycle)

add_executable (test_jtty_transmit_queue test_jtty_transmit_queue.cpp)
target_link_libraries (test_jtty_transmit_queue ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_jtty_transmit_queue test_jtty_transmit_queue)

add_executable (test_jtty_live_entry test_jtty_live_entry.cpp)
target_link_libraries (test_jtty_live_entry PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_live_entry)
wsjt_add_qt_test (test_jtty_live_entry test_jtty_live_entry)

add_executable (test_jtty_key_router
  test_jtty_key_router.cpp
  ${CMAKE_SOURCE_DIR}/widgets/JttyKeyRouter.cpp)
target_link_libraries (test_jtty_key_router PRIVATE ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_jtty_key_router test_jtty_key_router)
set_tests_properties (test_jtty_key_router PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_jtty_macro_sets
  test_jtty_macro_sets.cpp
  ${CMAKE_SOURCE_DIR}/widgets/JttyMacroSets.cpp)
target_link_libraries (test_jtty_macro_sets PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_macro_sets)
wsjt_add_qt_test (test_jtty_macro_sets test_jtty_macro_sets)

add_executable (test_jtty_style_buttons
  test_jtty_style_buttons.cpp
  ${CMAKE_SOURCE_DIR}/widgets/JttyMacroSets.cpp)
target_compile_definitions (test_jtty_style_buttons PRIVATE WSJTX_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_jtty_style_buttons PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_style_buttons)
wsjt_add_qt_test (test_jtty_style_buttons test_jtty_style_buttons)
add_executable (test_jtty_waterfall_calls test_jtty_waterfall_calls.cpp)
target_link_libraries (test_jtty_waterfall_calls PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_waterfall_calls)
wsjt_add_qt_test (test_jtty_waterfall_calls test_jtty_waterfall_calls)

add_executable (test_waterfall_calls_ft8 test_waterfall_calls_ft8.cpp)
target_link_libraries (test_waterfall_calls_ft8 wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
add_test (NAME test_waterfall_calls_ft8 COMMAND test_waterfall_calls_ft8)
wsjt_enable_qt_automoc (test_waterfall_calls_ft8)

add_executable (test_jtty_n1mm test_jtty_n1mm.cpp)
target_link_libraries (test_jtty_n1mm PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_jtty_n1mm)
wsjt_add_qt_test (test_jtty_n1mm test_jtty_n1mm)

add_executable (test_mmttyif
  test_mmttyif.cpp
  ${CMAKE_SOURCE_DIR}/widgets/MMTTYIF.cpp
)
target_link_libraries (test_mmttyif ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_mmttyif test_mmttyif)
# Connection setup may retry for several seconds on slow Windows runners.
set_tests_properties (test_mmttyif PROPERTIES TIMEOUT 30)

add_executable (test_jtty_tbcc_list_decoder test_jtty_tbcc_list_decoder.f90)
wsjt_link_common_fortran (test_jtty_tbcc_list_decoder)
add_test (NAME test_jtty_tbcc_list_decoder COMMAND test_jtty_tbcc_list_decoder)

add_executable (test_jtty_tbcc_decoder test_jtty_tbcc_decoder.f90)
wsjt_link_common_fortran (test_jtty_tbcc_decoder)
add_test (NAME test_jtty_tbcc_decoder COMMAND test_jtty_tbcc_decoder)

add_executable (test_jtty_tbcc_code_profile test_jtty_tbcc_code_profile.f90)
wsjt_link_common_fortran (test_jtty_tbcc_code_profile)
add_test (NAME test_jtty_tbcc_code_profile COMMAND test_jtty_tbcc_code_profile)

add_executable (test_jtty_frequency_mixer test_jtty_frequency_mixer.f90)
wsjt_link_common_fortran (test_jtty_frequency_mixer)
add_test (NAME test_jtty_frequency_mixer COMMAND test_jtty_frequency_mixer)

add_executable (test_jtty_payload_correlators test_jtty_payload_correlators.f90)
wsjt_link_common_fortran (test_jtty_payload_correlators)
add_test (NAME test_jtty_payload_correlators COMMAND test_jtty_payload_correlators)

add_executable (test_jtty_replay_ownership
  test_jtty_replay_ownership.cpp
  ${CMAKE_SOURCE_DIR}/DecDataMutex.cpp)
target_link_libraries (test_jtty_replay_ownership
  ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_jtty_replay_ownership test_jtty_replay_ownership)
set_tests_properties (test_jtty_replay_ownership PROPERTIES
  TIMEOUT 30 LABELS "receive-handoff;jtty-replay")
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_jtty_replay_ownership PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=halt_on_error=1:exitcode=66")
endif ()

# The codec's JTTY receive end to end through QProcess. The test
# synthesizes its transmissions with the common Fortran library; rjtty, when
# built, is the reference for the in-tree sample.
add_executable (test_wsjt_codec_jtty test_wsjt_codec_jtty.cpp)
target_include_directories (test_wsjt_codec_jtty PRIVATE ${CMAKE_BINARY_DIR} ${FFTW3_INCLUDE_DIRS})
target_link_libraries (test_wsjt_codec_jtty PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_wsjt_codec_jtty)
target_compile_definitions (test_wsjt_codec_jtty PRIVATE
  WSJT_CODEC_EXECUTABLE="$<TARGET_FILE:wsjt-codec>"
  FT8_ENGINE_WAV="${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/ft8-engine.wav"
  JTTY_SAMPLE_WAV="${CMAKE_SOURCE_DIR}/samples/JTTY/261105_101915_567.wav")
add_dependencies (test_wsjt_codec_jtty wsjt-codec test_decoder_engine)
if (WSJT_BUILD_UTILS)
  target_compile_definitions (test_wsjt_codec_jtty PRIVATE RJTTY_EXECUTABLE="$<TARGET_FILE:rjtty>")
  add_dependencies (test_wsjt_codec_jtty rjtty)
endif ()
wsjt_add_qt_test (test_wsjt_codec_jtty test_wsjt_codec_jtty)
set_tests_properties (test_wsjt_codec_jtty PROPERTIES
  LABELS "streaming;jtty;runtime"
  TIMEOUT 600
  FIXTURES_REQUIRED ft8_engine_wav)
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_wsjt_codec_jtty PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()
# It decodes the in-tree sample, which source archives omit.
if (NOT EXISTS "${CMAKE_SOURCE_DIR}/samples/JTTY/261105_101915_567.wav")
  set_tests_properties (test_wsjt_codec_jtty PROPERTIES DISABLED TRUE)
endif ()

# The codec's JTTY encode end to end through QProcess, against the GUI's
# transmit encoding. Its rows run in one process, in order, sharing the data
# directory whose FFTW wisdom the first row saves.
add_executable (test_wsjt_codec_encode test_wsjt_codec_encode.cpp)
target_include_directories (test_wsjt_codec_encode PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_wsjt_codec_encode PRIVATE ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_wsjt_codec_encode)
target_compile_definitions (test_wsjt_codec_encode PRIVATE
  WSJT_CODEC_EXECUTABLE="$<TARGET_FILE:wsjt-codec>"
  FT8_ENGINE_WAV="${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/ft8-engine.wav")
add_dependencies (test_wsjt_codec_encode wsjt-codec test_decoder_engine)
wsjt_add_qt_test (test_wsjt_codec_encode test_wsjt_codec_encode)
set_tests_properties (test_wsjt_codec_encode PROPERTIES
  LABELS "streaming;jtty;runtime"
  TIMEOUT 300
  FIXTURES_REQUIRED ft8_engine_wav)
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_wsjt_codec_encode PROPERTIES
    ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()
