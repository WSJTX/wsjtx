add_executable (test_linrad_packet test_linrad_packet.cpp)
target_link_libraries (test_linrad_packet ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_linrad_packet test_linrad_packet)

add_executable (test_file_download test_file_download.cpp)
target_link_libraries (test_file_download wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
add_test (NAME test_file_download COMMAND test_file_download)
wsjt_enable_qt_automoc (test_file_download)

add_executable (test_update_checker
  test_update_checker.cpp
  ${CMAKE_SOURCE_DIR}/Network/UpdateChecker.cpp
)
target_include_directories (test_update_checker PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_BINARY_DIR})
target_link_libraries (test_update_checker ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_update_checker test_update_checker)
set_tests_properties (test_update_checker PROPERTIES TIMEOUT 30)

add_executable (test_lotw_users test_lotw_users.cpp)
target_link_libraries (test_lotw_users wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_lotw_users test_lotw_users)

add_executable (test_fox_verifier_url test_fox_verifier_url.cpp)
target_link_libraries (test_fox_verifier_url wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_fox_verifier_url test_fox_verifier_url)

add_executable (test_tci_server_list test_tci_server_list.cpp)
target_link_libraries (test_tci_server_list wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_tci_server_list test_tci_server_list)

add_executable (test_pskreporter_ipfix
  test_pskreporter_ipfix.cpp
  ${CMAKE_SOURCE_DIR}/Network/PSKReporterIPFIX.cpp
  )
target_link_libraries (test_pskreporter_ipfix ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_pskreporter_ipfix test_pskreporter_ipfix)

add_executable (test_pskreporter_transport
  test_pskreporter_transport.cpp
  ${CMAKE_SOURCE_DIR}/Network/PSKReporter.cpp
  ${CMAKE_SOURCE_DIR}/Network/PSKReporterIPFIX.cpp
  )
target_link_libraries (test_pskreporter_transport wsjt_cxx ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_pskreporter_transport test_pskreporter_transport)

add_executable (test_heard_by
  test_heard_by.cpp
  ${CMAKE_SOURCE_DIR}/models/HeardByModel.cpp
  )
target_include_directories (test_heard_by PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_heard_by ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_heard_by test_heard_by)
set_tests_properties (test_heard_by PROPERTIES TIMEOUT 30)

add_executable (test_heard_by_mqtt
  test_heard_by_mqtt.cpp
  ${CMAKE_SOURCE_DIR}/Network/HeardByMqtt.cpp
  )
target_include_directories (test_heard_by_mqtt PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_heard_by_mqtt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_heard_by_mqtt test_heard_by_mqtt)
set_tests_properties (test_heard_by_mqtt PROPERTIES TIMEOUT 60)

add_executable (test_livecq_spots
  test_livecq_spots.cpp
  ${CMAKE_SOURCE_DIR}/Network/LiveCQSpots.cpp
  )
target_include_directories (test_livecq_spots PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_livecq_spots ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_livecq_spots test_livecq_spots)
set_tests_properties (test_livecq_spots PROPERTIES TIMEOUT 30)

add_executable (test_heard_by_window
  test_heard_by_window.cpp
  ${CMAKE_SOURCE_DIR}/widgets/HeardByWindow.cpp
  ${CMAKE_SOURCE_DIR}/widgets/WindowGeometryGuard.cpp
  ${CMAKE_SOURCE_DIR}/Network/HeardByMqtt.cpp
  ${CMAKE_SOURCE_DIR}/Network/LiveCQSpots.cpp
  ${CMAKE_SOURCE_DIR}/models/HeardByModel.cpp
  ${CMAKE_SOURCE_DIR}/qt_helpers.cpp
  )
target_include_directories (test_heard_by_window PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/widgets ${CMAKE_BINARY_DIR})
target_link_libraries (test_heard_by_window ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_heard_by_window test_heard_by_window)
set_tests_properties (test_heard_by_window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)

add_executable (test_livecqview_window
  test_livecqview_window.cpp
  ${CMAKE_SOURCE_DIR}/widgets/LiveCQViewWindow.cpp
  ${CMAKE_SOURCE_DIR}/Network/LiveCQSpots.cpp
  ${CMAKE_SOURCE_DIR}/models/HeardByModel.cpp
  )
