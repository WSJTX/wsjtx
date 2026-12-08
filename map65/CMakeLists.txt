set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)   

set (map65_CXXSRCS
  about.cpp
  astro.cpp
  bandmap.cpp
  cqdatasender.cpp
  commons.cpp
  devsetup.cpp
  displaytext.cpp
  fortran_mutex.cpp
  getdev.cpp
#  getfile.cpp
  livecq_decode.cpp
# map65_paths.cpp
  main.cpp
  mainwindow.cpp
  map65_decode_display_filter.cpp
  messages.cpp
  meterwidget.cpp
  plotter.cpp
  pskreporter_decode.cpp
  pskreporter_settings.cpp
  Radio.cpp
  runtime_paths.cpp
  ../Network/LiveCQUpload.cpp
  ../Network/PSKReporter.cpp
  ../Network/PSKReporterIPFIX.cpp
  set570.cpp
  signalmeter.cpp
  soundin.cpp
  soundout.cpp
  txtune.cpp
  widegraph.cpp
  )

set (map65_UISRCS
  about.ui
  astro.ui
  bandmap.ui
  devsetup.ui
  mainwindow.ui
  messages.ui
  txtune.ui
  widegraph.ui
)

set (map65_C_and_CXXSRCS
  ${map65_CSRCS}
  ${map65_CXXSRCS}
  )
set_property (SOURCE ${map65_C_and_CXXSRCS} APPEND_STRING PROPERTY COMPILE_FLAGS " -include wsjtx_config.h")
set_property (SOURCE ${map65_C_and_CXXSRCS} APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_BINARY_DIR}/wsjtx_config.h)

# build the subdirectories
add_subdirectory (libm65)

# UI generation
wsjt_qt_wrap_ui (map65_GENUISRCS ${map65_UISRCS})

# windres doesn't track a .rc file's ICON directive as a dependency, so an icon-only edit needs this to trigger a rebuild.
set_property (SOURCE map65.rc APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/wsjt.ico)

# Resource generation (About dialog logo + GPL logo)
wsjt_qt_add_resources (map65_RESOURCES_RCC about.qrc)

# Executable: only the .rc file is Windows-only
if (WIN32)
  add_executable(map65
      ${map65_CXXSRCS}
      ${map65_CSRCS}
      ${map65_GENUISRCS}
      ${map65_RESOURCES_RCC}
      map65.rc
  )
else()
  add_executable(map65
      ${map65_CXXSRCS}
      ${map65_CSRCS}
      ${map65_GENUISRCS}
      ${map65_RESOURCES_RCC}
  )
endif()

# Include directories (same on all platforms)
target_include_directories(map65 PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/map65/libm65
    ${FFTW3_INCLUDE_DIRS}
)

# Link libraries (same on all platforms except libusb)
target_link_libraries(map65 PRIVATE
    wsjt_qt
    m65impl
    ${FFTW3_LIBRARIES}
    ${WSJT_QT_PACKAGE}::Widgets
    ${WSJT_QT_PACKAGE}::Network
    ${WSJT_QT_PACKAGE}::SerialPort
    Portaudio::Portaudio
    Usb::Usb
)

if (APPLE)
  target_link_libraries(map65 PRIVATE m65_qt)
endif ()

# Linux needs libusb
# if (UNIX AND NOT APPLE)
#    find_package(PkgConfig REQUIRED)
#    pkg_check_modules(LIBUSB REQUIRED libusb-1.0)
#    target_include_directories(map65 PRIVATE ${LIBUSB_INCLUDE_DIRS})
#    target_link_libraries(map65 PRIVATE ${LIBUSB_LIBRARIES})
# endif()

# MAP65 must ALWAYS be a console subsystem executable on Windows
if (WIN32)
  set_target_properties(map65 PROPERTIES WIN32_EXECUTABLE OFF)
endif()

# WSJT_CREATE_WINMAIN now ONLY controls console visibility
if (WIN32 AND WSJT_CREATE_WINMAIN)
  target_compile_definitions(map65 PRIVATE MAP_GUI_SUBSYSTEM)
  endif()
