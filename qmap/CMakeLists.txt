set (qmap_CXXSRCS
  about.cpp
  astro.cpp
  devsetup.cpp
  decode_click_coalescer.cpp
  displaytext.cpp
  getfile.cpp
  livecq_parser.cpp
  main.cpp
  ../Network/LiveCQUpload.cpp
  mainwindow.cpp
  meterwidget.cpp
  plotter.cpp
  runtime_paths.cpp
  signalmeter.cpp
  soundin.cpp
  vertwaterfall.cpp
  vplotter.cpp
  widegraph.cpp
  )

if (WIN32)
  set (qmap_CXXSRCS ${qmap_CXXSRCS})
endif (WIN32)

set (qmap_UISRCS
  about.ui
  astro.ui
  devsetup.ui
  mainwindow.ui
  vertwaterfall.ui
  widegraph.ui
)

set (qmap_C_and_CXXSRCS
  ${qmap_CSRCS}
  ${qmap_CXXSRCS}
  )
set_property (SOURCE ${qmap_C_and_CXXSRCS} APPEND_STRING PROPERTY COMPILE_FLAGS " -include wsjtx_config.h")
set_property (SOURCE ${qmap_C_and_CXXSRCS} APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_BINARY_DIR}/wsjtx_config.h)

# build the subdirectories
add_subdirectory (libqmap)

# UI generation
wsjt_qt_wrap_ui (qmap_GENUISRCS ${qmap_UISRCS})

# windres doesn't track a .rc file's ICON directive as a dependency, so an icon-only edit needs this to trigger a rebuild.
set_property (SOURCE qmap.rc APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/wsjt.ico)

# Resource generation (About dialog logo + GPL logo)
wsjt_qt_add_resources (qmap_RESOURCES_RCC about.qrc)

add_executable (qmap ${qmap_CXXSRCS} ${qmap_CSRCS} ${qmap_GENUISRCS} ${qmap_RESOURCES_RCC} qmap.rc)
wsjt_qt_link_gui_entrypoint (qmap)
target_include_directories (qmap PRIVATE ${CMAKE_SOURCE_DIR} ${FFTW3_INCLUDE_DIRS})
target_link_libraries (qmap PRIVATE wsjt_qt qmap_impl ${FFTW3_LIBRARIES} ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Network Usb::Usb)

if (WSJT_CREATE_WINMAIN)
  set_target_properties (qmap PROPERTIES WIN32_EXECUTABLE ON)
endif (WSJT_CREATE_WINMAIN)
