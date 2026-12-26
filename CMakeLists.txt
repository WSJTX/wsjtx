cmake_minimum_required (VERSION 3.12 FATAL_ERROR)

set (WSJTX_QT_MAJOR "6" CACHE STRING "Qt major version used by every target (5 or 6)")
set_property (CACHE WSJTX_QT_MAJOR PROPERTY STRINGS 5 6)
if (NOT WSJTX_QT_MAJOR MATCHES "^[56]$")
  message (FATAL_ERROR "WSJTX_QT_MAJOR must be 5 or 6")
endif ()
if (WSJTX_QT_MAJOR STREQUAL "6" AND CMAKE_VERSION VERSION_LESS 3.25)
  message (FATAL_ERROR "Qt 6.12 builds require CMake 3.25 or newer")
endif ()
set (WSJT_QT_PACKAGE "Qt${WSJTX_QT_MAJOR}")
if (DEFINED WSJT_CONFIGURED_QT_MAJOR AND NOT WSJT_CONFIGURED_QT_MAJOR STREQUAL WSJTX_QT_MAJOR)
  message (FATAL_ERROR "Use a separate build directory when changing WSJTX_QT_MAJOR")
endif ()
set (WSJT_CONFIGURED_QT_MAJOR "${WSJTX_QT_MAJOR}" CACHE INTERNAL "Qt major selected for this build directory")

