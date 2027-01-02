#
# Dependency detection -- included from the top-level CMakeLists.txt
# at the equivalent point. Included (not add_subdirectory'd), so
# CMAKE_CURRENT_SOURCE_DIR stays the project root and results (found
# packages, RIGCTL*_EXE, LIBM_LIBRARIES, etc.) remain visible to the
# rest of the top-level file exactly as when this was inline.
#
#
# find some useful tools
#
include (CheckTypeSize)
include (CheckCSourceCompiles)
include (CheckIncludeFiles)
include (CheckSymbolExists)
include (generate_version_info)

#
# Platform checks
#
check_include_files ("stdlib.h;stdarg.h;string.h;float.h" STDC_HEADERS)
check_include_files (stdio.h HAVE_STDIO_H)
check_include_files (stdlib.h HAVE_STDLIB_H)
check_include_files (unistd.h HAVE_UNISTD_H)
check_include_files (sys/ioctl.h HAVE_SYS_IOCTL_H)
check_include_files (sys/types.h HAVE_SYS_TYPES_H)
check_include_files (fcntl.h HAVE_FCNTL_H)
check_include_files (sys/stat.h HAVE_SYS_STAT_H)
check_include_files ("linux/ppdev.h;linux/parport.h" HAVE_LINUX_PPDEV_H)
check_include_files ("dev/ppbus/ppi.h;dev/ppbus/ppbconf.h" HAVE_DEV_PPBUS_PPI_H)

#
# Standard C Math Library
#
set (LIBM_TEST_SOURCE "#include<math.h>\nfloat f; int main(){sqrt(f);return 0;}")
check_c_source_compiles ("${LIBM_TEST_SOURCE}" HAVE_MATH)
if (HAVE_MATH)
  set (LIBM_LIBRARIES)
else ()
  set (CMAKE_REQUIRED_LIBRARIES m)
  check_c_source_compiles ("${LIBM_TEST_SOURCE}" HAVE_LIBM_MATH)
  unset (CMAKE_REQUIRED_LIBRARIES)
  if (NOT HAVE_LIBM_MATH)
    message (FATAL_ERROR "Unable to use C math library functions")
  endif ()
  set (LIBM_LIBRARIES m)
endif ()

#
# Boost
#
option (Boost_USE_STATIC_LIBS "Link Boost statically" OFF)
find_package (Boost 1.62 REQUIRED COMPONENTS log_setup log)
get_target_property (_boost_log_setup_links Boost::log_setup INTERFACE_LINK_LIBRARIES)
if (NOT "Boost::log" IN_LIST _boost_log_setup_links)
  # FindBoost reverses this dependency; static setup users also need the Log core.
  get_target_property (_boost_log_links Boost::log INTERFACE_LINK_LIBRARIES)
  if (_boost_log_links)
    list (REMOVE_ITEM _boost_log_links Boost::log_setup)
    set_property (TARGET Boost::log PROPERTY INTERFACE_LINK_LIBRARIES "${_boost_log_links}")
  endif ()
  set_property (TARGET Boost::log_setup APPEND PROPERTY INTERFACE_LINK_LIBRARIES Boost::log)
endif ()
unset (_boost_log_links)
unset (_boost_log_setup_links)
if (Boost_USE_STATIC_LIBS)
  include ("${CMAKE_CURRENT_LIST_DIR}/Modules/verify_static_boost.cmake")
  wsjt_verify_static_boost (Boost::log_setup Boost::log)
endif ()

#
# OpenMP
#
find_package (OpenMP)

if (APPLE)
  set (WSJT_MACOS_LIBGOMP_LIBRARY "" CACHE FILEPATH "Path to the static GNU OpenMP runtime archive")
  if (NOT WSJT_MACOS_LIBGOMP_LIBRARY)
    execute_process (
      COMMAND ${CMAKE_Fortran_COMPILER} -print-file-name=libgomp.a
      OUTPUT_VARIABLE WSJT_MACOS_LIBGOMP_LIBRARY
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
      )
  endif ()
  if (NOT WSJT_MACOS_LIBGOMP_LIBRARY OR NOT EXISTS "${WSJT_MACOS_LIBGOMP_LIBRARY}")
    message (FATAL_ERROR "Static GNU OpenMP runtime archive not found. Set WSJT_MACOS_LIBGOMP_LIBRARY to libgomp.a for deployable macOS builds.")
  endif ()