target_include_directories (test_livecqview_window PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/widgets ${CMAKE_BINARY_DIR})
target_link_libraries (test_livecqview_window wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
add_test (NAME test_livecqview_window COMMAND test_livecqview_window)
wsjt_enable_qt_automoc (test_livecqview_window)
set_tests_properties (test_livecqview_window PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60)

add_executable (test_map65_pskreporter_settings
  test_map65_pskreporter_settings.cpp
  ${CMAKE_SOURCE_DIR}/map65/pskreporter_settings.cpp
  )
target_link_libraries (test_map65_pskreporter_settings ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_map65_pskreporter_settings test_map65_pskreporter_settings)

add_executable (test_map65_pskreporter_decode
  test_map65_pskreporter_decode.cpp
  ${CMAKE_SOURCE_DIR}/map65/pskreporter_decode.cpp
  ${CMAKE_SOURCE_DIR}/Network/DecodedTime.cpp
  ${CMAKE_SOURCE_DIR}/validators/LiveCQCallsign.cpp
)
target_link_libraries (test_map65_pskreporter_decode ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_map65_pskreporter_decode test_map65_pskreporter_decode)

add_executable (test_map65_livecq_decode
  test_map65_livecq_decode.cpp
  ${CMAKE_SOURCE_DIR}/map65/livecq_decode.cpp
  ${CMAKE_SOURCE_DIR}/Network/DecodedTime.cpp
  ${CMAKE_SOURCE_DIR}/validators/LiveCQCallsign.cpp
)
target_link_libraries (test_map65_livecq_decode ${WSJT_QT_PACKAGE}::Test)
wsjt_add_qt_test (test_map65_livecq_decode test_map65_livecq_decode)

add_executable (test_wsprnet_upload
  test_wsprnet_upload.cpp
  ${CMAKE_SOURCE_DIR}/Network/wsprnet.cpp
  )
target_link_libraries (test_wsprnet_upload ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_wsprnet_upload test_wsprnet_upload)

add_executable (test_livecq_upload
  test_livecq_upload.cpp
  ${CMAKE_SOURCE_DIR}/Network/LiveCQUpload.cpp
  )
target_link_libraries (test_livecq_upload ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_livecq_upload test_livecq_upload)

add_executable (test_eqsl_upload test_eqsl_upload.cpp)
target_link_libraries (test_eqsl_upload wsjt_qt ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_eqsl_upload test_eqsl_upload)

add_executable (test_message_client_adif test_message_client_adif.cpp)
target_link_libraries (test_message_client_adif wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_message_client_adif test_message_client_adif)

add_executable (test_message_client_replay test_message_client_replay.cpp)
target_link_libraries (test_message_client_replay wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_message_client_replay test_message_client_replay)

add_executable (test_message_client_inhibit_status test_message_client_inhibit_status.cpp)
target_link_libraries (test_message_client_inhibit_status wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_message_client_inhibit_status test_message_client_inhibit_status)

add_executable (test_message_client_parsing test_message_client_parsing.cpp)
target_link_libraries (test_message_client_parsing wsjt_qt wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_message_client_parsing test_message_client_parsing)

add_executable (test_message_server
  test_message_server.cpp
  )
target_link_libraries (test_message_server wsjtx_udp-static ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_message_server test_message_server)

add_executable (test_message_jtty_text test_message_jtty_text.cpp)
target_link_libraries (test_message_jtty_text wsjt_qt wsjtx_udp-static wsjt_test_logger ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_message_jtty_text test_message_jtty_text)

add_executable (test_cloudlog_connection_check
  test_cloudlog_connection_check.cpp
  test_cloudlog_revision_stub.cpp
  ${CMAKE_SOURCE_DIR}/Network/Cloudlog.cpp
  )
add_dependencies (test_cloudlog_connection_check revisiontag)
target_include_directories (test_cloudlog_connection_check PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_cloudlog_connection_check Boost::log ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Widgets)
wsjt_add_qt_test (test_cloudlog_connection_check test_cloudlog_connection_check)

add_executable (test_sample_downloader
  test_sample_downloader.cpp
  ${CMAKE_SOURCE_DIR}/SampleDownloader/RemoteFile.cpp
  )
target_include_directories (test_sample_downloader PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries (test_sample_downloader ${WSJT_QT_PACKAGE}::Test ${WSJT_QT_PACKAGE}::Network)
wsjt_add_qt_test (test_sample_downloader test_sample_downloader)

if (WSJT_ENABLE_TSAN)
  set (wsjt_tsan_network_test_environment
    "QT_QPA_PLATFORM=offscreen"
    "TSAN_OPTIONS=${wsjt_tsan_network_options}")
  set_tests_properties (
    test_pskreporter_transport
    test_message_client_replay
    test_message_client_parsing
    test_message_server
    test_cloudlog_connection_check
    PROPERTIES ENVIRONMENT "${wsjt_tsan_network_test_environment}")
endif ()