if (APPLE)
  #
  # The following variables define the portability and compatability attributes of the Mac macOS build
  # they are choosen with care and should not be changed without good cause.
  #
  # Among other things these options are chosen to match the portability and compatability options of the
  # Qt framework dylibs which can be checked as follows:
  #
  # otool -l <binary> | grep -A3 LC_VERSION_MIN_MACOSX
  #
  if (NOT CMAKE_OSX_SYSROOT)
    execute_process (COMMAND xcrun --show-sdk-path
            OUTPUT_VARIABLE _SDK_PATH
            OUTPUT_STRIP_TRAILING_WHITESPACE)
    set (CMAKE_OSX_SYSROOT ${_SDK_PATH} CACHE STRING "Path to macOS SDK")
  endif ()

  # CI and release builds pass this explicitly. For local macOS builds, choose
  # the default deployment target from the target architecture.
  if (NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    if (DEFINED ENV{MACOSX_DEPLOYMENT_TARGET} AND NOT "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
      set (_WSJTX_MACOS_DEPLOYMENT_TARGET "$ENV{MACOSX_DEPLOYMENT_TARGET}")
    else ()
      set (_WSJTX_MACOS_ARCHITECTURES "${CMAKE_OSX_ARCHITECTURES}")
      if (NOT _WSJTX_MACOS_ARCHITECTURES)
        execute_process (COMMAND uname -m
          OUTPUT_VARIABLE _WSJTX_MACOS_ARCHITECTURES
          OUTPUT_STRIP_TRAILING_WHITESPACE)
      endif ()

      if (WSJTX_QT_MAJOR STREQUAL "6")
        set (_WSJTX_MACOS_DEPLOYMENT_TARGET 14.4)
      elseif (_WSJTX_MACOS_ARCHITECTURES MATCHES "(^|;)arm64($|;)")
        set (_WSJTX_MACOS_DEPLOYMENT_TARGET 11.0)
      else ()
        set (_WSJTX_MACOS_DEPLOYMENT_TARGET 10.13)
      endif ()
    endif ()

    set (CMAKE_OSX_DEPLOYMENT_TARGET "${_WSJTX_MACOS_DEPLOYMENT_TARGET}"
      CACHE STRING "Earliest macOS version supported by the target architecture")
  endif ()

  if (WSJTX_QT_MAJOR STREQUAL "6" AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS 14.4)
    message (FATAL_ERROR "Qt 6.12 requires a macOS deployment target of 14.4 or newer")
  endif ()

  set (CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-headerpad_max_install_names -Wl,-dead_strip_dylibs")
endif (APPLE)

if(APPLE)
    add_compile_definitions(FORTRAN_APPLE)
endif()

#
# CMake policies
#
if (POLICY CMP0020)
  cmake_policy (SET CMP0020 NEW) # link to Qt winmain on Windows
endif ()

if (POLICY CMP0043)
  cmake_policy (SET CMP0043 NEW) # ignore COMPILE_DEFINITIONS_<CONFIG>
endif ()

if (POLICY CMP0048)
  cmake_policy (SET CMP0048 NEW) # clear PROJECT_Version_* variables if not set in project() command
endif ()

if (POLICY CMP0063)
  cmake_policy (SET CMP0063 NEW) # honour visibility properties for all library types
endif ()

if (POLICY CMP0071)
  cmake_policy (SET CMP0071 NEW) # run automoc and autouic on generated sources
endif ()

if (POLICY CMP0075)
  cmake_policy (SET CMP0075 NEW) # honour CMAKE_REQUIRED_LIBRARIES in config checks
endif ()

include ("${CMAKE_CURRENT_LIST_DIR}/CMake/Modules/read_release_state.cmake")
set (wsjt_release_state_file "${CMAKE_CURRENT_LIST_DIR}/release-state.txt")
wsjt_read_release_state (
  "${wsjt_release_state_file}"
  WSJT_SOURCE_VERSION
  WSJT_SOURCE_RELEASE_CHANNEL
  WSJT_SOURCE_PRERELEASE_NUMBER
  WSJT_ARCHIVE_SOURCE_REVISION)
set_property (DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${wsjt_release_state_file}")

project (wsjtx
  VERSION ${WSJT_SOURCE_VERSION}.0
  LANGUAGES C CXX Fortran
  )

if (APPLE)
  if (CMAKE_VERSION VERSION_LESS 3.16)
    message (FATAL_ERROR "macOS builds require CMake 3.16 or later for Objective-C++ support")
  endif ()
  enable_language (OBJCXX)
endif ()

set (CMAKE_CXX_STANDARD 17)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS ON)

set (PROJECT_DESCRIPTION "WSJT-X: Digital Modes for Weak Signal Communications in Amateur Radio")
set (CMAKE_PROJECT_DESCRIPTION ${PROJECT_DESCRIPTION})
set (CMAKE_AUTOMOC OFF)
set (CMAKE_AUTOUIC OFF)
set (CMAKE_AUTORCC OFF)

function (wsjt_enable_qt_automoc target)
  set_target_properties (${target} PROPERTIES AUTOMOC ON)
endfunction ()

# Align windres with the active MinGW gcc to prevent MSYS path mangling
if(MINGW)
  # Derive windres.exe from the C compiler's directory (Qt MinGW toolchain)
  get_filename_component(_CC_DIR "${CMAKE_C_COMPILER}" DIRECTORY)
  find_program(WINDRES_EXECUTABLE NAMES windres.exe windres PATHS "${_CC_DIR}" NO_DEFAULT_PATH)
  if(NOT WINDRES_EXECUTABLE)
    # Fallback to normal PATH if not found beside gcc
    find_program(WINDRES_EXECUTABLE NAMES windres.exe windres)
  endif()
  if(NOT WINDRES_EXECUTABLE)
    message(FATAL_ERROR "windres not found; ensure MinGW bin dir is on PATH")
  endif()

  # Use MinGW windres directly; feed it forward-slash paths; avoid bash and MSYS gcc
  set(CMAKE_RC_COMPILER "${WINDRES_EXECUTABLE}")
  set(CMAKE_RC_COMPILE_OBJECT
    "<CMAKE_COMMAND> -E env MSYS2_ARG_CONV_EXCL='*' \"<CMAKE_RC_COMPILER>\" -O coff <DEFINES> <INCLUDES> <FLAGS> \"<SOURCE>\" \"<OBJECT>\""
  )
endif()

#
# Local CMake modules and support files
#
set (CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/CMake/Modules ${CMAKE_MODULE_PATH})

set (PROJECT_ARCHITECTURE "${CMAKE_SYSTEM_PROCESSOR}")
if (NOT PROJECT_ARCHITECTURE)
  # This is supposed to happen already on Windows
  if (CMAKE_SIZEOF_VOID_P MATCHES 8)
    set (PROJECT_ARCHITECTURE "x64")
  else ()
    set (PROJECT_ARCHITECTURE "$ENV{PROCESSOR_ARCHITECTURE}")
  endif ()
endif ()
message (STATUS "******************************************************")
message (STATUS "Building for for: ${CMAKE_SYSTEM_NAME}-${PROJECT_ARCHITECTURE}")
message (STATUS "******************************************************")

include (set_build_type)
wsjt_set_release_channel_cache ("${WSJT_SOURCE_RELEASE_CHANNEL}" "${WSJT_SOURCE_PRERELEASE_NUMBER}")
set_build_type ()
set (wsjtx_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}${BUILD_TYPE_REVISION}")
set (wsjtx_PACKAGE_VERSION "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}${BUILD_TYPE_PACKAGE_REVISION}")

#
# project information
#
set (PROJECT_BUNDLE_NAME "WSJT-X")
set (PROJECT_VENDOR "WSJT Development Group")
set (PROJECT_CONTACT "jtaylor@princeton.edu")
set (PROJECT_COPYRIGHT "Copyright (C) 2001-2026 by Joe Taylor, K1JT")
set (PROJECT_HOMEPAGE https://wsjtx.github.io/wsjtx/)
set (PROJECT_MANUAL wsjtx-main)
set (PROJECT_ONLINE_MANUAL_URL https://wsjtx.github.io/wsjtx/guide-full.html)
set (PROJECT_SAMPLES_URL https://wsjtx.github.io/wsjtx/)

# make sure that the default configuration is a RELEASE
if (NOT CMAKE_BUILD_TYPE)
  set (CMAKE_BUILD_TYPE RELEASE CACHE STRING
    "Choose the type of build, options are: None Debug Release."
    FORCE)
endif (NOT CMAKE_BUILD_TYPE)
if (CMAKE_BUILD_TYPE MATCHES "[Dd][Ee][Bb][Uu][Gg]")
  set (is_debug_build 1)
endif ()

# Uncomment locally to catch uses of Qt APIs deprecated through 5.15.
#add_definitions(-DQT_DISABLE_DEPRECATED_BEFORE=0x050F00)

#
# Options & features
#
#	Some of these directly effect compilation by being defined in
#	wsjtx_config.h.in which makes them available to the C/C++
#	pre-processor.
#
include (CMakeDependentOption)

# Allow the developer to select if Dynamic or Static libraries are built
OPTION (BUILD_SHARED_LIBS "Build Shared Libraries" OFF)
# Set the LIB_TYPE variable to STATIC
SET (LIB_TYPE STATIC)
wsjt_set_source_default_cache (WSJT_SOURCE_REVISION "${WSJT_ARCHIVE_SOURCE_REVISION}" "Source revision associated with this build")
if (WSJT_SOURCE_REVISION)
  string (LENGTH "${WSJT_SOURCE_REVISION}" _WSJT_SOURCE_REVISION_LENGTH)
  if (NOT WSJT_SOURCE_REVISION MATCHES "^[0-9a-fA-F]+$"
      OR (NOT _WSJT_SOURCE_REVISION_LENGTH EQUAL 40
          AND NOT _WSJT_SOURCE_REVISION_LENGTH EQUAL 64))
    message (FATAL_ERROR "WSJT_SOURCE_REVISION must be a full Git object ID")
  endif ()
  string (TOLOWER "${WSJT_SOURCE_REVISION}" WSJT_SOURCE_REVISION)
endif ()
if (BUILD_SHARED_LIBS)
  # User wants to build Dynamic Libraries, so change the LIB_TYPE variable to CMake keyword 'SHARED'
  set (LIB_TYPE SHARED)
endif (BUILD_SHARED_LIBS)

option (UPDATE_TRANSLATIONS "Update source translation translations/*.ts
files (WARNING: make clean will delete the source .ts files! Danger!)")
option (WSJT_SHARED_RUNTIME "Debugging option that allows running from a shared Cloud directory.")
option (WSJT_QDEBUG_TO_FILE "Redirect Qt debuging messages to a trace file.")
option (WSJT_TRACE_CAT "Debugging option that turns on CAT diagnostics.")
option (WSJT_TRACE_CAT_POLLS "Debugging option that turns on CAT diagnostics during polling.")
option (WSJT_SOFT_KEYING "Apply a ramp to CW keying envelope to reduce transients." ON)
option (WSJT_SKIP_MANPAGES "Skip *nix manpage generation.")
option (WSJT_GENERATE_DOCS "Generate documentation files." ON)
option (WSJT_RIG_NONE_CAN_SPLIT "Allow split operation with \"None\" as rig.")
option (WSJT_TRACE_UDP "Debugging option that turns on UDP message protocol diagnostics.")
option (WSJT_BUILD_UTILS "Build simulators and code demonstrators." ON)
option (WSJT_FOX_OTP "Enable Fox OTP Verification Messages." ON)
# Linux distribution, Flatpak, Homebrew, and other downstream package maintainers
# can set WSJT_ENABLE_UPDATE_CHECK=OFF when the system package manager owns
# upgrades so WSJT-X does not poll GitHub or prompt users to download upstream
# installers.
option (WSJT_ENABLE_UPDATE_CHECK
  "Enable automatic and manual checks for newer WSJT-X releases on GitHub." ON)
set (WSJT_UPDATE_RELEASES_API_URL
  "https://api.github.com/repos/WSJTX/wsjtx/releases?per_page=20" CACHE STRING
  "GitHub Releases API endpoint queried when checking for WSJT-X updates.")
option (WSJT_SKIP_BUNDLE_FIXUP "Skip install-time bundle dependency fixup." OFF)
option (WSJT_MACOS_INSTALL_TIME_FIXUP
  "Run legacy install-time BundleUtilities fixup for macOS bundles." OFF)
option (WSJT_SKIP_QMAP "Skip building QMAP." OFF)
option (WSJT_ENABLE_TESTS "Enable developer tests." ON)
option (WSJT_ENABLE_GUI_SMOKE_TESTS
  "Register GUI-driven smoke tests with CTest." OFF)
option (WSJT_ENABLE_STREAM_TIMING_TESTS
  "Register the stream codec's timing and measurement tests with CTest." OFF)
option (WSJT_ENABLE_ASAN_UBSAN "Instrument in-tree code with AddressSanitizer and UndefinedBehaviorSanitizer." OFF)
option (WSJT_ENABLE_TSAN "Instrument in-tree code with ThreadSanitizer." OFF)
set (WSJT_FORTRAN_LIBRARY_VARIANTS "AUTO" CACHE STRING
  "Fortran library variants to build: AUTO, BOTH, OPENMP_ONLY, or NON_OPENMP_ONLY.")
set_property (CACHE WSJT_FORTRAN_LIBRARY_VARIANTS PROPERTY STRINGS
  AUTO BOTH OPENMP_ONLY NON_OPENMP_ONLY)
CMAKE_DEPENDENT_OPTION (WSJT_QDEBUG_IN_RELEASE "Leave Qt debugging statements in Release configuration." OFF
  "NOT is_debug_build" OFF)
CMAKE_DEPENDENT_OPTION (WSJT_ENABLE_EXPERIMENTAL_FEATURES "Enable features not fully ready for public releases." ON
  is_debug_build OFF)
CMAKE_DEPENDENT_OPTION (WSJT_CREATE_WINMAIN
  "The wsjtx target is normally built as GUI executable with a WinMain entry point on Windows,
if you want a console application instead then set this option to OFF.

If you just want to see the debug output from the application then the easiest way is to
attach a debugger which will then receive the console output inside its console." ON
  "WIN32" OFF)

#
# install locations
#

if (APPLE)
  set (CMAKE_INSTALL_BINDIR ${CMAKE_PROJECT_NAME}.app/Contents/MacOS)
  set (CMAKE_INSTALL_DATAROOTDIR ${CMAKE_PROJECT_NAME}.app/Contents/Resources)
endif ()

include (GNUInstallDirs)

set (WSJT_DATA_DESTINATION "${CMAKE_INSTALL_DATADIR}/${CMAKE_PROJECT_NAME}")

set (PLUGIN_DESTINATION ${CMAKE_INSTALL_LIBDIR}/plugins)
set (QT_CONF_DESTINATION ${CMAKE_INSTALL_BINDIR})
if (WIN32)
  set (PLUGIN_DESTINATION plugins)
elseif (APPLE)
  set (PLUGIN_DESTINATION ${CMAKE_INSTALL_BINDIR}/../PlugIns)
  set (QT_CONF_DESTINATION ${CMAKE_INSTALL_DATAROOTDIR})
endif ()

set (WSJT_PLUGIN_DESTINATION ${PLUGIN_DESTINATION} CACHE PATH "Path for plugins")
set (WSJT_QT_CONF_DESTINATION ${QT_CONF_DESTINATION} CACHE PATH "Path for the qt.conf file")

if (WSJT_FOX_OTP)
  set (wsjt_fox_CXXSRCS
  )
  message (STATUS "Including Fox verification code feature")
endif ()

if (WSJT_ENABLE_TESTS)
     enable_testing ()
     message (STATUS "Including tests")
 endif()

# Fresh build trees have no timing history. Give stable tests taking roughly
# 10 seconds or longer a representative COST so parallel CTest runs start them
# early; relative ordering matters more than an exact duration.

include (CMake/Sources.cmake)
#
# decide on platform specifc packing and fixing up
#
if (APPLE)
  set (WSJTX_BUNDLE_VERSION ${wsjtx_VERSION})

  # make sure CMAKE_INSTALL_PREFIX ends in /
  string (LENGTH "${CMAKE_INSTALL_PREFIX}" LEN)
  math (EXPR LEN "${LEN} -1" )
  string (SUBSTRING "${CMAKE_INSTALL_PREFIX}" ${LEN} 1 ENDCH)
  if (NOT "${ENDCH}" STREQUAL "/")
    set (CMAKE_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}/")
  endif ()
endif (APPLE)


include (CMake/Dependencies.cmake)

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package (${WSJT_QT_PACKAGE}DBus QUIET)
endif ()

function (wsjt_link_system_appearance target)
  target_sources (${target} PRIVATE ${CMAKE_SOURCE_DIR}/widgets/SystemAppearance.cpp)
  if (TARGET ${WSJT_QT_PACKAGE}::DBus)
    target_link_libraries (${target} ${WSJT_QT_PACKAGE}::DBus)
    target_compile_definitions (${target} PRIVATE WSJTX_HAVE_APPEARANCE_DBUS)
  elseif (WIN32)
    target_link_libraries (${target} advapi32)
  endif ()
endfunction ()


if (WSJT_ENABLE_TSAN)
  # CTest ENVIRONMENT replaces inherited TSAN_OPTIONS, so every scoped file
  # must include the baseline dependency suppressions.
  set (wsjt_tsan_suppression_directory
    "${CMAKE_BINARY_DIR}/tsan-suppressions")
  file (MAKE_DIRECTORY "${wsjt_tsan_suppression_directory}")
  file (READ "${CMAKE_SOURCE_DIR}/tests/sanitizers/tsan.supp"
    wsjt_tsan_base_suppressions)
  file (GENERATE
    OUTPUT "${wsjt_tsan_suppression_directory}/tsan.supp"
    CONTENT "${wsjt_tsan_base_suppressions}")
  foreach (wsjt_tsan_scope IN ITEMS fortran network gui)
    file (READ
      "${CMAKE_SOURCE_DIR}/tests/sanitizers/tsan-${wsjt_tsan_scope}.supp"
      wsjt_tsan_scope_suppressions)
    file (GENERATE
      OUTPUT "${wsjt_tsan_suppression_directory}/tsan-${wsjt_tsan_scope}.supp"
      CONTENT "${wsjt_tsan_base_suppressions}\n${wsjt_tsan_scope_suppressions}")
    set (wsjt_tsan_${wsjt_tsan_scope}_options
      "halt_on_error=0:second_deadlock_stack=1:suppressions=${wsjt_tsan_suppression_directory}/tsan-${wsjt_tsan_scope}.supp")
  endforeach ()
endif ()

include (CMake/CompilerFlags.cmake)

if (HAVE_HAMLIB_STREAM_API)
  list (APPEND wsjt_qt_CXXSRCS Transceiver/HamlibStreamSession.cpp)
else ()
  list (APPEND wsjt_qt_CXXSRCS Transceiver/HamlibStreamSessionStub.cpp)
endif ()

# project definitions
add_definitions (-DCMAKE_BUILD -DBIGSYM=1)
if (NOT Boost_USE_STATIC_LIBS)
  add_definitions (-DBOOST_ALL_DYN_LINK)
endif ()
if (CMAKE_HOST_UNIX)
  add_definitions (-DUNIX)
elseif (CMAKE_HOST_WIN32)
  add_definitions (-DWIN32)
endif ()

#
# sub-directories
#
if (EXISTS ${CMAKE_SOURCE_DIR}/samples AND IS_DIRECTORY ${CMAKE_SOURCE_DIR}/samples)
  add_subdirectory (samples)
endif ()
if (WSJT_GENERATE_DOCS)
  add_subdirectory (doc)
endif (WSJT_GENERATE_DOCS)
set (WSJT_OPENMP_FORTRAN_AVAILABLE FALSE)
set (WSJT_OPENMP_FORTRAN_FLAGS "")
# C/C++ OpenMP and Fortran OpenMP can resolve to different runtimes,
# especially on macOS where Apple Clang and GNU Fortran are mixed.
if (OpenMP_Fortran_FOUND)
  set (WSJT_OPENMP_FORTRAN_AVAILABLE TRUE)
  set (WSJT_OPENMP_FORTRAN_FLAGS "${OpenMP_Fortran_FLAGS}")
elseif (CMAKE_Fortran_COMPILER_ID STREQUAL "GNU")
  set (WSJT_OPENMP_FORTRAN_AVAILABLE TRUE)
  set (WSJT_OPENMP_FORTRAN_FLAGS "-fopenmp")
endif ()

string (TOUPPER "${WSJT_FORTRAN_LIBRARY_VARIANTS}" WSJT_FORTRAN_LIBRARY_VARIANTS)
if (NOT WSJT_FORTRAN_LIBRARY_VARIANTS MATCHES "^(AUTO|BOTH|OPENMP_ONLY|NON_OPENMP_ONLY)$")
  message (FATAL_ERROR
    "WSJT_FORTRAN_LIBRARY_VARIANTS must be AUTO, BOTH, OPENMP_ONLY, or NON_OPENMP_ONLY")
endif ()

set (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS ${WSJT_FORTRAN_LIBRARY_VARIANTS})
if (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS STREQUAL "AUTO")
  if (APPLE)
    set (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS BOTH)
  elseif (WSJT_OPENMP_FORTRAN_AVAILABLE)
    set (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS BOTH)
  else ()
    set (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS NON_OPENMP_ONLY)
  endif ()
endif ()

if (APPLE AND WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS STREQUAL "OPENMP_ONLY")
  # The macOS app links the non-OpenMP Fortran library while jt9 carries
  # the GNU OpenMP runtime separately, so OPENMP_ONLY would change the
  # runtime boundary that keeps Apple Clang libomp out of the bundle.
  message (FATAL_ERROR "WSJT_FORTRAN_LIBRARY_VARIANTS=OPENMP_ONLY is not supported on macOS")
endif ()
if (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS MATCHES "^(BOTH|OPENMP_ONLY)$"
    AND NOT WSJT_OPENMP_FORTRAN_AVAILABLE)
  message (FATAL_ERROR
    "WSJT_FORTRAN_LIBRARY_VARIANTS=${WSJT_FORTRAN_LIBRARY_VARIANTS} requires OpenMP support")
endif ()

set (WSJT_BUILD_FORTRAN_NON_OPENMP FALSE)
set (WSJT_BUILD_FORTRAN_OPENMP FALSE)
if (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS MATCHES "^(BOTH|NON_OPENMP_ONLY)$")
  set (WSJT_BUILD_FORTRAN_NON_OPENMP TRUE)
endif ()
if (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS MATCHES "^(BOTH|OPENMP_ONLY)$")
  set (WSJT_BUILD_FORTRAN_OPENMP TRUE)
endif ()

# The concrete Fortran library that non-app consumers (utilities, qmap_impl,
# m65impl, tests) should link. These consumers use the non-OpenMP library when
# it exists and the OpenMP one only when it is the single variant built.
# Consumers link the wsjt_fort_common interface target (created once both
# libraries exist) rather than naming this.
set (WSJT_COMMON_FORT_TARGET wsjt_fort)
if (WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS STREQUAL "OPENMP_ONLY")
  set (WSJT_COMMON_FORT_TARGET wsjt_fort_omp)
endif ()
message (STATUS "Fortran library variants: requested=${WSJT_FORTRAN_LIBRARY_VARIANTS}, effective=${WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS}")
message (STATUS "Common Fortran target: ${WSJT_COMMON_FORT_TARGET}")
message (STATUS "QMAP: skip=${WSJT_SKIP_QMAP}")

# Internal usage requirements for targets whose own Fortran sources contain
# OpenMP directives. Static libraries keep the runtime dependency link-
# transitive without exporting the compile option to their consumers.
if (WSJT_OPENMP_FORTRAN_AVAILABLE)
  add_library (wsjt_fortran_openmp INTERFACE)
  if (TARGET OpenMP::OpenMP_Fortran AND NOT APPLE)
    target_link_libraries (wsjt_fortran_openmp
      INTERFACE OpenMP::OpenMP_Fortran)
  elseif (WSJT_OPENMP_FORTRAN_FLAGS)
    target_compile_options (wsjt_fortran_openmp INTERFACE
      $<$<COMPILE_LANGUAGE:Fortran>:${WSJT_OPENMP_FORTRAN_FLAGS}>)
    if (APPLE)
      target_link_libraries (wsjt_fortran_openmp INTERFACE
        "${WSJT_MACOS_LIBGOMP_LIBRARY}")
    else ()
      target_link_libraries (wsjt_fortran_openmp INTERFACE
        ${WSJT_OPENMP_FORTRAN_FLAGS})
    endif ()
  endif ()
endif ()

# build a library of package functionality (without and optionally with OpenMP support)
add_library (wsjt_cxx STATIC ${wsjt_CSRCS} ${wsjt_CXXSRCS})
target_include_directories (wsjt_cxx PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries (wsjt_cxx
  PUBLIC Boost::log_setup ${LIBM_LIBRARIES}
  PRIVATE ${FFTW3F_LIBRARY})
if (UNIX)
  include (CheckCXXSymbolExists)
  check_cxx_symbol_exists (shm_open "sys/mman.h" WSJT_SHM_OPEN_IN_LIBC)
  if (NOT WSJT_SHM_OPEN_IN_LIBC)
    include (CheckLibraryExists)
    check_library_exists (rt shm_open "" WSJT_SHM_OPEN_IN_LIBRT)
    if (NOT WSJT_SHM_OPEN_IN_LIBRT)
      message (FATAL_ERROR "POSIX shared memory requires shm_open in libc or librt")
    endif ()
    target_link_libraries (wsjt_cxx PUBLIC rt)
  endif ()
endif ()

# The same C decoder objects serve the standalone host and both engine archives.
# Keeping them with their Fortran callees avoids cyclic static-library links.
add_library (wsjt_wspr OBJECT ${wspr_decoder_CSRCS})
target_include_directories (wsjt_wspr PRIVATE ${FFTW3_INCLUDE_DIRS})

# build Fortran library routines without and optionally with OpenMP support
if (WSJT_BUILD_FORTRAN_NON_OPENMP)
  set (WSJT_FORTRAN_MODULE_DIR ${CMAKE_BINARY_DIR}/fortran_modules)
  file (MAKE_DIRECTORY ${WSJT_FORTRAN_MODULE_DIR})
  add_library (wsjt_fort STATIC ${wsjt_FSRCS} ${wsjt_jtty_CXXSRCS}
    $<TARGET_OBJECTS:wsjt_wspr>)
  set_target_properties (wsjt_fort
    PROPERTIES
    Fortran_MODULE_DIRECTORY ${WSJT_FORTRAN_MODULE_DIR}
    )
  target_include_directories (wsjt_fort INTERFACE
    $<BUILD_INTERFACE:${WSJT_FORTRAN_MODULE_DIR}>
    )
  target_link_libraries (wsjt_fort PUBLIC wsjt_cxx ${FFTW3_LIBRARIES})
endif ()
if (WSJT_BUILD_FORTRAN_OPENMP)
  set (WSJT_FORTRAN_OPENMP_MODULE_DIR ${CMAKE_BINARY_DIR}/fortran_modules_omp)
  file (MAKE_DIRECTORY ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
  add_library (wsjt_fort_omp STATIC ${wsjt_FSRCS} ${wsjt_jtty_CXXSRCS}
    $<TARGET_OBJECTS:wsjt_wspr>)
  set_target_properties (wsjt_fort_omp
    PROPERTIES
    Fortran_MODULE_DIRECTORY ${WSJT_FORTRAN_OPENMP_MODULE_DIR}
    )
  target_include_directories (wsjt_fort_omp INTERFACE
    $<BUILD_INTERFACE:${WSJT_FORTRAN_OPENMP_MODULE_DIR}>
    )
  target_link_libraries (wsjt_fort_omp
    PUBLIC wsjt_cxx ${FFTW3_LIBRARIES}
    PRIVATE wsjt_fortran_openmp)
  if (WSJT_ENABLE_TSAN)
    target_sources (wsjt_fort_omp PRIVATE lib/openmp_tsan.c)
    target_link_options (wsjt_fort_omp INTERFACE
      "LINKER:--wrap=GOMP_parallel"
      "LINKER:--wrap=GOMP_barrier"
      "LINKER:--wrap=GOMP_critical_name_start"
      "LINKER:--wrap=GOMP_critical_name_end")
  endif ()
endif ()

# Naming a missing target in target_link_libraries does not fail at configure
# time — CMake passes -l<name> to the linker and the failure surfaces later as
# a cryptic link error. Fail loudly here instead, naming the cause.
if (NOT TARGET wsjt_fort AND NOT TARGET wsjt_fort_omp)
  message (FATAL_ERROR
    "No Fortran variant was built (WSJT_FORTRAN_LIBRARY_VARIANTS='${WSJT_FORTRAN_LIBRARY_VARIANTS}', "
    "effective='${WSJT_EFFECTIVE_FORTRAN_LIBRARY_VARIANTS}'). This is an internal build "
    "configuration error.")
endif ()
if (NOT TARGET ${WSJT_COMMON_FORT_TARGET})
  message (FATAL_ERROR
    "Selected common Fortran target '${WSJT_COMMON_FORT_TARGET}' was not built. "
    "This is an internal build configuration error.")
endif ()

# Interface target for non-app consumers. The concrete Fortran archive carries
# its module path plus the C/C++ helper archive it calls into, preserving static
# link order without every consumer repeating wsjt_cxx.
add_library (wsjt_fort_common INTERFACE)
target_link_libraries (wsjt_fort_common INTERFACE ${WSJT_COMMON_FORT_TARGET})

function (wsjt_link_common_fortran tgt)
  target_link_libraries (${tgt} PUBLIC wsjt_fort_common)
endfunction ()

function (wsjt_add_simulator_usage_test tgt usage_pattern)
  if (WSJT_ENABLE_TESTS)
    string (TOLOWER "${tgt}" test_target)
    add_test (
      NAME test_${test_target}_usage
      COMMAND $<TARGET_FILE:${tgt}>
    )
    set_tests_properties (test_${test_target}_usage PROPERTIES
      PASS_REGULAR_EXPRESSION "${usage_pattern}"
      TIMEOUT 10
    )
  endif ()
endfunction ()

# Link the OpenMP Fortran variant onto an app target (jt9, wsjtx).
# Per-app stack/heap sizing stays at the call site.
function (wsjt_link_fortran_openmp tgt)
  target_link_libraries (${tgt} PRIVATE wsjt_fort_omp)
  set_target_properties (${tgt} PROPERTIES
    Fortran_MODULE_DIRECTORY ${WSJT_FORTRAN_OPENMP_MODULE_DIR})
endfunction ()

if (WSJT_ENABLE_TESTS AND EXISTS ${CMAKE_SOURCE_DIR}/tests AND IS_DIRECTORY ${CMAKE_SOURCE_DIR}/tests)
  add_subdirectory (tests)
endif ()

include (CMake/Utils.cmake)



add_executable (fmtave lib/fmtave.f90)

add_executable (fcal lib/fcal.f90)

add_executable (fmeasure lib/fmeasure.f90)

# build the wsprd WSPR mode decoder driver
generate_version_info (wsprd_VERSION_RESOURCES
  NAME wsprd
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "WSPR mode decoder"
)
# message(STATUS "RC compiler: ${CMAKE_RC_COMPILER}")
#  message(STATUS "RC rule: ${CMAKE_RC_COMPILE_OBJECT}")
#  message(STATUS "wsprd_VERSION_RESOURCES: ${wsprd_VERSION_RESOURCES}")

# wsprd's run over a file and the codec's WSPR calls, over wsjt_wspr's decoder.
# An object library, so its objects precede the archives that resolve its
# references on any link line (wsjt-codec's included).
add_library (wsprd_decode OBJECT ${wsprd_decode_CSRCS})
target_include_directories (wsprd_decode PRIVATE ${FFTW3_INCLUDE_DIRS})

add_executable(wsprd
  ${wsprd_CSRCS}
  $<TARGET_OBJECTS:wsprd_decode>
  $<TARGET_OBJECTS:wsjt_wspr>
  lib/indexx.f90
  lib/wsprd/osdwspr.f90
  # Without OpenMP flags: wsprd decodes on one thread (wsjt-codec takes the
  # OpenMP build of the same file from wsjt_fort_omp).
  lib/wsprd/wspr_parallel.f90
)

if(WIN32)
  # Attach the generated rc file; the RC rule above will compile it
  target_sources(wsprd PRIVATE ${wsprd_VERSION_RESOURCES})
endif()


target_include_directories (wsprd PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries (wsprd ${FFTW3_LIBRARIES} ${LIBM_LIBRARIES})



include_directories (${CMAKE_CURRENT_BINARY_DIR})

# As moc files are generated in the binary dir, tell CMake to always
# look for includes there:
set (CMAKE_INCLUDE_CURRENT_DIR ON)

#
# source navigation
#
include (CMake/SourceNavigation.cmake)


# Qt i18n - always include the country generic if any regional variant is included
set (LANGUAGES
  ca				# Catalan
  da				# Danish
  de				# German
  en				# English (we need this to stop
				# translation loaders loading the
				# second preference UI languge, it
				# doesn't need to be populated)
  en_GB				# English UK
  es				# Spanish
  hu				# Hungarian
  it				# Italian
  ja				# Japanese
  #no				# Norwegian
  pl				# Polish
  #pt				# Portuguese
  ru				# Russian
  #sv				# Swedish
  uk				# Ukrainian
  zh				# Chinese
  zh_TW				# Chinese traditional
  )
foreach (lang_ ${LANGUAGES})
  file (TO_NATIVE_PATH ${CMAKE_SOURCE_DIR}/translations/wsjtx_${lang_}.ts ts_)
  list (APPEND TS_FILES ${ts_})
  set (qt_translations_ "${QT_TRANSLATIONS_DIR}/qtbase_${lang_}.qm")
  if (EXISTS "${qt_translations_}")
    add_custom_command (
      OUTPUT "${CMAKE_BINARY_DIR}/qt_${lang_}.qm"
      COMMAND ${LCONVERT_EXECUTABLE} -o "${CMAKE_BINARY_DIR}/qt_${lang_}.qm" ${qt_translations_}
      COMMENT "Building required Qt translations for language ${lang_}"
      )
    list (APPEND QM_FILES "${CMAKE_BINARY_DIR}/qt_${lang_}.qm")
  endif ()
endforeach ()
if (UPDATE_TRANSLATIONS)
  message (STATUS "UPDATE_TRANSLATIONS option is set.")
  wsjt_qt_create_translation (
    QM_FILES ${wsjt_qt_UISRCS} ${wsjtx_UISRCS} ${wsjt_qt_CXXSRCS} ${wsjtx_CXXSRCS}
    ${TS_FILES}
    OPTIONS -I${CMAKE_CURRENT_SOURCE_DIR}
    )
else ()
  wsjt_qt_add_translation (QM_FILES ${TS_FILES})
endif ()
add_custom_target (translations DEPENDS ${QM_FILES})
set_property (DIRECTORY PROPERTY CLEAN_NO_CUSTOM TRUE)

# embedded resources
function (add_resources resources path)
  foreach (resource_file_ ${ARGN})
    get_filename_component (name_ ${resource_file_} NAME)
    if (IS_ABSOLUTE "${resource_file_}")
      file (TO_NATIVE_PATH ${resource_file_} source_)
    else ()
      file (TO_NATIVE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/${resource_file_} source_)
    endif ()
    file (TO_NATIVE_PATH ${path}/${name_} dest_)
    set (resources_ "${resources_}\n    <file alias=\"${dest_}\">${source_}</file>")
    set (${resources} ${${resources}}${resources_} PARENT_SCOPE)
  endforeach (resource_file_ ${ARGN})
endfunction (add_resources resources path)

add_resources (wsjtx_RESOURCES "" ${TOP_LEVEL_RESOURCES})
add_resources (wsjtx_RESOURCES /Palettes ${PALETTE_FILES})
add_resources (wsjtx_RESOURCES /Translations ${QM_FILES})

configure_file (wsjtx.qrc.in wsjtx.qrc @ONLY)

# UI generation
wsjt_qt_wrap_ui (wsjt_qt_GENUISRCS ${wsjt_qt_UISRCS})
wsjt_qt_wrap_ui (wsjtx_GENUISRCS ${wsjtx_UISRCS})

# Resource generation
wsjt_qt_add_resources (wsjtx_RESOURCES_RCC
  ${CMAKE_BINARY_DIR}/wsjtx.qrc
  contrib/QDarkStyleSheet/qdarkstyle/style.qrc
  )

# AX COM servers
if (WIN32)
  include (QtAxMacros)
  if (OMNIRIG_TYPE_LIB)
    file (TO_CMAKE_PATH "${OMNIRIG_TYPE_LIB}" AXSERVERSRCS)
    message (STATUS "Using OmniRig type library: ${AXSERVERSRCS}")
  else ()
    execute_process (
      COMMAND "${DUMPCPP_Executable}" -getfile {4FE359C5-A58F-459D-BE95-CA559FB4F270}
      OUTPUT_VARIABLE AXSERVER
      OUTPUT_STRIP_TRAILING_WHITESPACE
      )
    string (STRIP "${AXSERVER}" AXSERVER)
    if (NOT AXSERVER)
      message (FATAL_ERROR "You need to install OmniRig on this computer, or pass -DOMNIRIG_TYPE_LIB=<path>")
    endif ()
    string (REPLACE "\"" "" AXSERVER "${AXSERVER}")
    file (TO_CMAKE_PATH "${AXSERVER}" AXSERVERSRCS)
  endif ()
  wrap_ax_server (GENAXSRCS ${AXSERVERSRCS})
endif (WIN32)

#
# targets dependent on Qt
#

# build a library for the QCustomPlot widget
add_library (qcp STATIC ${qcp_CXXSRCS})
wsjt_enable_qt_automoc (qcp)
target_include_directories (qcp PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/qcustomplot-source>)
target_link_libraries (qcp ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::PrintSupport)

if (APPLE)
  find_library (APPKIT_FRAMEWORK AppKit)
  add_library (wsjt_macos_appearance STATIC Darwin/NativeAppearance.mm)
  set_target_properties (wsjt_macos_appearance PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED ON)
  target_link_libraries (wsjt_macos_appearance PRIVATE ${APPKIT_FRAMEWORK})
endif ()

# build a library of package Qt functionality
add_library (wsjt_qt STATIC ${wsjt_qt_CXXSRCS} ${wsjt_qt_GENUISRCS} ${GENAXSRCS}
  DecoderDiagnostics.cpp)
if (WSJTX_QT_MAJOR STREQUAL "5")
  target_sources (wsjt_qt PRIVATE Audio/Qt5AudioOutput.cpp)
  if (APPLE)
    find_library (COREAUDIO_FRAMEWORK CoreAudio)
    target_link_libraries (wsjt_qt ${COREAUDIO_FRAMEWORK})
  elseif (WIN32)
    target_link_libraries (wsjt_qt ole32)
  endif ()
endif ()
wsjt_enable_qt_automoc (wsjt_qt)
wsjt_link_system_appearance (wsjt_qt)
# set wsjtx_udp exports to static variants
target_compile_definitions (wsjt_qt PUBLIC UDP_STATIC_DEFINE)
target_link_libraries (wsjt_qt Hamlib::Hamlib Boost::log qcp ${WSJT_QT_PACKAGE}::Widgets ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Multimedia ${WSJT_QT_PACKAGE}::SerialPort ${WSJT_QT_PACKAGE}::Sql ${WSJT_QT_PACKAGE}::WebSockets ${WSJT_QT_PACKAGE}::Concurrent)
if (WIN32)
  target_link_libraries (wsjt_qt ${WSJT_QT_PACKAGE}::AxContainer dwmapi)
  if (WSJTX_QT_MAJOR STREQUAL "5")
    target_link_libraries (wsjt_qt Qt5::AxBase)
  endif ()
elseif (APPLE)
  target_link_libraries (wsjt_qt wsjt_macos_appearance)
endif ()

# build a library of WSJT Qt multimedia components
add_library (wsjt_qtmm STATIC ${wsjt_qtmm_CXXSRCS} ${wsjt_qtmm_GENUISRCS})
wsjt_enable_qt_automoc (wsjt_qtmm)
target_link_libraries (wsjt_qtmm ${WSJT_QT_PACKAGE}::Multimedia)
target_link_libraries (wsjt_qt wsjt_qtmm)

# build the jt9 slow mode decoder driver
generate_version_info (jt9_VERSION_RESOURCES
  NAME jt9
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "jt9 - WSJT-X slow mode decoder"
  )

add_executable (record_time_signal Audio/tools/record_time_signal.cpp)
wsjt_enable_qt_automoc (record_time_signal)
target_link_libraries (record_time_signal wsjt_cxx wsjt_qtmm wsjt_qt)

add_executable (jt9 ${jt9_FSRCS} ${jt9_VERSION_RESOURCES})

if (TARGET test_streaming_consumers)
  add_dependencies (test_streaming_consumers wsjt-codec)
endif ()

if (WSJT_BUILD_UTILS)
  add_executable (ft8sim lib/ft8/ft8sim.f90 lib/print_version.c ${jt9_VERSION_RESOURCES})
  wsjt_link_common_fortran (ft8sim)
  wsjt_add_simulator_usage_test (ft8sim "Usage:[ ]+ft8sim")
endif ()

if (WSJT_ENABLE_TESTS)
  string (REPLACE "." "\\." wsjtx_version_pattern "${wsjtx_VERSION}")
  foreach (program jt9 wsjt-codec)
    add_test (NAME test_${program}_version COMMAND $<TARGET_FILE:${program}> --version)
    set_tests_properties (test_${program}_version PROPERTIES
      PASS_REGULAR_EXPRESSION "^${program} ${wsjtx_version_pattern} \\(revision ([0-9a-f]+(-dirty)?|unavailable)\\)"
      )
  endforeach ()
  add_test (NAME test_jt9_cli_validation
    COMMAND ${CMAKE_COMMAND} -DJT9=$<TARGET_FILE:jt9>
            -DWSJT_CODEC=$<TARGET_FILE:wsjt-codec>
            -DWSJT_ENABLE_TSAN=${WSJT_ENABLE_TSAN}
            -P ${CMAKE_SOURCE_DIR}/tests/unit/jt9/test_jt9_cli_validation.cmake)
  if (WSJT_ENABLE_TSAN)
    set_property (TEST test_jt9_cli_validation APPEND PROPERTY ENVIRONMENT
      "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
  endif ()
  add_test (NAME test_jt9_stream_option
    COMMAND ${CMAKE_COMMAND} -DJT9=$<TARGET_FILE:jt9> -DWSJT_CODEC=$<TARGET_FILE:wsjt-codec>
            -DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/StreamOption
            -P ${CMAKE_SOURCE_DIR}/tests/unit/jt9/test_jt9_stream_option.cmake)
  # Source archives omit samples/.
  if (EXISTS "${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav")
    add_test (NAME test_jt9_partner_default
      COMMAND ${CMAKE_COMMAND} -DJT9=$<TARGET_FILE:jt9> -DWSJT_CODEC=$<TARGET_FILE:wsjt-codec>
              -DSAMPLE=${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav
              -DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/PartnerDefault
              -P ${CMAKE_SOURCE_DIR}/tests/unit/jt9/test_jt9_partner_default.cmake)
    set_tests_properties (test_jt9_partner_default PROPERTIES
      LABELS "decoder;ft8;integration" TIMEOUT 120)
    if (WSJT_ENABLE_TSAN)
      set_tests_properties (test_jt9_partner_default PROPERTIES
        ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
    endif ()
  endif ()

  if (EXISTS "${CMAKE_SOURCE_DIR}/samples/MSK144/181211_120800.wav" AND
      EXISTS "${CMAKE_SOURCE_DIR}/samples/MSK144/181211_120500.wav")
    add_test (NAME test_jt9_msk144_wav
      COMMAND ${CMAKE_COMMAND} -DJT9=$<TARGET_FILE:jt9> -DWSJT_CODEC=$<TARGET_FILE:wsjt-codec>
              -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
              -DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/Msk144Wav
              -DSAMPLE=${CMAKE_SOURCE_DIR}/samples/MSK144/181211_120800.wav
              -DSECOND_SAMPLE=${CMAKE_SOURCE_DIR}/samples/MSK144/181211_120500.wav
              -P ${CMAKE_SOURCE_DIR}/tests/integration/jt9/test_msk144_wav.cmake)
    set_tests_properties (test_jt9_msk144_wav PROPERTIES
      LABELS "decoder;msk144;integration" TIMEOUT 400)
    if (WSJT_ENABLE_TSAN)
      set_tests_properties (test_jt9_msk144_wav PROPERTIES
        ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
    endif ()
  else ()
    set (missing_msk144_samples)
    foreach (msk144_sample IN ITEMS 181211_120800.wav 181211_120500.wav)
      if (NOT EXISTS "${CMAKE_SOURCE_DIR}/samples/MSK144/${msk144_sample}")
        list (APPEND missing_msk144_samples "samples/MSK144/${msk144_sample}")
      endif ()
    endforeach ()
    list (JOIN missing_msk144_samples ", " missing_msk144_samples)
    message (STATUS "Skipping test_jt9_msk144_wav: missing optional recordings: ${missing_msk144_samples}")
  endif ()

  find_package (Python3 COMPONENTS Interpreter QUIET)
  if (Python3_Interpreter_FOUND)
    add_test (NAME test_jt65_stream
      COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_SOURCE_DIR}/tests/integration/jt65/check_stream.py
        $<TARGET_FILE:wsjt-codec>
        ${CMAKE_SOURCE_DIR}/test/wav_to_stream_harness.py
        ${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/jt65-engine.wav
        ${CMAKE_BINARY_DIR}/Testing/Jt65Stream)
    set_tests_properties (test_jt65_stream PROPERTIES
      FIXTURES_REQUIRED jt65_engine_wav TIMEOUT 75 LABELS "decoder;jt65;integration")
    if (WSJT_ENABLE_TSAN)
      set_tests_properties (test_jt65_stream PROPERTIES
        ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
    endif ()
    # A pseudo-terminal on stdin; the WAV cases need samples/, which source archives omit.
    if (APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
      set (codec_terminal_sample "")
      if (EXISTS "${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav")
        set (codec_terminal_sample "${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav")
      endif ()
      add_test (NAME test_wsjt_codec_terminal
        COMMAND ${Python3_EXECUTABLE}
          ${CMAKE_SOURCE_DIR}/tests/unit/jt9/test_wsjt_codec_terminal.py
          $<TARGET_FILE:wsjt-codec>
          $<TARGET_FILE:jt9>
          ${CMAKE_BINARY_DIR}/Testing/CodecTerminal
          ${codec_terminal_sample})
      set_tests_properties (test_wsjt_codec_terminal PROPERTIES
        LABELS "streaming;integration" TIMEOUT 300)
      if (WSJT_ENABLE_TSAN)
        set_tests_properties (test_wsjt_codec_terminal PROPERTIES
          ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
      endif ()
    endif ()
  endif ()
  add_subdirectory (tests/integration/codec_examples)

  # Golden output is pinned to the required GNU/Linux x86-64 decoder path.
  if (EXISTS "${CMAKE_SOURCE_DIR}/samples" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
      CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    # mode_args is one or more jt9 flags (e.g. -8, or --q65 -p 30 -f 1000 -d 3).
    # $<SEMICOLON> protects the list separators through the single -DMODE=...
    # COMMAND argument; compare_decoder_output.cmake expands ${MODE} unquoted
    # so it splits back into separate jt9 arguments on the far side.
    function (wsjt_add_jt9_golden_test test_name sample expected)
      set (mode_args ${ARGN})
      string (REPLACE ";" "$<SEMICOLON>" mode_args "${mode_args}")
      set (work_dir "${CMAKE_BINARY_DIR}/Testing/Golden/${test_name}")
      file (MAKE_DIRECTORY "${work_dir}")
      add_test (NAME ${test_name}
        COMMAND ${CMAKE_COMMAND}
          -DJT9=$<TARGET_FILE:jt9>
          "-DMODE=${mode_args}"
          -DSAMPLE=${CMAKE_SOURCE_DIR}/${sample}
          -DEXPECTED=${CMAKE_SOURCE_DIR}/${expected}
          -DWORK_DIR=${work_dir}
          -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
          -P ${CMAKE_SOURCE_DIR}/tests/integration/jt9/compare_decoder_output.cmake)
      set_tests_properties (${test_name} PROPERTIES
        LABELS "decoder;golden;integration"
        TIMEOUT 120)
      if (WSJT_ENABLE_TSAN)
        set_tests_properties (${test_name} PROPERTIES
          ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
      endif ()
    endfunction ()

    wsjt_add_jt9_golden_test (
      test_jt9_golden_ft8_210703_133430
      samples/FT8/210703_133430.wav
      test/fixtures/ft8_210703_133430.expected.txt
      -8)
    if (WSJT_BUILD_FORTRAN_OPENMP)
      function (wsjt_add_jt9_mtd_golden_test test_name processors mtd_workers
          decode_cycles fft_threads)
        set (options CONSECUTIVE_PERIODS)
        set (one_value_args MY_CALL DX_CALL QSO_FREQUENCY QSO_PROGRESS)
        cmake_parse_arguments (MTD_TEST "${options}" "${one_value_args}" "" ${ARGN})
        set (work_dir "${CMAKE_BINARY_DIR}/Testing/Golden/${test_name}")
        file (MAKE_DIRECTORY "${work_dir}")
        add_test (NAME ${test_name}
          COMMAND ${CMAKE_COMMAND}
            -DJT9=$<TARGET_FILE:jt9>
            -DSAMPLE=${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav
            -DEXPECTED=${CMAKE_SOURCE_DIR}/test/fixtures/ft8_210703_133430_mtd.expected.txt
            -DWORK_DIR=${work_dir}
            -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
            -DMTD_WORKERS=${mtd_workers}
            -DDECODE_CYCLES=${decode_cycles}
            -DFFT_THREADS=${fft_threads}
            -DCONSECUTIVE_PERIODS=${MTD_TEST_CONSECUTIVE_PERIODS}
            -DMY_CALL=${MTD_TEST_MY_CALL}
            -DDX_CALL=${MTD_TEST_DX_CALL}
            -DQSO_FREQUENCY=${MTD_TEST_QSO_FREQUENCY}
            -DQSO_PROGRESS=${MTD_TEST_QSO_PROGRESS}
            -P ${CMAKE_SOURCE_DIR}/tests/integration/jt9/compare_mtd_messages.cmake)
        set_tests_properties (${test_name} PROPERTIES
          LABELS "decoder;golden;integration;mtd"
          PROCESSORS ${processors}
          TIMEOUT 120)
        if (WSJT_ENABLE_TSAN)
          set_tests_properties (${test_name} PROPERTIES
            ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
        endif ()
      endfunction ()

      if (WSJT_ENABLE_TSAN)
        # One decode cycle covers the same full sample and golden message set
        # while keeping the instrumented two-worker synchronization bounded.
        wsjt_add_jt9_mtd_golden_test (
          test_jt9_mtd_ft8_210703_133430_tsan 2 2 1 1)
        # Reusing the sample in one process carries decoded messages into the
        # next period and exercises signal-directed and QSO-state concurrency.
        wsjt_add_jt9_mtd_golden_test (
          test_jt9_mtd_ft8_prior_period_qso_tsan 2 2 1 1
          CONSECUTIVE_PERIODS
          MY_CALL K1JT
          DX_CALL HA0DU
          QSO_FREQUENCY 590
          QSO_PROGRESS 1)
        set_tests_properties (test_jt9_mtd_ft8_prior_period_qso_tsan PROPERTIES
          TIMEOUT 360)
      else ()
        wsjt_add_jt9_mtd_golden_test (
          test_jt9_mtd_ft8_210703_133430 4 4 3 3)
        # Keep the stateful path covered in ordinary OpenMP builds as well as
        # sanitizer builds.
        wsjt_add_jt9_mtd_golden_test (
          test_jt9_mtd_ft8_prior_period_qso 4 4 1 1
          CONSECUTIVE_PERIODS
          MY_CALL K1JT
          DX_CALL HA0DU
          QSO_FREQUENCY 590
          QSO_PROGRESS 1)
        wsjt_add_jt9_mtd_golden_test (
          test_jt9_mtd_ft8_210703_133430_limited_team 2 4 3 3)
        # The -N 4 request requires at least three visible processors for this
        # limit to reduce the runtime team.
        set_tests_properties (test_jt9_mtd_ft8_210703_133430_limited_team PROPERTIES
          ENVIRONMENT "OMP_THREAD_LIMIT=2")
      endif ()
    endif ()
    wsjt_add_jt9_golden_test (
      test_jt9_golden_jt9_130418_1742
      samples/JT9/130418_1742.wav
      test/fixtures/jt9_130418_1742.expected.txt
      -9)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_q65_30a_201203_024000
      samples/Q65/30A_Ionoscatter_6m/201203_024000.wav
      test/fixtures/q65_30a_201203_024000.expected.txt
      --q65 -p 30 -f 1000 -d 3)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_q65_300a_201210_0505
      samples/Q65/300A_Optical_Scatter/201210_0505.wav
      test/fixtures/q65_300a_201210_0505.expected.txt
      --q65 -p 300 -f 1000 -d 3)
    set_tests_properties (test_jt9_golden_q65_300a_201210_0505 PROPERTIES
      COST 18)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_q65_60d_201212_1838
      samples/Q65/60D_EME_10GHz/201212_1838.wav
      test/fixtures/q65_60d_201212_1838.expected.txt
      --q65 -b D -p 60 -f 1000 -d 3)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_msk144_181211_120800
      samples/MSK144/181211_120800.wav
      test/fixtures/msk144_181211_120800.expected.txt
      --msk144 -p 15 -f 1500 -F 50 -d 3)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_fst4_210115_0058
      samples/FST4+FST4W/210115_0058.wav
      test/fixtures/fst4_210115_0058.expected.txt
      --fst4 -p 60 -f 1331 -L 1000 -H 1400 -d 3)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_fst4w_201230_0300
      samples/FST4+FST4W/201230_0300.wav
      test/fixtures/fst4w_201230_0300.expected.txt
      --fst4w -p 1800 -f 1433 -F 100 -d 3)
    if (WSJT_ENABLE_TSAN)
      set_tests_properties (test_jt9_golden_fst4w_201230_0300 PROPERTIES TIMEOUT 600)
    endif ()
    wsjt_add_jt9_golden_test (
      test_jt9_golden_ft4_000000_000002
      samples/FT4/000000_000002.wav
      test/fixtures/ft4_000000_000002.expected.txt
      --ft4 -d 3)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_jt65_000000_0004
      samples/JT65/JT65B/000000_0004.wav
      test/fixtures/jt65_000000_0004.expected.txt
      --jt65 -b B -f 1700 -d 3)
    wsjt_add_jt9_golden_test (
      test_jt9_golden_jt4_OK1KIR_141105_175700
      samples/JT4/JT4F/OK1KIR_141105_175700.WAV
      test/fixtures/jt4_OK1KIR_141105_175700.expected.txt
      --jt4 -b F -f 1200 -d 3)

    # WSPR decodes via the standalone wsprd binary, not jt9. -a isolates its
    # writable side files (wspr_wisdom.dat, ALL_WSPR.TXT, wspr_spots.txt,
    # wspr_timer.out, hashtable.txt) in the per-test work dir; confirmed this
    # doesn't affect stdout.
    # [OPTIONS <option>...] are wsprd's options before -a and [DIAL <MHz>] its -f
    # after -a, as WSJT-X gives them. SIDE_FILES runs wsprd in a fresh data
    # directory and compares ALL_WSPR.TXT, wspr_spots.txt and hashtable.txt as
    # well. [GENERATE <seed> <message> <Hz> <snr> <start> SHA256 <hex>]:
    # wspr_test_audio writes <sample>, a file name in the work dir, which must
    # have that SHA-256.
    function (wsjt_add_wsprd_golden_test test_name sample expected)
      cmake_parse_arguments (WSPRD_TEST "SIDE_FILES" "DIAL;SHA256" "OPTIONS;GENERATE" ${ARGN})
      set (work_dir "${CMAKE_BINARY_DIR}/Testing/Golden/${test_name}")
      file (MAKE_DIRECTORY "${work_dir}")
      set (sample_path "${CMAKE_SOURCE_DIR}/${sample}")
      set (extra_args "")
      if (WSPRD_TEST_OPTIONS)
        string (REPLACE ";" "$<SEMICOLON>" options "${WSPRD_TEST_OPTIONS}")
        list (APPEND extra_args "-DOPTIONS=${options}")
      endif ()
      if (WSPRD_TEST_DIAL)
        list (APPEND extra_args -DDIAL=${WSPRD_TEST_DIAL})
      endif ()
      if (WSPRD_TEST_SIDE_FILES)
        list (APPEND extra_args -DSIDE_FILES=ON)
      endif ()
      if (WSPRD_TEST_GENERATE)
        set (sample_path "${work_dir}/${sample}")
        string (REPLACE ";" "$<SEMICOLON>" audio_args "${WSPRD_TEST_GENERATE}")
        list (APPEND extra_args
          -DAUDIO=$<TARGET_FILE:wspr_test_audio>
          "-DAUDIO_ARGS=${audio_args}"
          -DAUDIO_SHA256=${WSPRD_TEST_SHA256})
      endif ()
      add_test (NAME ${test_name}
        COMMAND ${CMAKE_COMMAND}
          -DWSPRD=$<TARGET_FILE:wsprd>
          -DSAMPLE=${sample_path}
          -DEXPECTED=${CMAKE_SOURCE_DIR}/${expected}
          -DWORK_DIR=${work_dir}
          ${extra_args}
          -P ${CMAKE_SOURCE_DIR}/tests/integration/wsprd/compare_wsprd_output.cmake)
      set_tests_properties (${test_name} PROPERTIES
        LABELS "decoder;golden;integration"
        TIMEOUT 120)
      if (WSPRD_TEST_GENERATE AND WSJT_ENABLE_TSAN)
        set_tests_properties (${test_name} PROPERTIES
          ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
      endif ()
    endfunction ()

    wsjt_add_wsprd_golden_test (
      test_wsprd_golden_150426_0918
      samples/WSPR/150426_0918.wav
      test/fixtures/wspr_150426_0918.expected.txt)
    # WSJT-X's three depths (widgets/mainwindow.cpp) on the sample, and on a
    # generated type 2 period that -qB does not decode because -q tries one time
    # offset per candidate; more would decode it.
    foreach (depth 1 2 3)
      if (depth EQUAL 1)
        set (depth_options -qB)
      elseif (depth EQUAL 2)
        set (depth_options -C 500 -o 4)
      else ()
        set (depth_options -C 500 -o 4 -d)
      endif ()
      wsjt_add_wsprd_golden_test (
        test_wsprd_golden_150426_0918_d${depth}
        samples/WSPR/150426_0918.wav
        test/fixtures/wspr_150426_0918_d${depth}.expected.txt
        SIDE_FILES DIAL 14.0956 OPTIONS ${depth_options})
      if (TARGET wspr_test_audio)
        wsjt_add_wsprd_golden_test (
          test_wsprd_golden_generated_261116_0016_d${depth}
          261116_0016.wav
          test/fixtures/wspr_generated_261116_0016_d${depth}.expected.txt
          SIDE_FILES DIAL 14.0956 OPTIONS ${depth_options}
          GENERATE 4 "PJ4/W9XYZ 23" 1500 -29 1
          SHA256 d43d243f65b7cafefaa3be5f6da3bd0310f8e959fc7c8e76cc8455cdc204d824)
      endif ()
    endforeach ()
  # Source archives omit samples/ (export-ignore), so decoder tests need a checkout.
  elseif (EXISTS "${CMAKE_SOURCE_DIR}/samples")
    set (jt9_smoke_work_dir
      "${CMAKE_BINARY_DIR}/Testing/Smoke/test_jt9_ft8_callback_smoke")
    file (MAKE_DIRECTORY "${jt9_smoke_work_dir}")
    add_test (NAME test_jt9_ft8_callback_smoke
      COMMAND ${CMAKE_COMMAND}
        -DJT9=$<TARGET_FILE:jt9>
        -DSAMPLE=${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav
        -DEXPECTED_MESSAGE=CQ\ F5RXL\ IN94
        -DWORK_DIR=${jt9_smoke_work_dir}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_SOURCE_DIR}/tests/integration/jt9/smoke_decoder_callback.cmake)
    set_tests_properties (test_jt9_ft8_callback_smoke PROPERTIES
      LABELS "decoder;ft8;integration"
      TIMEOUT 120)
  endif ()

  if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set (WSJT_READELF "${CMAKE_READELF}")
    if (NOT WSJT_READELF)
      find_program (WSJT_READELF NAMES readelf llvm-readelf)
    endif ()
    if (NOT WSJT_READELF)
      message (FATAL_ERROR
        "readelf is required to verify that jt9 has a non-executable stack")
    endif ()
    add_test (NAME test_jt9_non_executable_stack
      COMMAND ${CMAKE_COMMAND}
        -DREADELF=${WSJT_READELF}
        -DEXECUTABLE=$<TARGET_FILE:jt9>
        -P ${CMAKE_SOURCE_DIR}/tests/integration/jt9/verify_elf_stack.cmake)
    set_tests_properties (test_jt9_non_executable_stack PROPERTIES
      LABELS "build;elf;security"
      TIMEOUT 30)
  endif ()
endif ()

if (WSJT_BUILD_FORTRAN_OPENMP)
  wsjt_link_fortran_openmp (jt9)
  target_link_libraries (jt9 PRIVATE wsjt_cxx)
  if (WIN32)
    set_property (TARGET jt9 APPEND_STRING PROPERTY
      LINK_FLAGS " -Wl,--stack,16777216")
  endif ()
else ()
  target_link_libraries (jt9 PRIVATE wsjt_fort wsjt_cxx)
endif ()

# Build wsjt-codec with shared-memory worker mode disabled.
generate_version_info (wsjt_codec_VERSION_RESOURCES
  NAME wsjt-codec
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "wsjt-codec - WSJT-X Qt-free stream codec"
  )
add_executable (wsjt-codec ${wsjt_codec_FSRCS} ${wsjt_codec_VERSION_RESOURCES})
target_compile_definitions (wsjt-codec PRIVATE JT9_PROGRAM_NAME=\"wsjt-codec\")
# wsjt-codec shares jt9's Fortran module directory (fortran_modules_omp) so it
# can READ the modules emitted by wsjt_fort_omp (streaming_emit, etc.). Of its
# own sources only streaming_decode.f90, streaming_jtty_review.f90 and
# streaming_wspr.f90 are modules, names no library module has, so sharing the
# dir is collision-free.
if (WSJT_BUILD_FORTRAN_OPENMP)
  wsjt_link_fortran_openmp (wsjt-codec)
  if (WIN32)
    set_property (TARGET wsjt-codec APPEND_STRING PROPERTY
      LINK_FLAGS " -Wl,--stack,16777216")
  endif ()
  target_link_libraries (wsjt-codec PRIVATE wsjt_cxx)
else ()
  target_link_libraries (wsjt-codec PRIVATE wsjt_fort wsjt_cxx)
endif ()
# lib/stream_stdin.c reads stdin on its own thread.
find_package (Threads REQUIRED)
target_link_libraries (wsjt-codec PRIVATE Threads::Threads)
# WSPR decodes through wsprd_decode (lib/wsprd/wsprd_decode.h), over the
# decoder the Fortran archive holds (wsjt_wspr).
target_link_libraries (wsjt-codec PRIVATE wsprd_decode)

if (WSJT_ENABLE_TESTS AND (APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
  if (APPLE)
    find_program (WSJT_OTOOL NAMES otool)
    set (wsjt_library_lister "${WSJT_OTOOL}")
  else ()
    set (wsjt_library_lister "${WSJT_READELF}")
  endif ()
  if (NOT wsjt_library_lister)
    message (FATAL_ERROR "otool or readelf is required to verify the libraries programs load")
  endif ()
  foreach (program wsjt-codec ft4sim)
    if (TARGET ${program})
      add_test (NAME test_${program}_loads_only_used_libraries
        COMMAND ${CMAKE_COMMAND}
          -DLISTER=${wsjt_library_lister}
          -DEXECUTABLE=$<TARGET_FILE:${program}>
          -P ${CMAKE_SOURCE_DIR}/tests/integration/jt9/verify_loaded_libraries.cmake)
      set_tests_properties (test_${program}_loads_only_used_libraries PROPERTIES
        LABELS "build;linking"
        TIMEOUT 30)
    endif ()
  endforeach ()
endif ()

find_package (Portaudio REQUIRED)
add_subdirectory (map65)
if (TARGET map65)
  wsjt_enable_qt_automoc (map65)
endif ()

if (NOT WSJT_SKIP_QMAP)
  add_subdirectory (qmap)
endif ()
if (TARGET qmap)
  wsjt_enable_qt_automoc (qmap)
endif ()

# build the main application
generate_version_info (wsjtx_VERSION_RESOURCES
  NAME wsjtx
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "WSJT-X"
  )

# Embed a Windows application manifest declaring per-monitor V2 DPI
# awareness. Without it, Windows treats wsjtx.exe as DPI-unaware and
# applies legacy bitmap-stretching scaling on high-DPI displays —
# fonts/widgets appear larger than locally-built (MSVC) executables
# which auto-embed a manifest. Resource ID 1, type RT_MANIFEST (24).
set (wsjtx_PLATFORM_RESOURCES)
if (WIN32)
  set (WSJTX_MANIFEST_PATH "${CMAKE_CURRENT_SOURCE_DIR}/wsjtx.exe.manifest")
  configure_file (
    "${CMAKE_CURRENT_SOURCE_DIR}/CMake/Modules/wsjtx-manifest.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/wsjtx-manifest.rc"
    @ONLY
    )
  list (APPEND wsjtx_PLATFORM_RESOURCES
    "${CMAKE_CURRENT_BINARY_DIR}/wsjtx-manifest.rc")
endif (WIN32)

add_executable (wsjtx MACOSX_BUNDLE
  ${wsjtx_CXXSRCS}
  ${wsjtx_GENUISRCS}
  ${WSJTX_ICON_FILE}
  ${wsjtx_RESOURCES_RCC}
  ${wsjtx_VERSION_RESOURCES}
  ${wsjtx_PLATFORM_RESOURCES}
  ${wsjtx_BUNDLE_DATA_FILES}
  )

add_dependencies (wsjtx jt9 wsprd)
wsjt_qt_link_gui_entrypoint (wsjtx)
wsjt_enable_qt_automoc (wsjtx)
target_sources (wsjtx PRIVATE widgets/mainwindow_qso.cpp)

if (WSJT_ENABLE_TESTS)
  add_executable (wsjtx_gui_test_launcher tests/integration/gui_test_launcher.cpp)
  target_link_libraries (wsjtx_gui_test_launcher PRIVATE ${WSJT_QT_PACKAGE}::Core)
  add_dependencies (wsjtx wsjtx_gui_test_launcher)
  function (wsjt_gui_test name timeout)
    math (EXPR deadline "${timeout} - 4")
    add_test (NAME ${name} COMMAND wsjtx_gui_test_launcher "${name}" "${deadline}" ${ARGN})
    set_tests_properties (${name} PROPERTIES TIMEOUT ${timeout})
  endfunction ()

  target_sources (wsjtx PRIVATE widgets/mainwindow_qso_test.cpp widgets/mainwindow_fox_hound_test.cpp
    WaitFeaturesApplicationTestController.cpp
    OperatingBandApplicationTestController.cpp)
  target_compile_definitions (wsjtx PRIVATE WSJT_ENABLE_LIVE_AUDIO_TEST=1)
  target_sources (wsjtx PRIVATE tests/integration/companion_panels.cpp)
  add_test (NAME test_wsjtx_companion_panels
    COMMAND $<TARGET_FILE:wsjtx> --test-mode --startup-smoke-test --rig-name CTEST-COMPANIONS)
  set_tests_properties (test_wsjtx_companion_panels PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_COMPANION_PANELS_TEST=1;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_companion_panels"
    LABELS "gui;integration" TIMEOUT 45)
  target_sources (wsjtx PRIVATE tests/integration/contest_log/reopen.cpp)
  add_test (NAME test_wsjtx_contest_log_reopen
    COMMAND $<TARGET_FILE:wsjtx> --contest-log-test --rig-name CTEST-CONTEST-LOG)
  set_tests_properties (test_wsjtx_contest_log_reopen PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_contest_log"
    LABELS "gui;integration" TIMEOUT 45)
  if (WSJT_ENABLE_UPDATE_CHECK)
    target_sources (wsjtx PRIVATE tests/integration/update_check/preferences.cpp)
    add_test (NAME test_wsjtx_update_preferences
      COMMAND $<TARGET_FILE:wsjtx> --update-check-test --rig-name CTEST-UPDATE)
    set_tests_properties (test_wsjtx_update_preferences PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_update"
      LABELS "gui;network;integration" TIMEOUT 45)
  endif ()
  add_test (NAME test_wsjtx_best_sp
    COMMAND $<TARGET_FILE:wsjtx> --best-sp-test --rig-name CTEST-BEST-SP)
  set_tests_properties (test_wsjtx_best_sp PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_best_sp"
    LABELS "gui;ft4;integration"
    PROCESSORS 1
    TIMEOUT 30)
  add_test (NAME test_wsjtx_decode_rules_recovery
    COMMAND $<TARGET_FILE:wsjtx> --best-sp-test --rig-name CTEST-DECODE-RULES-RECOVERY)
  set_tests_properties (test_wsjtx_decode_rules_recovery PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_decode_rules_recovery;WSJT_TEST_DECODE_RULES_RECOVERY=1"
    LABELS "gui;integration"
    PROCESSORS 1
    TIMEOUT 30)
  add_test (NAME test_wsjtx_wait_features
    COMMAND $<TARGET_FILE:wsjtx> --wait-features-test --rig-name CTEST-WAIT-FEATURES)
  set_tests_properties (test_wsjtx_wait_features PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_wait_features"
    LABELS "gui;qso;integration"
    PROCESSORS 1
    TIMEOUT 90)
  add_test (NAME test_wsjtx_wspr_recording
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-WSPR-RECORDING)
  set_tests_properties (test_wsjtx_wspr_recording PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_wspr_recording;WSJT_WSPR_RECORDING_TEST=1"
    LABELS "gui;audio;integration"
    TIMEOUT 45)
  add_test (NAME test_wsjtx_operating_band
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND)
  set_tests_properties (test_wsjtx_operating_band PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band"
    LABELS "gui;frequency-control;integration"
    PROCESSORS 1
    TIMEOUT 120)
  # A real rigctld gives the application a non-dummy radio, so "Monitor returns
  # to last used frequency" can be off (the dummy radio forces it on).
  find_program (WSJT_RIGCTLD_EXECUTABLE NAMES rigctld
    HINTS ${CMAKE_PREFIX_PATH} ${Hamlib_ROOT} ENV HAMLIB_ROOT PATH_SUFFIXES bin)
  if (WSJT_RIGCTLD_EXECUTABLE)
    add_test (NAME test_wsjtx_operating_band_doppler
      COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-DOPPLER)
    set_tests_properties (test_wsjtx_operating_band_doppler PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_doppler;WSJT_OPERATING_BAND_DOPPLER=1;WSJT_RIGCTLD_EXECUTABLE=${WSJT_RIGCTLD_EXECUTABLE}"
      LABELS "gui;frequency-control;integration"
      TIMEOUT 45)
    add_test (NAME test_wsjtx_operating_band_doppler_no_split
      COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-DOPPLER-NO-SPLIT)
    set_tests_properties (test_wsjtx_operating_band_doppler_no_split PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_doppler_no_split;WSJT_OPERATING_BAND_DOPPLER=no-split;WSJT_RIGCTLD_EXECUTABLE=${WSJT_RIGCTLD_EXECUTABLE}"
      LABELS "gui;frequency-control;integration"
      TIMEOUT 45)
    add_test (NAME test_wsjtx_operating_band_echo_startup_no_restore
      COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-ECHO-NORESTORE)
    set_tests_properties (test_wsjtx_operating_band_echo_startup_no_restore PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_echo_startup_no_restore;WSJT_OPERATING_BAND_START_ECHO=1;WSJT_OPERATING_BAND_ECHO_NO_RESTORE=1;WSJT_RIGCTLD_EXECUTABLE=${WSJT_RIGCTLD_EXECUTABLE}"
      LABELS "gui;frequency-control;integration"
      PROCESSORS 1
      TIMEOUT 30)
    # The saved dial is outside the radio's reported range: it must not be sent
    # (a refusal closes rig control), and later requests must still work.
    add_test (NAME test_wsjtx_operating_band_unreachable_saved_dial
      COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND-UNREACHABLE)
    set_tests_properties (test_wsjtx_operating_band_unreachable_saved_dial PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_unreachable_saved_dial;WSJT_OPERATING_BAND_UNREACHABLE_DIAL_PROBE=1;WSJT_RIGCTLD_EXECUTABLE=${WSJT_RIGCTLD_EXECUTABLE}"
      LABELS "gui;frequency-control;integration"
      PROCESSORS 1
      TIMEOUT 30)
    # Editing the station (transverter) offset for the dial in use: the dial
    # stays and the radio's own frequency must move by the difference. Asked of
    # the radio itself, in FT8 with Monitor on and in Echo with Monitor off.
    foreach (offset_mode FT8 Echo)
      string (TOLOWER ${offset_mode} offset_mode_lc)
      add_test (NAME test_wsjtx_operating_band_offset_change_${offset_mode_lc}
        COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND-OFFSET-${offset_mode})
      set_tests_properties (test_wsjtx_operating_band_offset_change_${offset_mode_lc} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_offset_change_${offset_mode_lc};WSJT_OPERATING_BAND_START_TRANSVERTER=1;WSJT_OPERATING_BAND_START_OFF_TABLE=1;WSJT_OPERATING_BAND_OFFSET_CHANGE=1;WSJT_OPERATING_BAND_TRANSVERTER_MODE=${offset_mode};WSJT_RIGCTLD_EXECUTABLE=${WSJT_RIGCTLD_EXECUTABLE}"
        LABELS "gui;frequency-control;integration"
        PROCESSORS 1
        TIMEOUT 40)
    endforeach ()
  endif ()
  add_test (NAME test_wsjtx_operating_band_echo_startup
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND-ECHO)
  set_tests_properties (test_wsjtx_operating_band_echo_startup PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_echo_startup;WSJT_OPERATING_BAND_START_ECHO=1"
    LABELS "gui;frequency-control;integration"
    PROCESSORS 1
    TIMEOUT 30)
  add_test (NAME test_wsjtx_echo_tune
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-ECHO-TUNE)
  set_tests_properties (test_wsjtx_echo_tune PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_echo_tune;WSJT_ECHO_TUNE_TEST=1"
    LABELS "gui;audio;integration"
    PROCESSORS 1
    TIMEOUT 60)
  add_test (NAME test_wsjtx_echo_measurements
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-ECHO-RX)
  set_tests_properties (test_wsjtx_echo_measurements PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_echo_measurements;WSJT_ECHO_MEASUREMENT_TEST=1"
    LABELS "gui;audio;integration"
    TIMEOUT 60)
  if (WSJT_ENABLE_TSAN)
    set_property (TEST test_wsjtx_operating_band test_wsjtx_echo_tune test_wsjtx_echo_measurements APPEND PROPERTY ENVIRONMENT
      "TSAN_OPTIONS=${wsjt_tsan_fortran_options}")
  endif ()
  add_test (NAME test_wsjtx_operating_band_unavailable_mode_startup
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-UNAVAILABLE-MODE)
  set_tests_properties (test_wsjtx_operating_band_unavailable_mode_startup PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_unavailable_mode_startup;WSJT_OPERATING_BAND_START_UNAVAILABLE_MODE=1"
    LABELS "gui;frequency-control;integration"
    PROCESSORS 1
    TIMEOUT 30)
  add_test (NAME test_wsjtx_operating_band_transverter_startup
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND-XVTR)
  set_tests_properties (test_wsjtx_operating_band_transverter_startup PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_transverter_startup;WSJT_OPERATING_BAND_START_TRANSVERTER=1"
    LABELS "gui;frequency-control;integration"
    PROCESSORS 1
    TIMEOUT 30)
  add_test (NAME test_wsjtx_operating_band_transverter_startup_off_table
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND-XVTR-OFF)
  set_tests_properties (test_wsjtx_operating_band_transverter_startup_off_table PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_transverter_startup_off_table;WSJT_OPERATING_BAND_START_TRANSVERTER=1;WSJT_OPERATING_BAND_START_OFF_TABLE=1"
    LABELS "gui;frequency-control;integration"
    PROCESSORS 1
    TIMEOUT 30)
  add_test (NAME test_wsjtx_operating_band_transverter_startup_echo
    COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-OPERATING-BAND-XVTR-ECHO)
  set_tests_properties (test_wsjtx_operating_band_transverter_startup_echo PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_operating_band_transverter_startup_echo;WSJT_OPERATING_BAND_START_TRANSVERTER=1;WSJT_OPERATING_BAND_START_OFF_TABLE=1;WSJT_OPERATING_BAND_TRANSVERTER_MODE=Echo"
    LABELS "gui;frequency-control;integration"
    PROCESSORS 1
    TIMEOUT 30)
  foreach (mode IN ITEMS FT8 FST4W)
    string (TOLOWER "${mode}" mode_suffix)
    set (test_name "test_wsjtx_operating_band_rx_offsets_${mode_suffix}")
    add_test (NAME ${test_name}
      COMMAND $<TARGET_FILE:wsjtx> --operating-band-test --rig-name CTEST-RX-OFFSETS-${mode})
    set_tests_properties (${test_name} PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-${test_name};WSJT_OPERATING_BAND_RX_OFFSET_MODE=${mode}"
      LABELS "gui;frequency-control;integration"
      PROCESSORS 1
      TIMEOUT 30)
  endforeach ()
endif ()

if (APPLE)
  add_custom_command(
      TARGET wsjtx
      POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different 
      "${CMAKE_BINARY_DIR}/jt9"
      "$<TARGET_FILE_DIR:wsjtx>"
      COMMENT "Copying $<TARGET_FILE_DIR:jt9> into the Contents/MacOS/ directory"
  )
endif (APPLE)

if (WSJT_CREATE_WINMAIN)
  set_target_properties (wsjtx PROPERTIES WIN32_EXECUTABLE ON)
endif (WSJT_CREATE_WINMAIN)

set_target_properties (wsjtx PROPERTIES
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Darwin/Info.plist.in"
  MACOSX_BUNDLE_INFO_STRING "${PROJECT_DESCRIPTION}"
  MACOSX_BUNDLE_ICON_FILE "${WSJTX_ICON_FILE}"
  MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}
  MACOSX_BUNDLE_SHORT_VERSION_STRING "v${wsjtx_VERSION}"
  MACOSX_BUNDLE_LONG_VERSION_STRING "Version ${wsjtx_VERSION}"
  MACOSX_BUNDLE_BUNDLE_NAME "${PROJECT_BUNDLE_NAME}"
  MACOSX_BUNDLE_BUNDLE_EXECUTABLE_NAME "${PROJECT_NAME}"
  MACOSX_BUNDLE_COPYRIGHT "${PROJECT_COPYRIGHT}"
  MACOSX_BUNDLE_GUI_IDENTIFIER "org.k1jt.wsjtx"
  )

target_include_directories (wsjtx PRIVATE ${FFTW3_INCLUDE_DIRS})
# Static Qt consumers must precede the selected Fortran archive.
target_link_libraries (wsjtx PRIVATE ads::${WSJT_QT_ADS_PACKAGE} ${WSJT_QT_PACKAGE}::SerialPort ${WSJT_QT_PACKAGE}::Network wsjt_cxx wsjt_qt wsjt_qtmm ${FFTW3_LIBRARIES} ${LIBM_LIBRARIES})
# On macOS the app links the non-OpenMP variant while jt9 carries the GNU
# OpenMP runtime separately; this keeps Apple Clang libomp out of the bundle.
if ((NOT WSJT_BUILD_FORTRAN_OPENMP) OR APPLE)
  target_link_libraries (wsjtx PRIVATE wsjt_fort)
else ()
  wsjt_link_fortran_openmp (wsjtx)
  if (WIN32)
    set_property (TARGET wsjtx APPEND_STRING PROPERTY
      LINK_FLAGS " -Wl,--stack,0x1000000,--heap,0x20000000")
  endif ()
endif ()

if (WSJT_ENABLE_TSAN)
  target_compile_definitions (wsjtx PRIVATE WSJT_TSAN_TEST_PROFILE)
endif ()

# Let Qt select permission plugins from the app's Info.plist.
if (APPLE AND WSJTX_QT_MAJOR STREQUAL "6")
  qt6_finalize_target (wsjtx)
endif ()

if (APPLE AND WSJT_ENABLE_TESTS)
  add_subdirectory (tests/macos)
endif ()

if (WSJT_ENABLE_TESTS AND NOT WIN32)
  foreach (startup_scenario IN ITEMS default mmtty_port_only mmtty_ft8 mmtty_ft4 mmtty_jtty)
    set (startup_test test_wsjtx_startup)
    set (startup_arguments)
    if (NOT startup_scenario STREQUAL "default")
      set (startup_test "test_wsjtx_startup_${startup_scenario}")
      # Port zero exercises command-line locking without opening an MMTTY connection.
      list (APPEND startup_arguments --n1mm-tcp-port 0)
      if (NOT startup_scenario STREQUAL "mmtty_port_only")
        string (REPLACE "mmtty_" "" startup_mode "${startup_scenario}")
        list (APPEND startup_arguments --mode "${startup_mode}")
      endif ()
    endif ()
    set (wsjtx_startup_test_root
      "${CMAKE_BINARY_DIR}/Testing/Startup/${startup_test}")
    file (MAKE_DIRECTORY
      "${wsjtx_startup_test_root}/config"
      "${wsjtx_startup_test_root}/data"
      "${wsjtx_startup_test_root}/cache"
      "${wsjtx_startup_test_root}/tmp")
    set (wsjtx_startup_test_environment
      "XDG_CONFIG_HOME=${wsjtx_startup_test_root}/config"
      "XDG_DATA_HOME=${wsjtx_startup_test_root}/data"
      "XDG_CACHE_HOME=${wsjtx_startup_test_root}/cache"
      "WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-${startup_test}")
    if (NOT APPLE)
      list (APPEND wsjtx_startup_test_environment
        "TMPDIR=${wsjtx_startup_test_root}/tmp")
    endif ()
    if (APPLE)
      add_test (
        NAME ${startup_test}
        COMMAND /bin/bash "${CMAKE_SOURCE_DIR}/test/run-wsjtx-startup-macos.sh"
          "${CMAKE_BINARY_DIR}/startup-smoke-diagnostics/${startup_test}"
          "$<TARGET_FILE:wsjtx>" --startup-smoke-test --rig-name "CTEST-${startup_scenario}"
          ${startup_arguments}
      )
      set (wsjtx_startup_test_timeout 45)
    else ()
      add_test (
        NAME ${startup_test}
        COMMAND $<TARGET_FILE:wsjtx> --startup-smoke-test --rig-name "CTEST-${startup_scenario}"
          ${startup_arguments}
      )
      set (wsjtx_startup_test_timeout 20)
    endif ()
    if (WSJT_ENABLE_TSAN)
      list (APPEND wsjtx_startup_test_environment "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
    endif ()
    set_tests_properties (${startup_test} PROPERTIES
      ENVIRONMENT "${wsjtx_startup_test_environment}"
      PROCESSORS 1
      TIMEOUT ${wsjtx_startup_test_timeout}
    )
  endforeach ()
endif ()

if (WSJT_ENABLE_TESTS AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
  add_test (NAME test_q65_submode_startup
    COMMAND ${CMAKE_COMMAND}
      -DAPPLICATION=$<TARGET_FILE:wsjtx>
      -DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/Q65Submode
      -P ${CMAKE_SOURCE_DIR}/tests/integration/q65/test_submode_startup.cmake)
  set_tests_properties (test_q65_submode_startup PROPERTIES TIMEOUT 30)
  if (WSJT_ENABLE_TSAN)
    set_tests_properties (test_q65_submode_startup PROPERTIES
      ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
  endif ()
endif ()

if (WSJT_ENABLE_TESTS AND WSJT_ENABLE_GUI_SMOKE_TESTS)
  add_test (NAME test_wsjtx_fox_hound_exchange
    COMMAND $<TARGET_FILE:wsjtx> --fox-hound-exchange-test fox --rig-name CTEST-FOX)
  set_tests_properties (test_wsjtx_fox_hound_exchange PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    LABELS "gui;qso;ft8;integration" PROCESSORS 3 TIMEOUT 90)

  foreach (profile IN ITEMS automatic prompt disabled automatic-keep prompt-keep disabled-keep
      automatic-keep-call automatic-keep-grid)
    set (qso_test_root "${CMAKE_BINARY_DIR}/Testing/QsoCompletion/${profile}")
    file (MAKE_DIRECTORY
      "${qso_test_root}/config" "${qso_test_root}/data"
      "${qso_test_root}/cache" "${qso_test_root}/tmp")
    set (qso_test_environment
      "XDG_CONFIG_HOME=${qso_test_root}/config"
      "XDG_DATA_HOME=${qso_test_root}/data"
      "XDG_CACHE_HOME=${qso_test_root}/cache"
      "QT_QPA_PLATFORM=offscreen"
      "WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-qso-completion-${profile}")
    if (NOT APPLE)
      list (APPEND qso_test_environment "TMPDIR=${qso_test_root}/tmp")
    endif ()
    if (WSJT_ENABLE_TSAN)
      list (APPEND qso_test_environment "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
    endif ()
    add_test (NAME test_wsjtx_qso_completion_${profile}
      COMMAND $<TARGET_FILE:wsjtx> --test-mode --qso-completion-test ${profile}
        --rig-name CTEST-QSO-COMPLETION-${profile})
    set_tests_properties (test_wsjtx_qso_completion_${profile} PROPERTIES
      ENVIRONMENT "${qso_test_environment}" LABELS "gui;qso;integration"
      PROCESSORS 1 TIMEOUT 30)
  endforeach ()
endif ()

# Windows shows message boxes instead; the macOS bundle is not covered here.
if (WSJT_ENABLE_TESTS AND NOT WIN32 AND NOT APPLE)
  set (wsjtx_cli_help_test_root "${CMAKE_BINARY_DIR}/Testing/Startup/test_wsjtx_cli_help")
  file (MAKE_DIRECTORY
    "${wsjtx_cli_help_test_root}/config"
    "${wsjtx_cli_help_test_root}/data"
    "${wsjtx_cli_help_test_root}/cache"
    "${wsjtx_cli_help_test_root}/tmp")
  set (wsjtx_cli_help_test_environment
    "QT_QPA_PLATFORM=offscreen"
    "XDG_CONFIG_HOME=${wsjtx_cli_help_test_root}/config"
    "XDG_DATA_HOME=${wsjtx_cli_help_test_root}/data"
    "XDG_CACHE_HOME=${wsjtx_cli_help_test_root}/cache"
    "TMPDIR=${wsjtx_cli_help_test_root}/tmp"
    "WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_cli_help")
  if (WSJT_ENABLE_TSAN)
    list (APPEND wsjtx_cli_help_test_environment "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
  endif ()
  add_test (
    NAME test_wsjtx_cli_help
    COMMAND ${CMAKE_COMMAND} -DWSJTX=$<TARGET_FILE:wsjtx>
      -P "${CMAKE_SOURCE_DIR}/test/wsjtx-cli-help.cmake"
  )
  set_tests_properties (test_wsjtx_cli_help PROPERTIES
    ENVIRONMENT "${wsjtx_cli_help_test_environment}"
    PROCESSORS 1
    TIMEOUT 90
  )
endif ()

if (WSJT_ENABLE_TESTS AND WSJT_ENABLE_GUI_SMOKE_TESTS
    AND WSJT_BUILD_FORTRAN_OPENMP
    AND (APPLE OR
      (CMAKE_SYSTEM_NAME STREQUAL "Linux"
        AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")))

  # Keep GUI concurrency within the macOS CI pool's three-instance capacity.

  foreach (ft8_scenario IN ITEMS ownership two_stage three_stage)
    if (NOT ft8_scenario STREQUAL "ownership"
        AND (WSJT_ENABLE_ASAN_UBSAN OR WSJT_ENABLE_TSAN))
      continue ()
    endif ()
    set (ft8_scheduling_arguments)
    set (ft8_expected "ft8_210703_133430_mtd.expected.txt")
    set (ft8_test test_wsjtx_live_audio_ft8)
    if (NOT ft8_scenario STREQUAL "ownership")
      set (ft8_test "test_wsjtx_live_audio_ft8_${ft8_scenario}")
      set (ft8_expected "ft8_210703_133430_live.expected.txt")
      if (ft8_scenario STREQUAL "two_stage")
        set (ft8_scheduling_arguments --live-audio-ft8-stages 2)
      else ()
        set (ft8_scheduling_arguments --live-audio-ft8-stages 3)
      endif ()
    endif ()
    set (wsjtx_live_audio_test_root
      "${CMAKE_BINARY_DIR}/Testing/LiveAudio/${ft8_test}")
    file (MAKE_DIRECTORY
      "${wsjtx_live_audio_test_root}/config"
      "${wsjtx_live_audio_test_root}/data"
      "${wsjtx_live_audio_test_root}/cache"
      "${wsjtx_live_audio_test_root}/tmp")
    set (wsjtx_live_audio_test_environment
      "XDG_CONFIG_HOME=${wsjtx_live_audio_test_root}/config"
      "XDG_DATA_HOME=${wsjtx_live_audio_test_root}/data"
      "XDG_CACHE_HOME=${wsjtx_live_audio_test_root}/cache"
      "WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-${ft8_test}")
    if (NOT APPLE)
      list (APPEND wsjtx_live_audio_test_environment
        "TMPDIR=${wsjtx_live_audio_test_root}/tmp")
    endif ()
    if (WSJT_ENABLE_TSAN)
      list (APPEND wsjtx_live_audio_test_environment
        "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
    endif ()
    add_test (
      NAME ${ft8_test}
      COMMAND $<TARGET_FILE:wsjtx>
        --live-audio-test
        "${CMAKE_SOURCE_DIR}/samples/FT8/210703_133430.wav"
        --live-audio-expected
        "${CMAKE_SOURCE_DIR}/test/fixtures/${ft8_expected}"
        --live-audio-data-dir
        "${CMAKE_SOURCE_DIR}"
        ${ft8_scheduling_arguments}
        --rig-name "CTEST-FT8-${ft8_scenario}")
    set_tests_properties (${ft8_test} PROPERTIES
      COST 25
      ENVIRONMENT "${wsjtx_live_audio_test_environment}"
      LABELS "gui;audio;decoder;integration"
      PROCESSORS 1
      TIMEOUT 120)
  endforeach ()

  set (wsjtx_receive_handoff_test_root
    "${CMAKE_BINARY_DIR}/Testing/LiveAudio/test_wsjtx_receive_handoff")
  file (MAKE_DIRECTORY
    "${wsjtx_receive_handoff_test_root}/config"
    "${wsjtx_receive_handoff_test_root}/data"
    "${wsjtx_receive_handoff_test_root}/cache"
    "${wsjtx_receive_handoff_test_root}/tmp")
  set (wsjtx_receive_handoff_test_environment
    "XDG_CONFIG_HOME=${wsjtx_receive_handoff_test_root}/config"
    "XDG_DATA_HOME=${wsjtx_receive_handoff_test_root}/data"
    "XDG_CACHE_HOME=${wsjtx_receive_handoff_test_root}/cache"
    "WSJT_QMAP_SHARED_MEMORY_KEY=mem_qmap-test_wsjtx_receive_handoff")
  if (NOT APPLE)
    list (APPEND wsjtx_receive_handoff_test_environment
      "TMPDIR=${wsjtx_receive_handoff_test_root}/tmp")
  endif ()
  if (WSJT_ENABLE_TSAN)
    list (APPEND wsjtx_receive_handoff_test_environment
      "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
  endif ()
  add_test (
    NAME test_wsjtx_receive_handoff
    COMMAND $<TARGET_FILE:wsjtx>
      --receive-handoff-test
      --rig-name CTEST-RECEIVE-HANDOFF)
  set_tests_properties (test_wsjtx_receive_handoff PROPERTIES
    ENVIRONMENT "${wsjtx_receive_handoff_test_environment}"
    LABELS "gui;audio;integration;receive-handoff"
    PROCESSORS 1
    TIMEOUT 30)
  set (wsjtx_ft8_tx_loopback_test_root
    "${CMAKE_BINARY_DIR}/Testing/LiveAudio/test_wsjtx_ft8_tx_loopback")
  add_test (
    NAME test_wsjtx_ft8_tx_loopback
    COMMAND ${CMAKE_COMMAND}
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DWORK_DIR=${wsjtx_ft8_tx_loopback_test_root}"
      "-DEXPECTED=${CMAKE_SOURCE_DIR}/tests/integration/ft8/tx_loopback.expected.txt"
      "-DDATA_DIR=${CMAKE_SOURCE_DIR}"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/ft8/run_tx_loopback.cmake)
  set_tests_properties (test_wsjtx_ft8_tx_loopback PROPERTIES
    COST 43
    LABELS "gui;audio;decoder;ft8;integration"
    PROCESSORS 2
    TIMEOUT 150)
  if (WSJT_ENABLE_TSAN)
    set_tests_properties (
      test_wsjtx_ft8_tx_loopback
      PROPERTIES ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
  endif ()
endif ()

if (WSJT_ENABLE_TESTS AND WSJT_ENABLE_GUI_SMOKE_TESTS
    AND WSJT_BUILD_FORTRAN_OPENMP
    AND (APPLE OR WIN32 OR
      (CMAKE_SYSTEM_NAME STREQUAL "Linux"
        AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")))
  add_dependencies (wsjtx sjtty)

  add_test (
    NAME test_wsjtx_jt9_wav
    COMMAND ${CMAKE_COMMAND}
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DSAMPLE=${CMAKE_SOURCE_DIR}/samples/JT9/130418_1742.wav"
      "-DEXPECTED_MESSAGE=JA1KAU PD0JAC -23"
      "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/Jt9Wav"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/decoder_engine/run_wav_gui.cmake)
  set_tests_properties (test_wsjtx_jt9_wav PROPERTIES
    LABELS "gui;decoder;jt9;integration"
    PROCESSORS 1
    TIMEOUT 90)
  add_test (
    NAME test_wsjtx_jt4_wav
    COMMAND ${CMAKE_COMMAND}
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DMODE=JT4"
      "-DSAMPLE=${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/jt4-engine.wav"
      "-DEXPECTED_MESSAGE=K1ABC W9XYZ FN42"
      "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/Jt4Wav"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/decoder_engine/run_wav_gui.cmake)
  set_tests_properties (test_wsjtx_jt4_wav PROPERTIES
    FIXTURES_REQUIRED jt4_engine_wav
    LABELS "gui;decoder;jt4;integration"
    PROCESSORS 1
    TIMEOUT 90)
  add_test (
    NAME test_wsjtx_jt65_wav
    COMMAND ${CMAKE_COMMAND}
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DMODE=JT65"
      "-DSAMPLE=${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/jt65-engine.wav"
      "-DEXPECTED_MESSAGE=K1ABC W9XYZ FN42"
      "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/Jt65Wav"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/decoder_engine/run_wav_gui.cmake)
  set_tests_properties (test_wsjtx_jt65_wav PROPERTIES
    FIXTURES_REQUIRED jt65_engine_wav
    LABELS "gui;decoder;jt65;integration"
    PROCESSORS 1
    TIMEOUT 90)
  add_test (
    NAME test_wsjtx_q65_wav
    COMMAND ${CMAKE_COMMAND}
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DMODE=Q65"
      "-DSAMPLE=${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/261003_001500.wav"
      "-DEXPECTED_MESSAGE=K1ABC W9XYZ FN42"
      "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/Q65Wav"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/decoder_engine/run_wav_gui.cmake)
  set_tests_properties (test_wsjtx_q65_wav PROPERTIES
    FIXTURES_REQUIRED q65_engine_60s_wav
    LABELS "gui;decoder;q65;integration"
    PROCESSORS 1
    TIMEOUT 90)
  foreach (fst4_mode FST4 FST4W)
    string (TOLOWER "${fst4_mode}" fst4_mode_lower)
    if (fst4_mode STREQUAL "FST4")
      set (fst4_message "K1ABC W9XYZ FN42")
    else ()
      set (fst4_message "K1ABC FN42 37")
    endif ()
    add_test (
      NAME test_wsjtx_${fst4_mode_lower}_wav
      COMMAND ${CMAKE_COMMAND}
        "-DWSJTX=$<TARGET_FILE:wsjtx>"
        "-DMODE=${fst4_mode}"
        "-DSAMPLE=${CMAKE_BINARY_DIR}/tests/unit/decoder_engine/${fst4_mode_lower}-engine.wav"
        "-DEXPECTED_MESSAGE=${fst4_message}"
        "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/${fst4_mode}Wav"
        -P ${CMAKE_SOURCE_DIR}/tests/integration/decoder_engine/run_wav_gui.cmake)
    set_tests_properties (test_wsjtx_${fst4_mode_lower}_wav PROPERTIES
      FIXTURES_REQUIRED ${fst4_mode_lower}_engine_wav
      LABELS "gui;decoder;${fst4_mode_lower};integration"
      PROCESSORS 1
      TIMEOUT 390)
  endforeach ()
  if (WSJT_ENABLE_TSAN)
    set_tests_properties (test_wsjtx_jt4_wav test_wsjtx_jt9_wav test_wsjtx_jt65_wav test_wsjtx_q65_wav
      test_wsjtx_fst4_wav test_wsjtx_fst4w_wav PROPERTIES
      ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
  endif ()

  set (live_test "test_wsjtx_live_audio_jtty")
  set (loopback_test "test_wsjtx_jtty_tx_loopback")
  set (wsjtx_jtty_tests ${live_test} ${loopback_test})
  add_test (
    NAME ${live_test}
    COMMAND ${CMAKE_COMMAND}
      "-DSJTTY=$<TARGET_FILE:sjtty>"
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/LiveAudio/${live_test}"
      "-DTEST_ID=${live_test}"
      "-DAUDIO_SPEED=4"
      "-DEXPECTED=${CMAKE_SOURCE_DIR}/tests/integration/jtty/live_audio.expected.txt"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/jtty/run_live_audio.cmake)
  set_tests_properties (${live_test} PROPERTIES
    COST 21
    LABELS "gui;audio;jtty;integration;accelerated"
    PROCESSORS 1
    TIMEOUT 120)
  if (WIN32)
    set_tests_properties (${live_test} PROPERTIES TIMEOUT 210)
  endif ()

  add_test (
    NAME ${loopback_test}
    COMMAND ${CMAKE_COMMAND}
      "-DWSJTX=$<TARGET_FILE:wsjtx>"
      "-DWORK_DIR=${CMAKE_BINARY_DIR}/Testing/LiveAudio/${loopback_test}"
      "-DTEST_ID=${loopback_test}"
      "-DAUDIO_SPEED=4"
      "-DEXPECTED=${CMAKE_SOURCE_DIR}/tests/integration/jtty/tx_loopback.expected.txt"
      -P ${CMAKE_SOURCE_DIR}/tests/integration/jtty/run_tx_loopback.cmake)
  set_tests_properties (${loopback_test} PROPERTIES
    COST 37
    LABELS "gui;audio;jtty;integration;accelerated"
    PROCESSORS 1
    TIMEOUT 600)

  if (WSJT_ENABLE_TSAN)
    set_tests_properties (
      ${wsjtx_jtty_tests}
      PROPERTIES ENVIRONMENT "TSAN_OPTIONS=${wsjt_tsan_gui_options}")
  endif ()
endif ()

# These GUI tests read samples/, which source archives omit.
if (NOT EXISTS "${CMAKE_SOURCE_DIR}/samples")
  foreach (sample_test test_wsjtx_live_audio_ft8
      test_wsjtx_live_audio_ft8_two_stage test_wsjtx_live_audio_ft8_three_stage
      test_wsjtx_jt9_wav)
    if (TEST ${sample_test})
      set_tests_properties (${sample_test} PROPERTIES DISABLED TRUE)
    endif ()
  endforeach ()
endif ()

# make a library for WSJT-X UDP servers
# add_library (wsjtx_udp SHARED ${UDP_library_CXXSRCS})
add_library (wsjtx_udp-static STATIC ${UDP_library_CXXSRCS})
wsjt_enable_qt_automoc (wsjtx_udp-static)
#target_include_directories (wsjtx_udp
#  INTERFACE
#  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/wsjtx>
#  )
target_include_directories (wsjtx_udp-static
  INTERFACE
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/wsjtx>
  )
#set_target_properties (wsjtx_udp PROPERTIES
#  PUBLIC_HEADER "${UDP_library_HEADERS}"
#  )
set_target_properties (wsjtx_udp-static PROPERTIES
  OUTPUT_NAME wsjtx_udp
  )
target_compile_definitions (wsjtx_udp-static PUBLIC UDP_STATIC_DEFINE)
target_link_libraries (wsjtx_udp-static ${WSJT_QT_PACKAGE}::Network ${WSJT_QT_PACKAGE}::Gui)
generate_export_header (wsjtx_udp-static BASE_NAME udp)

generate_version_info (udp_daemon_VERSION_RESOURCES
  NAME udp_daemon
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "Example WSJT-X UDP Message Protocol daemon"
  )
add_executable (udp_daemon UDPExamples/UDPDaemon.cpp ${udp_daemon_VERSION_RESOURCES})
wsjt_enable_qt_automoc (udp_daemon)
target_link_libraries (udp_daemon wsjtx_udp-static)

generate_version_info (wsjtx_app_version_VERSION_RESOURCES
  NAME wsjtx_app_version
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "Display WSJT-X Application Version on console"
  )
add_executable (wsjtx_app_version AppVersion/AppVersion.cpp ${wsjtx_app_version_VERSION_RESOURCES})
target_link_libraries (wsjtx_app_version wsjt_qt)

generate_version_info (message_aggregator_VERSION_RESOURCES
  NAME message_aggregator
  BUNDLE ${PROJECT_BUNDLE_NAME}
  ICON ${WSJTX_ICON_FILE}
  FILE_DESCRIPTION "Example WSJT-X UDP Message Protocol application"
  )
add_resources (message_aggregator_RESOURCES /qss ${message_aggregator_STYLESHEETS})
configure_file (UDPExamples/message_aggregator.qrc.in message_aggregator.qrc @ONLY)
wsjt_qt_add_resources (message_aggregator_RESOURCES_RCC
  ${CMAKE_CURRENT_BINARY_DIR}/message_aggregator.qrc
  contrib/QDarkStyleSheet/qdarkstyle/style.qrc
  )
add_executable (message_aggregator
  ${message_aggregator_CXXSRCS}
  ${message_aggregator_RESOURCES_RCC}
  ${message_aggregator_VERSION_RESOURCES}
  )
wsjt_qt_link_gui_entrypoint (message_aggregator)
wsjt_enable_qt_automoc (message_aggregator)
target_link_libraries (message_aggregator PRIVATE wsjt_qt ${WSJT_QT_PACKAGE}::Widgets wsjtx_udp-static)

if (WSJT_CREATE_WINMAIN)
  set_target_properties (message_aggregator PROPERTIES WIN32_EXECUTABLE ON)
endif (WSJT_CREATE_WINMAIN)

if (UNIX)
  if (NOT WSJT_SKIP_MANPAGES)
    add_subdirectory (manpages)
    add_dependencies (wsjtx manpages)
  endif (NOT WSJT_SKIP_MANPAGES)
  if (NOT APPLE)
    add_subdirectory (debian)
    add_dependencies (wsjtx debian)
  endif (NOT APPLE)
endif (UNIX)

include (CMake/Install.cmake)


find_package (Git QUIET)
# Creates or updates ${PROJECT_BINARY_DIR}/scs_version.h.
add_custom_target (revisiontag
  COMMAND ${CMAKE_COMMAND}
  -D SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
  -D BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
  -D OUTPUT_DIR=${PROJECT_BINARY_DIR}
  -D SOURCE_REVISION=${WSJT_SOURCE_REVISION}
  -P ${CMAKE_CURRENT_SOURCE_DIR}/CMake/getsvn.cmake
  VERBATIM
  BYPRODUCTS scs_version.h
  COMMENT "Getting source control system revision information"
  )
# explicitly say that the wsjt_qt depends on custom target, this is
# done indirectly so that the revisiontag target gets built exactly
# once per build
add_dependencies (wsjt_qt revisiontag)
add_dependencies (wsjtx revisiontag)
add_dependencies (jt9 revisiontag)
add_dependencies (wsjt-codec revisiontag)
add_dependencies (wsprd revisiontag)
add_dependencies (udp_daemon revisiontag)
if (TARGET ft8sim)
  add_dependencies (ft8sim revisiontag)
endif ()


#
# versioning and configuration
#
configure_file (
  "${CMAKE_CURRENT_SOURCE_DIR}/wsjtx_config.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/wsjtx_config.h"
  )


if (NOT WIN32 AND NOT APPLE)
  # install a desktop file so wsjtx appears in the application start
  # menu with an icon
  install (
    FILES wsjtx.desktop message_aggregator.desktop
    DESTINATION share/applications
    #COMPONENT runtime
    )
  install (
    FILES icons/Unix/wsjtx_icon.png
    DESTINATION share/pixmaps
    #COMPONENT runtime
    )
endif (NOT WIN32 AND NOT APPLE)

if (APPLE)
  set (CMAKE_POSTFLIGHT_SCRIPT
    "${wsjtx_BINARY_DIR}/postflight.sh")
  set (CMAKE_POSTUPGRADE_SCRIPT
    "${wsjtx_BINARY_DIR}/postupgrade.sh")
  configure_file ("${wsjtx_SOURCE_DIR}/Darwin/postflight.sh.in"
    "${CMAKE_POSTFLIGHT_SCRIPT}")
  configure_file ("${wsjtx_SOURCE_DIR}/Darwin/postupgrade.sh.in"
    "${CMAKE_POSTUPGRADE_SCRIPT}")
  add_custom_command(
          TARGET wsjtx POST_BUILD
          COMMAND ${CMAKE_COMMAND} -E copy
          $<TARGET_FILE:jt9>
          $<TARGET_BUNDLE_CONTENT_DIR:wsjtx>/MacOS/
          COMMENT "Copying jt9 into WSJT-X bundle"
  )
endif ()


set (wsjt_enable_bundle_fixup FALSE)
if (NOT is_debug_build)
  if (WIN32 AND NOT WSJT_SKIP_BUNDLE_FIXUP)
    set (wsjt_enable_bundle_fixup TRUE)
  elseif (APPLE AND WSJT_MACOS_INSTALL_TIME_FIXUP AND NOT WSJT_SKIP_BUNDLE_FIXUP)
    set (wsjt_enable_bundle_fixup TRUE)
  endif ()
endif ()

if (wsjt_enable_bundle_fixup)
  # add this sub-sirectory after all install steps and other
  # sub-directories to ensure that all executables are in-place before
  # any fixup is done
  add_subdirectory (bundle_fixup)
endif ()


#
# packaging
#
set (CPACK_PACKAGE_DESCRIPTION_FILE "${CMAKE_SOURCE_DIR}/package_description.txt")
set (CPACK_MONOLITHIC_INSTALL 1)
set (CPACK_PACKAGE_NAME "${CMAKE_PROJECT_NAME}")
set (CPACK_PACKAGE_VERSION_MAJOR ${PROJECT_VERSION_MAJOR})
set (CPACK_PACKAGE_VERSION_MINOR ${PROJECT_VERSION_MINOR})
set (CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}${BUILD_TYPE_REVISION}")

if (WIN32)
  set (CPACK_GENERATOR "NSIS")
  add_subdirectory (CMake/NSIS)
  add_dependencies (wsjtx wsjtx-launch-user)
elseif (APPLE)
  set (CPACK_GENERATOR "DragNDrop")
else ()
  find_program (DPKG_BUILDER dpkg-buildpackage DOC "Debian package builder")
  if (DPKG_BUILDER)
    #
    # Derive the correct filename for a Debian package because the DEB
    # generator doesn't do this correctly at present.
    #
    if (NOT CPACK_DEBIAN_PACKAGE_ARCHITECTURE)
      find_program (DPKG_PROGRAM dpkg DOC "dpkg program of Debian-based systems")
      if (DPKG_PROGRAM)
        execute_process (
	  COMMAND ${DPKG_PROGRAM} --print-architecture
	  OUTPUT_VARIABLE CPACK_DEBIAN_PACKAGE_ARCHITECTURE
	  OUTPUT_STRIP_TRAILING_WHITESPACE
	  )
      else (DPKG_PROGRAM)
        set (CPACK_DEBIAN_PACKAGE_ARCHITECTURE noarch)
      endif (DPKG_PROGRAM)
    endif ()

    list (APPEND CPACK_GENERATOR "DEB")
  endif (DPKG_BUILDER)

  find_program (RPMBUILDER rpmbuild DOC "RPM package builder")
  if (RPMBUILDER)
    list (APPEND CPACK_GENERATOR "RPM")
  endif (RPMBUILDER)
endif ()

set (CPACK_DEBIAN_PACKAGE_VERSION "${wsjtx_PACKAGE_VERSION}")
set (CPACK_DEBIAN_PACKAGE_HOMEPAGE "${PROJECT_HOMEPAGE}")
set (CPACK_DEBIAN_PACKAGE_SECTION "hamradio")
if (WSJTX_QT_MAJOR STREQUAL "6")
  set (CPACK_DEBIAN_PACKAGE_DEPENDS "libgfortran5 (>=8.3), libfftw3-single3 (>=3.3), libgomp1 (>=6), libqt6serialport6 (>=6.12), libqt6multimedia6 (>=6.12), libqt6widgets6 (>=6.12), libqt6network6 (>=6.12), libqt6printsupport6 (>=6.12), libqt6websockets6 (>=6.12), libqt6sql6-sqlite (>=6.12), qt6-qpa-plugins (>=6.12), libusb-1.0-0 (>=1.0.21)")
else ()
  set (CPACK_DEBIAN_PACKAGE_DEPENDS "libgfortran5 (>=8.3) | libgfortran4 (>=7.3) | libgfortran3 (>=6.3), libfftw3-single3 (>=3.3), libgomp1 (>=6), libqt5serialport5 (>=5.7), libqt5multimedia5-plugins (>=5.7), libqt5widgets5 (>=5.7), libqt5network5 (>=5.7), libqt5printsupport5 (>=5.7), libqt5websockets5 (>=5.7),  libqt5sql5-sqlite (>=5.7), libusb-1.0-0 (>=1.0.21)")
endif ()
if (NOT Boost_USE_STATIC_LIBS)
  string (APPEND CPACK_DEBIAN_PACKAGE_DEPENDS ", libboost-log1.62.0 (>=1.62.0) | libboost-log1.65.1 (>=1.65.1) | libboost-log1.67.0 (>=1.67.0) | libboost-log1.71.0 (>=1.71.0) | libboost-log1.74.0 (>=1.74.0) | libboost-log1.81.0 (>=1.81.0) | libboost-log1.83.0 (>=1.83.0) | libboost-log1.85.0 (>=1.85.0)")
endif ()
set (CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
if (CPACK_DEBIAN_PACKAGE_ARCHITECTURE STREQUAL "armhf" AND WSJTX_QT_MAJOR STREQUAL "5")
  # Private-prefix FFTW and runtime-loaded plugins need explicit dependencies.
  set (CPACK_DEBIAN_PACKAGE_DEPENDS "libfftw3-single3 (>=3.3), libqt5multimedia5-plugins (>=5.7), libqt5sql5-sqlite (>=5.7)")
endif ()
# The downstream WSJT-X Improved fork uses the same executable, data, and doc
# paths as mainline. Replace its packages so the installations cannot mix,
# while preserving dependencies such as `js8call` through virtual packages.
set (CPACK_DEBIAN_PACKAGE_PROVIDES "wsjtx-data (= ${wsjtx_PACKAGE_VERSION}), wsjtx-doc (= ${wsjtx_PACKAGE_VERSION}), wsjtx-improved-data (= ${wsjtx_PACKAGE_VERSION}), wsjtx-improved-doc (= ${wsjtx_PACKAGE_VERSION})")
set (CPACK_DEBIAN_PACKAGE_REPLACES "wsjtx-improved, wsjtx-data, wsjtx-doc, wsjtx-improved-data, wsjtx-improved-doc")
# WSJT-X Improved is a downstream fork, not a versioned upgrade.
# Its packages can compare newer than mainline despite incompatible binaries
# and shared files, so these relationships must not be version-qualified.
set (CPACK_DEBIAN_PACKAGE_BREAKS "wsjtx-improved, wsjtx-improved-data, wsjtx-improved-doc")
set (CPACK_DEBIAN_PACKAGE_CONFLICTS "wsjtx-data (<< ${wsjtx_PACKAGE_VERSION}), wsjtx-doc (<< ${wsjtx_PACKAGE_VERSION})")

if (NOT CPACK_RPM_PACKAGE_ARCHITECTURE)
  set (CPACK_RPM_PACKAGE_ARCHITECTURE ${CMAKE_SYSTEM_PROCESSOR})
endif ()
set (CPACK_RPM_PACKAGE_VERSION "${wsjtx_PACKAGE_VERSION}")
if (WSJTX_QT_MAJOR STREQUAL "6")
  set (CPACK_RPM_PACKAGE_REQUIRES "qt6-qtbase >= 6.12, qt6-qtserialport >= 6.12, qt6-qtmultimedia >= 6.12, qt6-qtwebsockets >= 6.12, qt6-qtsvg >= 6.12, libusbx >= 1.0.22, libgfortran >= 7, libgomp >= 7, fftw-libs-single >= 3.3")
else ()
  set (CPACK_RPM_PACKAGE_REQUIRES "qt5-qtbase >= 5.9, qt5-qtserialport >= 5.9, qt5-qtmultimedia >= 5.9, qt5-qtwebsockets >= 5.9, qt5-qtsvg >= 5.9, libusbx >= 1.0.22, libgfortran >= 7, libgomp >= 7, fftw-libs-single >= 3.3")
endif ()
if (NOT Boost_USE_STATIC_LIBS)
  string (APPEND CPACK_RPM_PACKAGE_REQUIRES ", boost-log >= 1.62")
endif ()
set (CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION /usr/share/pixmaps /usr/share/applications /usr/share/man /usr/share/man1)

configure_file ("${PROJECT_SOURCE_DIR}/CMakeCPackOptions.cmake.in"
  "${PROJECT_BINARY_DIR}/CMakeCPackOptions.cmake" @ONLY)
set (CPACK_PROJECT_CONFIG_FILE "${PROJECT_BINARY_DIR}/CMakeCPackOptions.cmake")

include (CPack)