endif ()

#
# fftw3 single precision library
#
find_package (FFTW3 COMPONENTS single threads REQUIRED)

#
# hamlib setup
#
find_package (Hamlib REQUIRED)
find_program (RIGCTL_EXE rigctl)
find_program (RIGCTLD_EXE rigctld)
find_program (RIGCTLCOM_EXE rigctlcom)

check_type_size (CACHE_ALL HAMLIB_OLD_CACHING)
set (CMAKE_REQUIRED_INCLUDES ${Hamlib_INCLUDE_DIR})
set (CMAKE_REQUIRED_LIBRARIES Hamlib::Hamlib)
check_c_source_compiles ("
#include <hamlib/rig.h>
int main(void) {
  return rig_set_cache_timeout_ms(0, HAMLIB_CACHE_ALL,
    rig_get_cache_timeout_ms(0, HAMLIB_CACHE_ALL));
}
" HAVE_HAMLIB_CACHE_TIMEOUT_API)
set (HAVE_HAMLIB_CACHING ${HAVE_HAMLIB_CACHE_TIMEOUT_API})
check_c_source_compiles ("
#include <hamlib/rig.h>
int main(void) { return sizeof(&rig_get_conf2) > 0 ? 0 : 1; }
" HAVE_HAMLIB_GET_CONF2)
unset (CMAKE_REQUIRED_INCLUDES)
unset (CMAKE_REQUIRED_LIBRARIES)

set (WSJT_HAMLIB_STREAMING "AUTO" CACHE STRING
  "Direct Hamlib network audio support: AUTO, ON, or OFF")
set_property (CACHE WSJT_HAMLIB_STREAMING PROPERTY STRINGS AUTO ON OFF)
if (NOT WSJT_HAMLIB_STREAMING MATCHES "^(AUTO|ON|OFF)$")
  message (FATAL_ERROR "WSJT_HAMLIB_STREAMING must be AUTO, ON, or OFF")
endif ()

set (HAVE_HAMLIB_STREAM_API 0)
if (NOT WSJT_HAMLIB_STREAMING STREQUAL "OFF")
  include (CMakePushCheckState)
  cmake_push_check_state (RESET)
  set (CMAKE_REQUIRED_INCLUDES ${Hamlib_INCLUDE_DIR})
  set (CMAKE_REQUIRED_LIBRARIES Hamlib::Hamlib)
  # Recheck after dependency changes in an existing build directory.
  unset (WSJT_HAMLIB_STREAM_API_LINKS CACHE)
  check_c_source_compiles ("
#include <hamlib/rig.h>

int main (void)
{
  RIG * rig = 0;
  rig_stream_t * stream = 0;
  struct rig_stream_config * config = rig_stream_config_alloc ();
  struct rig_stream_read_info info = {0};
  unsigned char buffer[2] = {0};
  size_t bytes_read = 0;
  size_t bytes_written = 0;
  volatile int result = 0;

  const struct rig_stream_caps * caps =
    rig_stream_caps_at (rig, rig_stream_caps_count (rig));

  if (config)
    {
      config->type = RIG_STREAM_TYPE_AUDIO_RX;
      config->format = RIG_STREAM_FORMAT_PCM_S16;
      config->sample_rate = 48000;
      config->channels = 1;
      config->buffer_duration_ms = 1000;
      config->require_native = RIG_STREAM_CONV_ALL;
    }

  result += caps
    ? (int) caps->formats + caps->sample_rates[0] + caps->channels[0]
    : 0;
  result += rig_stream_open (rig, config, &stream);
  result += rig_stream_get_conversions (stream);
  result += rig_stream_read (
    rig, stream, buffer, sizeof buffer, &bytes_read, 0, &info);
  result += info.drop_flags
    & (RIG_STREAM_DROP_GAP | RIG_STREAM_DROP_OVERRUN
       | RIG_STREAM_DROP_LINK | RIG_STREAM_DROP_UNSIZED);
  result += (int) info.dropped_samples;
  if (config) config->type = RIG_STREAM_TYPE_AUDIO_TX;
  result += rig_stream_write (
    rig, stream, buffer, sizeof buffer, &bytes_written, 0, 0);
  result += rig_stream_drain (rig, stream, 0);
  result += rig_stream_close (rig, stream);
  rig_stream_config_free (config);
  return result;
}
" WSJT_HAMLIB_STREAM_API_LINKS)
  cmake_pop_check_state ()
  if (WSJT_HAMLIB_STREAM_API_LINKS)
    set (HAVE_HAMLIB_STREAM_API 1)
  endif ()
endif ()

# Radio IQ receive needs the IQ stream type, the complex sample format and the
# stream metadata (center frequency, time source) on top of the stream API.
set (HAVE_HAMLIB_IQ_API 0)
if (HAVE_HAMLIB_STREAM_API)
  cmake_push_check_state (RESET)
  set (CMAKE_REQUIRED_INCLUDES ${Hamlib_INCLUDE_DIR})
  set (CMAKE_REQUIRED_LIBRARIES Hamlib::Hamlib)
  # Recheck after dependency changes in an existing build directory.
  unset (WSJT_HAMLIB_IQ_API_LINKS CACHE)
  check_c_source_compiles ("
#include <hamlib/rig.h>

int main (void)
{
  RIG * rig = 0;
  rig_stream_t * stream = 0;
  struct rig_stream_config * config = rig_stream_config_alloc ();
  struct rig_stream_read_info info = {0};
  struct rig_stream_metadata meta = {0};
  volatile int result = 0;

  if (config)
    {
      config->type = RIG_STREAM_TYPE_IQ_RX;
      config->format = RIG_STREAM_FORMAT_IQ_CF32;
    }
  result += rig_stream_read_metadata (rig, stream, &meta);
  result += (meta.field_mask & RIG_STREAM_META_CENTER_FREQ) ? (int) meta.center_freq : 0;
  result += info.time_valid + (int) info.sample_index + (int) info.seconds
    + (int) info.picoseconds;
  result += info.time_source == RIG_STREAM_TIME_SRC_HOST
    || info.time_source == RIG_STREAM_TIME_SRC_GPS
    || info.time_source == RIG_STREAM_TIME_SRC_NTP
    || info.time_source == RIG_STREAM_TIME_SRC_PTP;
  rig_stream_config_free (config);
  return result;
}
" WSJT_HAMLIB_IQ_API_LINKS)
  cmake_pop_check_state ()
  if (WSJT_HAMLIB_IQ_API_LINKS)
    set (HAVE_HAMLIB_IQ_API 1)
  endif ()
endif ()

if (WSJT_HAMLIB_STREAMING STREQUAL "ON" AND NOT HAVE_HAMLIB_STREAM_API)
  message (FATAL_ERROR
    "The selected Hamlib headers and library do not provide the stream API "
    "required for direct Hamlib audio. "
    "Hamlib_INCLUDE_DIR='${Hamlib_INCLUDE_DIR}', "
    "Hamlib_LIBRARY='${Hamlib_LIBRARY}'. "
    "Use matching headers and library from a Hamlib build with rig_stream_* support.")
endif ()
message (STATUS "Direct Hamlib network audio: ${HAVE_HAMLIB_STREAM_API} (WSJT_HAMLIB_STREAMING=${WSJT_HAMLIB_STREAMING})")
message (STATUS "Radio IQ over Hamlib: ${HAVE_HAMLIB_IQ_API}")

find_package (Usb REQUIRED)

if (WSJT_FOX_OTP)
  add_compile_definitions (FOX_OTP)
endif ()

#
# Selected Qt major
#

set (QT_DEFAULT_MAJOR_VERSION ${WSJTX_QT_MAJOR})
if (WSJTX_QT_MAJOR STREQUAL "6")
  if (CMAKE_CROSSCOMPILING AND NOT QT_HOST_PATH)
    message (FATAL_ERROR
      "Qt 6 cross-builds require QT_HOST_PATH pointing to matching native Qt 6 tools")
  endif ()
  find_package (Qt6 6.12 COMPONENTS Widgets SerialPort Multimedia PrintSupport Sql LinguistTools WebSockets Concurrent REQUIRED)
  add_compile_definitions (QT_WARN_DEPRECATED_UP_TO=0x060800)
  if (WIN32 AND Boost_USE_STATIC_LIBS)
    target_link_libraries (Boost::log INTERFACE synchronization)
  endif ()
else ()
  find_package (Qt5 5.15 COMPONENTS Widgets SerialPort Multimedia PrintSupport Sql LinguistTools WebSockets Concurrent REQUIRED)
endif ()
message (STATUS "Using ${WSJT_QT_PACKAGE} ${${WSJT_QT_PACKAGE}Core_VERSION}")
include (QtCompat)

set (WSJT_SERVICE_DISCOVERY "AUTO" CACHE STRING
  "Discovery of announced rigctld daemons (DNS-SD): AUTO, ON, or OFF")
set_property (CACHE WSJT_SERVICE_DISCOVERY PROPERTY STRINGS AUTO ON OFF)
if (NOT WSJT_SERVICE_DISCOVERY MATCHES "^(AUTO|ON|OFF)$")
  message (FATAL_ERROR "WSJT_SERVICE_DISCOVERY must be AUTO, ON, or OFF")
endif ()

# Each system has its own way to find announced services, and needs no
# library of its own for it.
set (HAVE_SERVICE_DISCOVERY_DNS_SD 0)
set (HAVE_SERVICE_DISCOVERY_WINDNS 0)
set (HAVE_SERVICE_DISCOVERY_AVAHI 0)
set (wsjt_service_discovery_backend none)
set (wsjt_service_discovery_missing "there is no service discovery for this system")
if (NOT WSJT_SERVICE_DISCOVERY STREQUAL "OFF")
  include (CMakePushCheckState)
  if (APPLE)
    cmake_push_check_state (RESET)
    # Recheck after dependency changes in an existing build directory.
    unset (WSJT_DNS_SD_LINKS CACHE)
    # macOS has these functions in its system library: no library is named here.
    check_c_source_compiles ("
#include <dns_sd.h>

int main (void)
{
  DNSServiceRef service = 0;
  return DNSServiceBrowse (&service, 0, 0, \"_rigctld._tcp\", 0, 0, 0);
}
" WSJT_DNS_SD_LINKS)
    cmake_pop_check_state ()
    if (WSJT_DNS_SD_LINKS)
      set (HAVE_SERVICE_DISCOVERY_DNS_SD 1)
      set (wsjt_service_discovery_backend dns_sd)
    endif ()
    set (wsjt_service_discovery_missing
      "a program that uses dns_sd.h does not compile and link")
  elseif (WIN32)
    cmake_push_check_state (RESET)
    unset (WSJT_WINDNS_DECLARES_BROWSE CACHE)
    # Windows 10 and later have the functions in dnsapi.dll. They are looked
    # up at run time, so only the declarations are needed here.
    check_c_source_compiles ("
#include <windows.h>
#include <windns.h>

int main (void)
{
  DNS_SERVICE_BROWSE_REQUEST browse;
  DNS_SERVICE_RESOLVE_REQUEST resolve;
  DNS_SERVICE_CANCEL cancel;
  PDNS_SERVICE_INSTANCE instance = 0;
  browse.Version = DNS_QUERY_REQUEST_VERSION1;
  resolve.Version = DNS_QUERY_REQUEST_VERSION1;
  (void) browse; (void) resolve; (void) cancel; (void) instance;
  return 0;
}
" WSJT_WINDNS_DECLARES_BROWSE)
    cmake_pop_check_state ()
    if (WSJT_WINDNS_DECLARES_BROWSE)
      set (HAVE_SERVICE_DISCOVERY_WINDNS 1)
      set (wsjt_service_discovery_backend windns)
    endif ()
    set (wsjt_service_discovery_missing
      "windns.h of this toolchain does not declare the DNS-SD browse and resolve requests")
  elseif (UNIX)
    # The Avahi daemon is reached over D-Bus; no Avahi library is used. A
    # system without the daemon shows an empty list.
    find_package (${WSJT_QT_PACKAGE}DBus QUIET)
    if (TARGET ${WSJT_QT_PACKAGE}::DBus)
      set (HAVE_SERVICE_DISCOVERY_AVAHI 1)
      set (wsjt_service_discovery_backend avahi-dbus)
    endif ()
    set (wsjt_service_discovery_missing
      "the D-Bus module of Qt (${WSJT_QT_PACKAGE}DBus) was not found")
  endif ()
endif ()

if (WSJT_SERVICE_DISCOVERY STREQUAL "ON" AND wsjt_service_discovery_backend STREQUAL "none")
  message (FATAL_ERROR
    "WSJT_SERVICE_DISCOVERY is ON, but ${wsjt_service_discovery_missing}. "
    "Use AUTO or OFF to build without it.")
endif ()
message (STATUS "Service discovery (DNS-SD): ${wsjt_service_discovery_backend} (WSJT_SERVICE_DISCOVERY=${WSJT_SERVICE_DISCOVERY})")

if (UNIX AND NOT APPLE AND WSJTX_QT_MAJOR STREQUAL "6")
  # Static Qt-ADS on Linux exports Qt6::GuiPrivate in adsTargets.cmake without
  # calling find_dependency() from qtadvanceddocking-qt6Config.cmake.
  find_package (Qt6 COMPONENTS GuiPrivate REQUIRED)
endif ()
set (WSJT_QT_ADS_PACKAGE "qtadvanceddocking-qt${WSJTX_QT_MAJOR}")
find_package (${WSJT_QT_ADS_PACKAGE} 5.1 CONFIG REQUIRED)

if (CMAKE_CROSSCOMPILING AND WSJTX_QT_MAJOR STREQUAL "5")
  if (NOT WSJT_QT_HOST_PATH)
    message (FATAL_ERROR
      "WSJT_QT_HOST_PATH is required when cross-compiling with Qt 5")
  endif ()
  foreach (_qt_tool IN ITEMS qmake moc uic rcc lrelease lupdate lconvert)
    if (TARGET ${WSJT_QT_PACKAGE}::${_qt_tool})
      set (_qt_host_tool "${WSJT_QT_HOST_PATH}/${_qt_tool}${CMAKE_HOST_EXECUTABLE_SUFFIX}")
      if (NOT EXISTS "${_qt_host_tool}")
        message (FATAL_ERROR "Native Qt tool not found: ${_qt_host_tool}")
      endif ()
      set_property (TARGET ${WSJT_QT_PACKAGE}::${_qt_tool} PROPERTY IMPORTED_LOCATION "${_qt_host_tool}")
      foreach (_qt_config IN ITEMS DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
        set_property (TARGET ${WSJT_QT_PACKAGE}::${_qt_tool} PROPERTY
          IMPORTED_LOCATION_${_qt_config} "${_qt_host_tool}")
      endforeach ()
    endif ()
  endforeach ()
  unset (_qt_config)
  unset (_qt_host_tool)
  unset (_qt_tool)
endif ()

if (WIN32)
  if (WSJTX_QT_MAJOR STREQUAL "5")
    add_compile_definitions (QT_NEEDS_QTMAIN)
  endif ()
  find_package (${WSJT_QT_PACKAGE} COMPONENTS AxContainer REQUIRED)
endif (WIN32)

#
# Library building setup
#
include (GenerateExportHeader)
set (CMAKE_CXX_VISIBILITY_PRESET hidden)
set (CMAKE_C_VISIBILITY_PRESET hidden)
set (CMAKE_Fortran_VISIBILITY_PRESET hidden)
set (CMAKE_VISIBILITY_INLINES_HIDDEN ON)
#set (CMAKE_INCLUDE_CURRENT_DIR_IN_INTERFACE ON)
