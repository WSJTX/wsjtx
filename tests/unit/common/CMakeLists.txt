add_executable (test_window_geometry test_window_geometry.cpp)
target_link_libraries (test_window_geometry wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_window_geometry test_window_geometry)
set_tests_properties (test_window_geometry PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

wsjt_qt_wrap_ui (test_astro_UIS ${CMAKE_SOURCE_DIR}/widgets/astro.ui)
wsjt_qt_wrap_ui (test_tool_windows_UIS
  ${CMAKE_SOURCE_DIR}/widgets/colorhighlighting.ui
  ${CMAKE_SOURCE_DIR}/widgets/messageaveraging.ui
  ${CMAKE_SOURCE_DIR}/widgets/qsymonitor.ui)
add_executable (test_tool_windows
  test_tool_windows.cpp
  ${CMAKE_SOURCE_DIR}/widgets/colorhighlighting.cpp
  ${CMAKE_SOURCE_DIR}/widgets/messageaveraging.cpp
  ${CMAKE_SOURCE_DIR}/widgets/qsymonitor.cpp
  ${CMAKE_SOURCE_DIR}/widgets/QSYMessageParser.cpp
  ${test_tool_windows_UIS})
target_include_directories (test_tool_windows PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_tool_windows wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tool_windows test_tool_windows)
set_tests_properties (test_tool_windows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_executable (test_astro
  test_astro.cpp
  ${CMAKE_SOURCE_DIR}/widgets/AstroController.cpp
  ${CMAKE_SOURCE_DIR}/widgets/astro.cpp
  ${test_astro_UIS}
)
target_include_directories (test_astro PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_astro wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_astro test_astro)
set_tests_properties (test_astro PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
if (WSJT_ENABLE_TSAN)
  set_property (TEST test_astro APPEND PROPERTY ENVIRONMENT
    "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
endif ()

add_executable (test_radio_callsign test_radio_callsign.cpp)
target_link_libraries (test_radio_callsign wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_radio_callsign test_radio_callsign)

add_executable (test_tx_output_fault_policy test_tx_output_fault_policy.cpp)
target_link_libraries (test_tx_output_fault_policy ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tx_output_fault_policy test_tx_output_fault_policy)

add_executable (test_settings_backup
  test_settings_backup.cpp
  ${CMAKE_SOURCE_DIR}/SettingsBackup.cpp)
target_include_directories (test_settings_backup PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_settings_backup ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_settings_backup test_settings_backup)

add_executable (test_station_identity_and_logging
  test_station_identity_and_logging.cpp
  ${CMAKE_SOURCE_DIR}/StationIdentity.cpp
  ${CMAKE_SOURCE_DIR}/LoggingPreferences.cpp
  ${CMAKE_SOURCE_DIR}/models/IARURegions.cpp)
target_include_directories (test_station_identity_and_logging PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_station_identity_and_logging PRIVATE
  ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_station_identity_and_logging test_station_identity_and_logging)

add_executable (test_frequency_list test_frequency_list.cpp)
target_link_libraries (test_frequency_list wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_frequency_list test_frequency_list)

add_executable (test_settings_interchange test_settings_interchange.cpp)
target_link_libraries (test_settings_interchange wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Widgets)
add_test (NAME test_settings_interchange COMMAND test_settings_interchange)
set_tests_properties (test_settings_interchange PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

wsjt_qt_add_resources (test_qt_helpers_RCC ${CMAKE_SOURCE_DIR}/contrib/QDarkStyleSheet/qdarkstyle/style.qrc)
add_executable (test_qt_helpers
  ${test_qt_helpers_RCC}
  test_qt_helpers.cpp
  ${CMAKE_SOURCE_DIR}/qt_helpers.cpp
  ${CMAKE_SOURCE_DIR}/widgets/Theme.cpp
)
wsjt_link_system_appearance (test_qt_helpers)
target_include_directories (test_qt_helpers PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_qt_helpers PRIVATE ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
if (WIN32)
  target_link_libraries (test_qt_helpers PRIVATE dwmapi)
elseif (APPLE)
  target_link_libraries (test_qt_helpers PRIVATE wsjt_macos_appearance)
endif ()
wsjt_add_qt_test (test_qt_helpers test_qt_helpers)

add_executable (test_configuration_radio
  test_configuration_radio.cpp
  ${CMAKE_SOURCE_DIR}/OperatingFrequency.cpp)
add_dependencies (test_configuration_radio wsjt_qt_autogen)
target_include_directories (test_configuration_radio PRIVATE
  ${CMAKE_BINARY_DIR}
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include
  ${CMAKE_BINARY_DIR}/wsjt_qt_autogen/include_$<CONFIG>)
target_link_libraries (test_configuration_radio wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test tci_simulator)
if (WSJTX_QT_MAJOR STREQUAL "6")
  find_package (Qt6 COMPONENTS MultimediaPrivate QUIET)
  if (TARGET Qt6::MultimediaPrivate)
    target_link_libraries (test_configuration_radio Qt6::MultimediaPrivate)
    target_compile_definitions (test_configuration_radio PRIVATE WSJTX_HAVE_QT6_MULTIMEDIA_PRIVATE=1)
  endif ()
endif ()
wsjt_add_qt_test (test_configuration_radio test_configuration_radio)
set_tests_properties (test_configuration_radio PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  LABELS "frequency-control;threading"
  TIMEOUT 300)
if (WSJT_ENABLE_TSAN)
  set_property (TEST test_configuration_radio APPEND PROPERTY ENVIRONMENT
    "TSAN_OPTIONS=halt_on_error=1:exitcode=66")
endif ()

wsjt_add_qt_test (test_configuration_history_sources_fusion
  test_configuration_radio historySourceDialogKeepsControlsReachable)
set_tests_properties (test_configuration_history_sources_fusion PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_STYLE_OVERRIDE=Fusion"
  TIMEOUT 60)
wsjt_add_qt_test (test_configuration_history_sources_scaled
  test_configuration_radio historySourceDialogKeepsControlsReachable)
set_tests_properties (test_configuration_history_sources_scaled PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_ENABLE_HIGHDPI_SCALING=1;QT_SCALE_FACTOR=1.5"
  TIMEOUT 60)

add_executable (test_direct_hamlib_recovery test_direct_hamlib_recovery.cpp)
target_link_libraries (test_direct_hamlib_recovery ${WSJT_QT_PACKAGE}::Core ${WSJT_QT_PACKAGE}::Test)
add_test (NAME test_direct_hamlib_recovery COMMAND test_direct_hamlib_recovery)
wsjt_enable_qt_automoc (test_direct_hamlib_recovery)

add_executable (test_callsign_validator
  test_callsign_validator.cpp
  ${CMAKE_SOURCE_DIR}/validators/CallsignValidator.cpp
)
target_link_libraries (test_callsign_validator ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_callsign_validator test_callsign_validator)

add_executable (test_call3 test_call3.cpp)
target_link_libraries (test_call3 wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_call3 test_call3)

add_executable (test_livecq_callsign
  test_livecq_callsign.cpp
)
target_link_libraries (test_livecq_callsign wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_livecq_callsign test_livecq_callsign)

add_executable (test_decoded_message_fields test_decoded_message_fields.cpp)
target_link_libraries (test_decoded_message_fields wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decoded_message_fields test_decoded_message_fields)

add_executable (test_decoded_time
  test_decoded_time.cpp
  ${CMAKE_SOURCE_DIR}/Network/DecodedTime.cpp
)
target_link_libraries (test_decoded_time ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decoded_time test_decoded_time)

add_executable (test_displaytext
  test_displaytext.cpp
  ${CMAKE_SOURCE_DIR}/widgets/DecodePane.cpp
  ${CMAKE_SOURCE_DIR}/widgets/displaytext.cpp
)
target_link_libraries (test_displaytext wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_displaytext test_displaytext)

add_executable (test_central_layout
  test_central_layout.cpp
  ${CMAKE_SOURCE_DIR}/widgets/CentralLayout.cpp
  ${CMAKE_SOURCE_DIR}/widgets/DecodePane.cpp
  ${CMAKE_SOURCE_DIR}/widgets/displaytext.cpp
)
target_link_libraries (test_central_layout wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_central_layout test_central_layout)
set_tests_properties (test_central_layout PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_multi_settings_permissions test_multi_settings_permissions.cpp)
target_link_libraries (test_multi_settings_permissions wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test)
add_test (NAME test_multi_settings_permissions COMMAND test_multi_settings_permissions)
wsjt_enable_qt_automoc (test_multi_settings_permissions)

add_executable (test_fox_operator_actions
  test_fox_operator_actions.cpp
)
target_link_libraries (test_fox_operator_actions ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_fox_operator_actions test_fox_operator_actions)

add_executable (test_wf_palette
  test_wf_palette.cpp
)
target_link_libraries (test_wf_palette wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_wf_palette test_wf_palette)

add_executable (test_decode_highlighting_model
  test_decode_highlighting_model.cpp
)
target_link_libraries (test_decode_highlighting_model wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decode_highlighting_model test_decode_highlighting_model)

add_executable (test_waterfall_scale
  test_waterfall_scale.cpp
)
target_link_libraries (test_waterfall_scale ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_waterfall_scale test_waterfall_scale)

add_executable (test_plotter_timestamps
  test_plotter_timestamps.cpp
  ${CMAKE_SOURCE_DIR}/widgets/plotter.cpp)
target_link_libraries (test_plotter_timestamps PRIVATE wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_link_common_fortran (test_plotter_timestamps)
wsjt_add_qt_test (test_plotter_timestamps test_plotter_timestamps)
if (WIN32)
  # The Windows offscreen plugin does not load system fonts.
  set_tests_properties (test_plotter_timestamps PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
else ()
  set_tests_properties (test_plotter_timestamps PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif ()

add_executable (test_http_user_agent
  test_http_user_agent.cpp
  )
target_link_libraries (test_http_user_agent wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_http_user_agent test_http_user_agent)

add_executable (test_hamlib_library_files test_hamlib_library_files.cpp)
target_link_libraries (test_hamlib_library_files wsjt_qt ${WSJT_QT_PACKAGE}::Test)
add_test (NAME test_hamlib_library_files COMMAND test_hamlib_library_files)
wsjt_enable_qt_automoc (test_hamlib_library_files)

add_executable (test_fox_guard_bands
  test_fox_guard_bands.cpp
  ${CMAKE_SOURCE_DIR}/FoxGuardBands.cpp
)
target_link_libraries (test_fox_guard_bands ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_fox_guard_bands test_fox_guard_bands)

add_executable (test_highlighting_rules
  test_highlighting_rules.cpp
  ${CMAKE_SOURCE_DIR}/DecodeRules.cpp
)
target_link_libraries (test_highlighting_rules ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_highlighting_rules test_highlighting_rules)

add_executable (test_decode_context_builder test_decode_context_builder.cpp)
target_link_libraries (test_decode_context_builder wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decode_context_builder test_decode_context_builder)

add_executable (test_decode_observations test_decode_observations.cpp)
target_link_libraries (test_decode_observations ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_decode_observations test_decode_observations)

add_executable (test_decode_rule_actions
  test_decode_rule_actions.cpp
  ${CMAKE_SOURCE_DIR}/DecodeRuleActions.cpp
  ${CMAKE_SOURCE_DIR}/DecodeRules.cpp
)
target_link_libraries (test_decode_rule_actions ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_decode_rule_actions test_decode_rule_actions)

add_executable (test_decode_rule_settings test_decode_rule_settings.cpp)
target_link_libraries (test_decode_rule_settings wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decode_rule_settings test_decode_rule_settings)

add_executable (test_highlight_policies
  test_highlight_policies.cpp
  ${CMAKE_SOURCE_DIR}/HighlightPolicies.cpp
  ${CMAKE_SOURCE_DIR}/DecodeRules.cpp
)
target_link_libraries (test_highlight_policies ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Gui)
wsjt_add_qt_test (test_highlight_policies test_highlight_policies)

add_executable (test_tx_start_policy
  test_tx_start_policy.cpp
)
target_link_libraries (test_tx_start_policy ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_tx_start_policy test_tx_start_policy)

add_executable (test_beacon_tx_controller
  test_beacon_tx_controller.cpp
  ${CMAKE_SOURCE_DIR}/BeaconTxController.cpp
)
target_link_libraries (test_beacon_tx_controller ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_beacon_tx_controller test_beacon_tx_controller)

add_executable (test_footswitch_input
  test_footswitch_input.cpp
  ${CMAKE_SOURCE_DIR}/FootswitchInput.cpp
)
target_link_libraries (test_footswitch_input ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::SerialPort)
wsjt_add_qt_test (test_footswitch_input test_footswitch_input)

add_executable (test_round_robin_selection
  test_round_robin_selection.cpp
  ${CMAKE_SOURCE_DIR}/widgets/RoundRobinSelection.cpp
  ${CMAKE_SOURCE_DIR}/BeaconTxController.cpp
)
target_link_libraries (test_round_robin_selection ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_round_robin_selection test_round_robin_selection)
set_tests_properties (test_round_robin_selection PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_log_window_deletion test_log_window_deletion.cpp)
target_link_libraries (test_log_window_deletion wsjt_qt wsjt_cxx wsjt_fort_common
  wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Sql)
wsjt_add_qt_test (test_log_window_deletion test_log_window_deletion)
set_tests_properties (test_log_window_deletion PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)

add_executable (test_rig_frequency_change_policy
  test_rig_frequency_change_policy.cpp
)
target_link_libraries (test_rig_frequency_change_policy ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_rig_frequency_change_policy test_rig_frequency_change_policy)

add_executable (test_wait_feature_policy
  test_wait_feature_policy.cpp
)
target_link_libraries (test_wait_feature_policy ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_wait_feature_policy test_wait_feature_policy)

add_executable (test_superfox_tx_planner
  test_superfox_tx_planner.cpp
  ${CMAKE_SOURCE_DIR}/SuperFoxTxPlanner.cpp
)
target_link_libraries (test_superfox_tx_planner ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_superfox_tx_planner test_superfox_tx_planner)

add_executable (test_auto_respond_selection_latch
  test_auto_respond_selection_latch.cpp
  ${CMAKE_SOURCE_DIR}/AutoRespondSelectionLatch.cpp
)
target_link_libraries (test_auto_respond_selection_latch ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_auto_respond_selection_latch test_auto_respond_selection_latch)

add_executable (test_auto_respond_scoring
  test_auto_respond_scoring.cpp
)
target_link_libraries (test_auto_respond_scoring ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_auto_respond_scoring test_auto_respond_scoring)

add_executable (test_auto_respond_period
  test_auto_respond_period.cpp
  ${CMAKE_SOURCE_DIR}/AutoRespondPeriod.cpp
)
target_link_libraries (test_auto_respond_period wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_auto_respond_period test_auto_respond_period)

add_executable (test_emulate_split_transceiver
  test_emulate_split_transceiver.cpp
  ${CMAKE_SOURCE_DIR}/OperatingFrequency.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/TransceiverBase.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/EmulateSplitTransceiver.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/Transceiver.cpp
  ${CMAKE_SOURCE_DIR}/qt_helpers.cpp
)
target_include_directories (test_emulate_split_transceiver PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_emulate_split_transceiver Boost::log ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_emulate_split_transceiver test_emulate_split_transceiver)

add_executable (test_tx_inhibit_transceiver
  test_tx_inhibit_transceiver.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/TxInhibitTransceiver.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/TransceiverBase.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/Transceiver.cpp
  ${CMAKE_SOURCE_DIR}/qt_helpers.cpp
)
target_include_directories (test_tx_inhibit_transceiver PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_tx_inhibit_transceiver Boost::log ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_tx_inhibit_transceiver test_tx_inhibit_transceiver)

add_executable (test_transceiver_frequency
  test_transceiver_frequency.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/TransceiverBase.cpp
  ${CMAKE_SOURCE_DIR}/Transceiver/Transceiver.cpp
  ${CMAKE_SOURCE_DIR}/qt_helpers.cpp
)
target_include_directories (test_transceiver_frequency PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_transceiver_frequency Boost::log ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_transceiver_frequency test_transceiver_frequency)

add_executable (test_radio_mode_policy test_radio_mode_policy.cpp)
target_link_libraries (test_radio_mode_policy wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_radio_mode_policy test_radio_mode_policy)

add_executable (test_hamlib_mode
  test_hamlib_mode.cpp
)
target_include_directories (test_hamlib_mode PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_hamlib_mode wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_hamlib_mode test_hamlib_mode)

add_executable (test_rigctld_service_list
  test_rigctld_service_list.cpp
)
target_include_directories (test_rigctld_service_list PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_rigctld_service_list wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_rigctld_service_list test_rigctld_service_list)

if (HAVE_SERVICE_DISCOVERY_DNS_SD)
  add_executable (test_service_browser_dnssd
    test_service_browser_dnssd.cpp
  )
  target_include_directories (test_service_browser_dnssd PRIVATE ${CMAKE_BINARY_DIR})
  target_link_libraries (test_service_browser_dnssd wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test)
  wsjt_add_qt_test (test_service_browser_dnssd test_service_browser_dnssd)
endif ()

# The two tests below have the label of the tests that use the network: they
# announce services of a test type on the local network when the system has a
# discovery service to ask. The macOS test above announces to this machine
# only and has no label.
if (HAVE_SERVICE_DISCOVERY_WINDNS)
  add_executable (test_service_browser_windows
    test_service_browser_windows.cpp
  )
  target_include_directories (test_service_browser_windows PRIVATE ${CMAKE_BINARY_DIR})
  target_link_libraries (test_service_browser_windows wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test)
  wsjt_add_qt_test (test_service_browser_windows test_service_browser_windows)
  set_tests_properties (test_service_browser_windows PROPERTIES LABELS "network")
endif ()

if (HAVE_SERVICE_DISCOVERY_AVAHI)
  add_executable (test_service_browser_avahi
    test_service_browser_avahi.cpp
  )
  target_include_directories (test_service_browser_avahi PRIVATE ${CMAKE_BINARY_DIR})
  target_link_libraries (test_service_browser_avahi wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test)
  wsjt_add_qt_test (test_service_browser_avahi test_service_browser_avahi)
  set_tests_properties (test_service_browser_avahi PROPERTIES LABELS "network")
endif ()

add_executable (test_hamlib_transceiver
  test_hamlib_transceiver.cpp
)
target_include_directories (test_hamlib_transceiver PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_hamlib_transceiver wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_hamlib_transceiver test_hamlib_transceiver)

add_executable (test_hamlib_vfo_role_state
  test_hamlib_vfo_role_state.cpp
)
target_link_libraries (test_hamlib_vfo_role_state Hamlib::Hamlib ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_hamlib_vfo_role_state test_hamlib_vfo_role_state)

add_executable (test_dxlab_commander_transceiver
  test_dxlab_commander_transceiver.cpp
)
target_link_libraries (test_dxlab_commander_transceiver wsjt_qt ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_dxlab_commander_transceiver test_dxlab_commander_transceiver)
set_tests_properties (test_dxlab_commander_transceiver PROPERTIES TIMEOUT 120)

add_executable (test_active_station_list
  test_active_station_list.cpp
  ${CMAKE_SOURCE_DIR}/ActiveStationList.cpp
)
target_link_libraries (test_active_station_list ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_active_station_list test_active_station_list)

add_executable (test_frequency_editors test_frequency_editors.cpp)
target_link_libraries (test_frequency_editors wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Sql)
wsjt_add_qt_test (test_frequency_editors test_frequency_editors)

add_executable (test_frequency_suggestions test_frequency_suggestions.cpp)
target_link_libraries (test_frequency_suggestions wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_frequency_suggestions test_frequency_suggestions)
set_tests_properties (test_frequency_suggestions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_decoded_message_reaction
  test_decoded_message_reaction.cpp
  ${CMAKE_SOURCE_DIR}/AutoRespondPeriod.cpp
)
target_link_libraries (test_decoded_message_reaction wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decoded_message_reaction test_decoded_message_reaction)

add_executable (test_best_sp_controller test_best_sp_controller.cpp)
target_link_libraries (test_best_sp_controller wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_best_sp_controller test_best_sp_controller)

add_executable (test_decode_output_plan
  test_decode_output_plan.cpp
)
target_link_libraries (test_decode_output_plan wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_decode_output_plan test_decode_output_plan)

add_executable (test_auto_sequence_reaction
  test_auto_sequence_reaction.cpp
)
target_link_libraries (test_auto_sequence_reaction wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_auto_sequence_reaction test_auto_sequence_reaction)

add_executable (test_rr73_policy
  test_rr73_policy.cpp
  ${CMAKE_SOURCE_DIR}/Rr73Policy.cpp
)
target_link_libraries (test_rr73_policy ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_rr73_policy test_rr73_policy)

add_executable (test_qso_repeat_budget
  test_qso_repeat_budget.cpp
)
target_link_libraries (test_qso_repeat_budget ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_qso_repeat_budget test_qso_repeat_budget)

add_executable (test_qso_reaction
  test_qso_reaction.cpp
)
target_link_libraries (test_qso_reaction wsjt_qt wsjt_fort_common ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_qso_reaction test_qso_reaction)

add_executable (test_hound_transmission_policy
  test_hound_transmission_policy.cpp
  ${CMAKE_SOURCE_DIR}/HoundTransmissionPolicy.cpp
)
target_link_libraries (test_hound_transmission_policy ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_hound_transmission_policy test_hound_transmission_policy)

add_executable (test_qsy_message_parser
  test_qsy_message_parser.cpp
  ${CMAKE_SOURCE_DIR}/widgets/QSYMessageParser.cpp
)
target_link_libraries (test_qsy_message_parser ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_qsy_message_parser test_qsy_message_parser)

wsjt_qt_wrap_ui (test_qsy_message_creator_UIS ${CMAKE_SOURCE_DIR}/widgets/QSYMessageCreator.ui)
add_executable (test_qsy_message_creator
  test_qsy_message_creator.cpp
  ${CMAKE_SOURCE_DIR}/widgets/QSYMessageCreator.cpp
  ${CMAKE_SOURCE_DIR}/widgets/QSYMessageParser.cpp
  ${test_qsy_message_creator_UIS}
)
target_include_directories (test_qsy_message_creator PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_qsy_message_creator PRIVATE wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_qsy_message_creator test_qsy_message_creator)
set_tests_properties (test_qsy_message_creator PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_executable (test_spec_op_label
  test_spec_op_label.cpp
  ${CMAKE_SOURCE_DIR}/widgets/SpecOpLabel.cpp
)
target_link_libraries (test_spec_op_label ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_spec_op_label test_spec_op_label)

wsjt_qt_wrap_ui (test_active_stations_UIS ${CMAKE_SOURCE_DIR}/widgets/activeStations.ui)
add_executable (test_active_stations
  test_active_stations.cpp
  ${CMAKE_SOURCE_DIR}/widgets/activeStations.cpp
  ${CMAKE_SOURCE_DIR}/widgets/CallRosterSpotDialog.cpp
  ${CMAKE_SOURCE_DIR}/widgets/CallRosterWidget.cpp
  ${CMAKE_SOURCE_DIR}/models/CallRosterModel.cpp
  ${CMAKE_SOURCE_DIR}/models/CallRosterProxyModel.cpp
  ${CMAKE_SOURCE_DIR}/Network/HeardByMqtt.cpp
  ${test_active_stations_UIS}
)
target_include_directories (test_active_stations PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_active_stations wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_active_stations test_active_stations)
set_tests_properties (test_active_stations PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

wsjt_qt_wrap_ui (test_call_roster_UIS ${CMAKE_SOURCE_DIR}/widgets/activeStations.ui)
add_executable (test_call_roster
  test_call_roster.cpp
  ${CMAKE_SOURCE_DIR}/widgets/activeStations.cpp
  ${CMAKE_SOURCE_DIR}/widgets/CallRosterSpotDialog.cpp
  ${CMAKE_SOURCE_DIR}/widgets/CallRosterWidget.cpp
  ${CMAKE_SOURCE_DIR}/models/CallRosterModel.cpp
  ${CMAKE_SOURCE_DIR}/models/CallRosterProxyModel.cpp
  ${CMAKE_SOURCE_DIR}/Network/HeardByMqtt.cpp
  ${test_call_roster_UIS}
)
target_include_directories (test_call_roster PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_SOURCE_DIR}/tests/unit/network)
target_link_libraries (test_call_roster wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_call_roster test_call_roster)
set_tests_properties (test_call_roster PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

wsjt_qt_wrap_ui (test_message_windows_UIS
  ${CMAKE_SOURCE_DIR}/widgets/messageaveraging.ui
  ${CMAKE_SOURCE_DIR}/widgets/qsymonitor.ui)
add_executable (test_message_windows
  test_message_windows.cpp
  ${CMAKE_SOURCE_DIR}/widgets/messageaveraging.cpp
  ${CMAKE_SOURCE_DIR}/widgets/qsymonitor.cpp
  ${CMAKE_SOURCE_DIR}/widgets/QSYMessageParser.cpp
  ${test_message_windows_UIS})
target_include_directories (test_message_windows PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_message_windows wsjt_qt wsjt_cxx wsjt_fort_common
  wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_message_windows test_message_windows)
set_tests_properties (test_message_windows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

if (WSJT_ENABLE_TSAN)
  # These tests exercise Qt GUI classes but do not test the window-system
  # integration. Offscreen QPA avoids Arch xcb/DBus startup reports while
  # preserving the tests' widget and event-loop behavior.
  set_tests_properties (
    test_qt_helpers
    test_displaytext
    test_wf_palette
    test_frequency_editors
    test_decoded_message_reaction
    test_decode_output_plan
    test_auto_sequence_reaction
    test_qso_reaction
    PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif ()
wsjt_qt_wrap_ui (test_configuration_dialog_layout_UIS
  ${CMAKE_SOURCE_DIR}/Configuration.ui
)
add_executable (test_configuration_dialog_layout
  test_configuration_dialog_layout.cpp
  ${test_configuration_dialog_layout_UIS}
)
target_include_directories (test_configuration_dialog_layout PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_configuration_dialog_layout wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_configuration_dialog_layout test_configuration_dialog_layout)
wsjt_add_qt_test (test_configuration_dialog_layout_fusion test_configuration_dialog_layout)
set_tests_properties (test_configuration_dialog_layout_fusion PROPERTIES
  ENVIRONMENT "QT_STYLE_OVERRIDE=Fusion"
)
wsjt_add_qt_test (test_configuration_dialog_layout_scaled test_configuration_dialog_layout)
set_tests_properties (test_configuration_dialog_layout_scaled PROPERTIES
  ENVIRONMENT "QT_ENABLE_HIGHDPI_SCALING=1;QT_SCALE_FACTOR=1.5"
)

add_executable (test_operating_frequency
  test_operating_frequency.cpp
  ${CMAKE_SOURCE_DIR}/OperatingFrequency.cpp
)
target_include_directories (test_operating_frequency PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_operating_frequency ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_operating_frequency test_operating_frequency)

add_executable (test_operating_band
  test_operating_band.cpp
  ${CMAKE_SOURCE_DIR}/OperatingBand.cpp
)
target_include_directories (test_operating_band PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_operating_band ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_operating_band test_operating_band)

add_executable (test_mode_entry
  test_mode_entry.cpp
  ${CMAKE_SOURCE_DIR}/ModeEntry.cpp
)
target_include_directories (test_mode_entry PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_mode_entry ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_mode_entry test_mode_entry)

add_executable (test_mode_spectrum_profile
  test_mode_spectrum_profile.cpp
  ${CMAKE_SOURCE_DIR}/ModeSpectrumProfile.cpp
)
target_include_directories (test_mode_spectrum_profile PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_mode_spectrum_profile ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_mode_spectrum_profile test_mode_spectrum_profile)

add_executable (test_frequency_adapter test_frequency_adapter.cpp)
target_link_libraries (test_frequency_adapter ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_frequency_adapter test_frequency_adapter)

add_executable (test_udp_window_notification test_udp_window_notification.cpp)
target_link_libraries (test_udp_window_notification ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_udp_window_notification test_udp_window_notification)

add_executable (test_mainwindow_compact_controls
  test_mainwindow_compact_controls.cpp
  ${CMAKE_SOURCE_DIR}/widgets/TxDriveSlider.cpp
)
target_include_directories (test_mainwindow_compact_controls PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_mainwindow_compact_controls wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_mainwindow_compact_controls test_mainwindow_compact_controls)
wsjt_add_qt_test (test_mainwindow_compact_controls_scaled test_mainwindow_compact_controls)
set_tests_properties (test_mainwindow_compact_controls_scaled PROPERTIES
  ENVIRONMENT "QT_ENABLE_HIGHDPI_SCALING=1;QT_SCALE_FACTOR=1.5"
)

wsjt_qt_add_translation (test_l10n_QM_FILES
  l10n/wsjtx_hu.ts
  l10n/wsjtx_de.ts
  l10n/wsjtx_de_AT.ts
  l10n/wsjtx_en_GB.ts
  l10n/qt_hu.ts
  l10n/qt_de.ts
  l10n/local_de.ts
)
set (test_l10n_RESOURCES "<RCC><qresource prefix=\"/Translations\">")
foreach (catalog ${test_l10n_QM_FILES})
  get_filename_component (catalog_name ${catalog} NAME)
  string (APPEND test_l10n_RESOURCES "<file alias=\"${catalog_name}\">${catalog}</file>")
endforeach ()
string (APPEND test_l10n_RESOURCES "</qresource></RCC>")
file (WRITE ${CMAKE_CURRENT_BINARY_DIR}/test_l10n.qrc "${test_l10n_RESOURCES}")
wsjt_qt_add_resources (test_l10n_RCC ${CMAKE_CURRENT_BINARY_DIR}/test_l10n.qrc)
add_executable (test_l10n_loader
  test_l10n_loader.cpp
  ${CMAKE_SOURCE_DIR}/L10nLoader.cpp
  ${test_l10n_QM_FILES}
  ${test_l10n_RCC}
)
target_link_libraries (test_l10n_loader wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_l10n_loader test_l10n_loader)
set_tests_properties (test_l10n_loader PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_configuration_preferences test_configuration_preferences.cpp)
target_link_libraries (test_configuration_preferences wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_configuration_preferences test_configuration_preferences)
set_tests_properties (test_configuration_preferences PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)
if (WSJT_ENABLE_TSAN)
  set_tests_properties (test_configuration_preferences PROPERTIES TIMEOUT 360)
endif ()

foreach (target test_displaytext test_frequency_editors)
  add_dependencies (${target} translations)
  target_compile_definitions (${target} PRIVATE WSJT_JAPANESE_QM="${CMAKE_BINARY_DIR}/wsjtx_ja.qm")
endforeach ()

add_executable (test_configuration_udp_destinations test_configuration_udp_destinations.cpp)
target_link_libraries (test_configuration_udp_destinations wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_configuration_udp_destinations test_configuration_udp_destinations)
set_tests_properties (test_configuration_udp_destinations PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 60)

wsjt_qt_wrap_ui (test_graph_windows_UIS
  ${CMAKE_SOURCE_DIR}/widgets/fastgraph.ui
  ${CMAKE_SOURCE_DIR}/widgets/echograph.ui)
add_executable (test_graph_windows test_graph_windows.cpp
  ${CMAKE_SOURCE_DIR}/widgets/DockWorkspace.cpp
  ${CMAKE_SOURCE_DIR}/widgets/fastgraph.cpp
  ${CMAKE_SOURCE_DIR}/widgets/fastplot.cpp
  ${CMAKE_SOURCE_DIR}/widgets/echograph.cpp
  ${CMAKE_SOURCE_DIR}/widgets/echoplot.cpp
  ${test_graph_windows_UIS})
target_include_directories (test_graph_windows PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_graph_windows ads::${WSJT_QT_ADS_PACKAGE} wsjt_qt wsjt_cxx wsjt_fort_common
  ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_graph_windows test_graph_windows)
set_tests_properties (test_graph_windows PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

set (test_widegraph_palette_RESOURCES "<RCC><qresource prefix=\"/Palettes\">")
foreach (palette Default Digipan)
  string (APPEND test_widegraph_palette_RESOURCES
    "<file alias=\"${palette}.pal\">${CMAKE_SOURCE_DIR}/Palettes/${palette}.pal</file>")
endforeach ()
string (APPEND test_widegraph_palette_RESOURCES "</qresource></RCC>")
file (WRITE ${CMAKE_CURRENT_BINARY_DIR}/test_widegraph_palette.qrc "${test_widegraph_palette_RESOURCES}")
wsjt_qt_add_resources (test_widegraph_palette_RCC ${CMAKE_CURRENT_BINARY_DIR}/test_widegraph_palette.qrc)
wsjt_qt_wrap_ui (test_widegraph_palette_UIS ${CMAKE_SOURCE_DIR}/widgets/widegraph.ui)
add_executable (test_widegraph_palette test_widegraph_palette.cpp
  ${CMAKE_SOURCE_DIR}/widgets/widegraph.cpp
  ${CMAKE_SOURCE_DIR}/widgets/DockWorkspace.cpp
  ${CMAKE_SOURCE_DIR}/widgets/plotter.cpp
  ${CMAKE_SOURCE_DIR}/widgets/JttySpectrum.cpp
  ${test_widegraph_palette_UIS}
  ${test_l10n_QM_FILES} ${test_l10n_RCC} ${test_widegraph_palette_RCC})
target_include_directories (test_widegraph_palette PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries (test_widegraph_palette ads::${WSJT_QT_ADS_PACKAGE} wsjt_qt wsjt_cxx wsjt_fort_common
  Boost::log_setup ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_widegraph_palette test_widegraph_palette)
set_tests_properties (test_widegraph_palette PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
  TIMEOUT 30)

if (WIN32 AND WSJTX_QT_MAJOR STREQUAL "5")
  # Floating-window minimum sizes need the native Windows Qt 5 plugin.
  set_property (TEST test_widegraph_palette PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=windows")
endif ()

if (CMAKE_HOST_WIN32 AND WIN32)
  # The offscreen font chooser and waterfall timestamps need real font metrics.
  set_property (TEST test_configuration_preferences test_widegraph_palette APPEND PROPERTY ENVIRONMENT
    "QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts")
endif ()

# The Windows offscreen plugin does not load system fonts.
if (WIN32)
  set (graph_test_platform windows)
else ()
  set (graph_test_platform offscreen)
endif ()
foreach (percent IN ITEMS 150 200)
  if (percent EQUAL 150)
    set (graph_test_scale 1.5)
  else ()
    set (graph_test_scale 2)
  endif ()
  wsjt_add_qt_test (test_graph_windows_scaled_${percent} test_graph_windows
    echoScaleAtDisplayResolution echoScaleFollowsTheme fastScaleAtDisplayResolution
    fastGraphFirstRunPlotSize fastGraphKeepsIsolatedSignals)
  wsjt_add_qt_test (test_widegraph_palette_scaled_${percent} test_widegraph_palette
    hidpiScaleAndWaterfallTimestamps hoverGoalpostsMatchSignalBandwidth)
  set_tests_properties (test_graph_windows_scaled_${percent} test_widegraph_palette_scaled_${percent} PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${graph_test_platform};QT_ENABLE_HIGHDPI_SCALING=1;QT_SCALE_FACTOR=${graph_test_scale}"
    TIMEOUT 30)
endforeach ()
