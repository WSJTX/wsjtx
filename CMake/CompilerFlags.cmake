#
# Compiler/linker flags, Fortran-C interop, RPATH, and Qt install paths
# -- included from the top-level CMakeLists.txt at the equivalent
# point. Included (not add_subdirectory'd), so CMAKE_CURRENT_SOURCE_DIR
# stays the project root; depends on package/compiler results from
# CMake/Dependencies.cmake, included immediately before this.
#
#
# C & C++ setup
#
set (CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -Wextra")

set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Werror -Wall -Wextra -fexceptions -frtti")

if (WIN32 AND WSJTX_QT_MAJOR STREQUAL "6")
  foreach (windows_flags IN ITEMS CMAKE_C_FLAGS CMAKE_CXX_FLAGS)
    string (REGEX MATCHALL "[-/]D(_WIN32_WINNT|WINVER|BOOST_USE_WINAPI_VERSION)=(0[xX][0-9A-Fa-f]+|[0-9]+)"
      windows_api_definitions "${${windows_flags}}")
    foreach (windows_api_definition IN LISTS windows_api_definitions)
      string (REGEX REPLACE ".*=" "" windows_api_value "${windows_api_definition}")
      math (EXPR windows_api_value "${windows_api_value}")
      if (windows_api_value LESS 2560)
        message (FATAL_ERROR "Qt 6 requires Windows 10 API definitions; remove ${windows_api_definition} from ${windows_flags}")
      endif ()
    endforeach ()
  endforeach ()
  add_compile_definitions (_WIN32_WINNT=0x0A00 WINVER=0x0A00 BOOST_USE_WINAPI_VERSION=0x0A00)
endif ()

if (NOT APPLE)
  set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wno-pragmas")
  if (${OPENMP_FOUND})
    if (OpenMP_C_FLAGS)
      set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${OpenMP_C_FLAGS}")
      set (CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${OpenMP_C_FLAGS}")
    endif ()
  endif ()
  set (CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE} -fdata-sections -ffunction-sections")
  set (CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_MINSIZEREL} -fdata-sections -ffunction-sections")
  set (CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -fdata-sections -ffunction-sections")
  set (CMAKE_CXX_FLAGS_MINSIZEREL "${CMAKE_CXX_FLAGS_MINSIZEREL} -fdata-sections -ffunction-sections")
endif (NOT APPLE)

if (WIN32)
  set (CMAKE_C_FLAGS "${CMAKE_C_FLAGS}")
endif (WIN32)

if (APPLE AND ${CMAKE_CXX_COMPILER_ID} MATCHES "Clang")
  set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -stdlib=libc++")
else ()
  set (CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -pthread")
  set (CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -pthread")
endif ()


#
# Fortran setup
#
set (General_FFLAGS "-Wall -Wno-conversion -Wno-c-binding-type -fno-second-underscore")

# FFLAGS depend on the compiler
get_filename_component (Fortran_COMPILER_NAME ${CMAKE_Fortran_COMPILER} NAME)

if (Fortran_COMPILER_NAME MATCHES "gfortran.*")
  # gfortran

  # Procedure trampolines require executable stack memory on affected targets.
  set (CMAKE_Fortran_FLAGS "${CMAKE_Fortran_FLAGS} -Werror=trampolines")

  # CMake compiler test is supposed to do this but doesn't yet
  if (CMAKE_OSX_DEPLOYMENT_TARGET)
    set (CMAKE_Fortran_FLAGS "${CMAKE_Fortran_FLAGS} -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
  endif (CMAKE_OSX_DEPLOYMENT_TARGET)
  if (CMAKE_OSX_SYSROOT)
    set (CMAKE_Fortran_FLAGS "${CMAKE_Fortran_FLAGS} -isysroot ${CMAKE_OSX_SYSROOT}")
  endif (CMAKE_OSX_SYSROOT)

  # Decoder callbacks are module procedures, so all gfortran builds can keep
  # the process stack non-executable.
  if (UNIX AND NOT APPLE AND Fortran_COMPILER_NAME MATCHES "gfortran.*")
    set (CMAKE_Fortran_FLAGS "${CMAKE_Fortran_FLAGS} -Wa,--noexecstack")
  endif ()

  set (CMAKE_Fortran_FLAGS_RELEASE "${CMAKE_Fortran_FLAGS_RELEASE} -funroll-loops -fno-f2c -ffpe-summary=invalid,zero,overflow,underflow ${General_FFLAGS}")

  set (CMAKE_Fortran_FLAGS_DEBUG   "${CMAKE_Fortran_FLAGS_DEBUG} -ggdb -O0 -fbacktrace -fcheck=all -fbounds-check -fno-f2c -ffpe-summary=invalid,zero,overflow,underflow ${General_FFLAGS}")

  # FPE traps currently disabled in Debug configuration builds until
  # we decide if they are meaningful, without these FP instructions
  # run in nonstop mode and do not trap
  #set (CMAKE_Fortran_FLAGS_DEBUG   "${CMAKE_Fortran_FLAGS_DEBUG} ${CMAKE_Fortran_FLAGS_DEBUG}  -ffpe-trap=invalid,zero,overflow")

elseif (Fortran_COMPILER_NAME MATCHES "ifort.*")
  # ifort (untested)
  set (CMAKE_Fortran_FLAGS_RELEASE "${CMAKE_Fortran_FLAGS_RELEASE} -f77rtl ${General_FFLAGS}")
  set (CMAKE_Fortran_FLAGS_DEBUG   "${CMAKE_Fortran_FLAGS_DEBUG} -f77rtl ${General_FFLAGS}")
elseif (Fortran_COMPILER_NAME MATCHES "g77")
  # g77
  set (CMAKE_Fortran_FLAGS_RELEASE "${CMAKE_Fortran_FLAGS_RELEASE} -funroll-all-loops -fno-f2c -m32 ${General_FFLAGS}")
  set (CMAKE_Fortran_FLAGS_DEBUG   "${CMAKE_Fortran_FLAGS_DEBUG} -fbounds-check -fno-f2c -m32 ${General_FFLAGS}")

else()
  message ("CMAKE_Fortran_COMPILER full path: ${CMAKE_Fortran_COMPILER}")
  message ("Fortran compiler: ${Fortran_COMPILER_NAME}")
  message ("No optimized Fortran compiler flags are known, we just try -O3...")
  set (CMAKE_Fortran_FLAGS_RELEASE "${CMAKE_Fortran_FLAGS_RELEASE} -O3 ${General_FFLAGS}")
  set (CMAKE_Fortran_FLAGS_DEBUG   "${CMAKE_Fortran_FLAGS_DEBUG} -g -fbacktrace -fcheck=all -fbounds-check ${General_FFLAGS}")
endif()

#
# Linker setup
#
if (NOT APPLE)
  set (CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} -Wl,--gc-sections")
  set (CMAKE_EXE_LINKER_FLAGS_MINSIZEREL "${CMAKE_EXE_LINKER_FLAGS_MINSIZEREL} -Wl,--gc-sections")
endif (NOT APPLE)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # Only some distributions' GCC (Ubuntu's) links --as-needed by default;
  # without it a program loads every library its static dependencies link,
  # used or not.
  set (CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--as-needed")
endif ()


#
# setup and test Fortran C/C++ interaction
#

include (FortranCInterface)
FortranCInterface_VERIFY (CXX)
FortranCInterface_HEADER (FC.h MACRO_NAMESPACE "FC_" SYMBOL_NAMESPACE "FC_"
  SYMBOLS
  grayline
  )

if (WSJT_ENABLE_ASAN_UBSAN AND WSJT_ENABLE_TSAN)
  message (FATAL_ERROR
    "WSJT_ENABLE_ASAN_UBSAN and WSJT_ENABLE_TSAN cannot be enabled together.")
endif ()

if (WSJT_ENABLE_ASAN_UBSAN)
  if (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message (FATAL_ERROR "WSJT_ENABLE_ASAN_UBSAN is supported only on Linux.")
  endif ()
  if (NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" OR
      NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR
      NOT CMAKE_Fortran_COMPILER_ID STREQUAL "GNU")
    message (FATAL_ERROR
      "WSJT_ENABLE_ASAN_UBSAN requires GNU C, C++, and Fortran compilers.")
  endif ()

  include (CheckCCompilerFlag)
  include (CheckCXXCompilerFlag)
  include (CheckFortranCompilerFlag)
  set (_wsjt_sanitizer_probe_flags
    "-fsanitize=address,undefined;-fno-sanitize-recover=all")
  set (_wsjt_saved_required_libraries "${CMAKE_REQUIRED_LIBRARIES}")
  list (APPEND CMAKE_REQUIRED_LIBRARIES "-fsanitize=address,undefined")
  check_c_compiler_flag (
    "${_wsjt_sanitizer_probe_flags}" WSJT_C_ASAN_UBSAN_SUPPORTED)
  check_cxx_compiler_flag (
    "${_wsjt_sanitizer_probe_flags}" WSJT_CXX_ASAN_UBSAN_SUPPORTED)
  check_fortran_compiler_flag (
    "${_wsjt_sanitizer_probe_flags}" WSJT_FORTRAN_ASAN_UBSAN_SUPPORTED)
  set (CMAKE_REQUIRED_LIBRARIES "${_wsjt_saved_required_libraries}")
  if (NOT WSJT_C_ASAN_UBSAN_SUPPORTED OR
      NOT WSJT_CXX_ASAN_UBSAN_SUPPORTED OR
      NOT WSJT_FORTRAN_ASAN_UBSAN_SUPPORTED)
    message (FATAL_ERROR
      "The selected GNU toolchain cannot compile and link ASan+UBSan code in every project language.")
  endif ()

  add_library (wsjt_sanitizers INTERFACE)
  target_compile_options (wsjt_sanitizers INTERFACE
    $<$<COMPILE_LANGUAGE:C>:-fsanitize=address,undefined>
    $<$<COMPILE_LANGUAGE:CXX>:-fsanitize=address,undefined>
    $<$<COMPILE_LANGUAGE:Fortran>:-fsanitize=address,undefined>
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
    -g1
    -O1
    )
  target_link_libraries (wsjt_sanitizers INTERFACE
    "-fsanitize=address,undefined")
  link_libraries (wsjt_sanitizers)
  message (STATUS "AddressSanitizer and UndefinedBehaviorSanitizer enabled")
elseif (WSJT_ENABLE_TSAN)
  if (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message (FATAL_ERROR "WSJT_ENABLE_TSAN is supported only on Linux.")
  endif ()
  if (NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" OR
      NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR
      NOT CMAKE_Fortran_COMPILER_ID STREQUAL "GNU")
    message (FATAL_ERROR
      "WSJT_ENABLE_TSAN requires GNU C, C++, and Fortran compilers.")
  endif ()

  include (CheckCCompilerFlag)
  include (CheckCXXCompilerFlag)
  include (CheckFortranCompilerFlag)
  set (_wsjt_sanitizer_probe_flags "-fsanitize=thread")
  set (_wsjt_saved_required_libraries "${CMAKE_REQUIRED_LIBRARIES}")
  list (APPEND CMAKE_REQUIRED_LIBRARIES "-fsanitize=thread")
  check_c_compiler_flag (
    "${_wsjt_sanitizer_probe_flags}" WSJT_C_TSAN_SUPPORTED)
  check_cxx_compiler_flag (
    "${_wsjt_sanitizer_probe_flags}" WSJT_CXX_TSAN_SUPPORTED)
  check_fortran_compiler_flag (
    "${_wsjt_sanitizer_probe_flags}" WSJT_FORTRAN_TSAN_SUPPORTED)
  set (CMAKE_REQUIRED_LIBRARIES "${_wsjt_saved_required_libraries}")
  if (NOT WSJT_C_TSAN_SUPPORTED OR
      NOT WSJT_CXX_TSAN_SUPPORTED OR
      NOT WSJT_FORTRAN_TSAN_SUPPORTED)
    message (FATAL_ERROR
      "The selected GNU toolchain cannot compile and link TSan code in every project language.")
  endif ()

  add_library (wsjt_sanitizers INTERFACE)
  target_compile_options (wsjt_sanitizers INTERFACE
    $<$<COMPILE_LANGUAGE:C>:-fsanitize=thread>
    $<$<COMPILE_LANGUAGE:CXX>:-fsanitize=thread>
    $<$<COMPILE_LANGUAGE:Fortran>:-fsanitize=thread>
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-error=tsan>
    -fno-omit-frame-pointer
    -g1
    -O1
    )
  target_link_libraries (wsjt_sanitizers INTERFACE "-fsanitize=thread")
  link_libraries (wsjt_sanitizers)
  message (STATUS "ThreadSanitizer enabled")
endif ()


#
# sort out pre-requisites
#

#
# Setup RPATH so that built executable targets will run in both the
# build tree and the install location without having to set a
# (DYLD|LD)_LIBRARY_PATH override.
#

# use the full RPATH of the build tree
set (CMAKE_SKIP_BUILD_RPATH FALSE)

# when building, don't use the install RPATH, it will still be used
# later on in the install phase
if (WSJTX_QT_MAJOR STREQUAL "6")
  set (CMAKE_BUILD_WITH_INSTALL_RPATH FALSE)
else ()
  set (CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
endif ()

# set (CMAKE_INSTALL_RPATH "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}")

# add the automaticaly determined parts of the RPATH which point to
# directories outside of the build tree to the install RPATH
set (CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

# the RPATH to be used when installing, but only if it's not a system
# directory
# list (FIND CMAKE_PLATFORM_IMPLICIT_LINK_DIRECTORIES "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}" isSystemDir)
# if ("${isSystemDir}" STREQUAL "-1")
#   set (CMAKE_INSTALL_RPATH "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}")
# endif ("${isSystemDir}" STREQUAL "-1")

set (QT_NEED_RPATH FALSE)
if (NOT "${QT_LIBRARY_DIR}" STREQUAL "/lib" AND NOT "${QT_LIBRARY_DIR}" STREQUAL "/usr/lib" AND NOT "${QT_LIBRARY_DIR}" STREQUAL "/lib64" AND NOT "${QT_LIBRARY_DIR}" STREQUAL "/usr/lib64")
  set (QT_NEED_RPATH TRUE)
endif ()

get_target_property (LCONVERT_EXECUTABLE ${WSJT_QT_PACKAGE}::lconvert LOCATION)

if (NOT CMAKE_CROSSCOMPILING)
  if (WIN32 AND WSJTX_QT_MAJOR STREQUAL "6")
    get_target_property (qtpaths_executable_ Qt6::qtpaths LOCATION)
    set (qt_query_command_ "${qtpaths_executable_}" --query)
  else ()
    get_target_property (QMAKE_EXECUTABLE ${WSJT_QT_PACKAGE}::qmake LOCATION)
    set (qt_query_command_ "${QMAKE_EXECUTABLE}" -query)
  endif ()
endif ()

if (WSJTX_QT_MAJOR STREQUAL "6")
  if (CMAKE_CROSSCOMPILING)
    if (NOT WSJT_QT_TARGET_PLUGINS_DIR)
      message (FATAL_ERROR "WSJT_QT_TARGET_PLUGINS_DIR is required when cross-compiling with Qt 6")
    endif ()
    set (QT_PLUGINS_DIR "${WSJT_QT_TARGET_PLUGINS_DIR}")
  else ()
    execute_process (
      COMMAND ${qt_query_command_} QT_INSTALL_PLUGINS
      RESULT_VARIABLE qt_plugins_query_result_
      OUTPUT_VARIABLE QT_PLUGINS_DIR
      ERROR_VARIABLE qt_plugins_query_error_
      OUTPUT_STRIP_TRAILING_WHITESPACE)
    if (NOT "${qt_plugins_query_result_}" STREQUAL "0" OR NOT QT_PLUGINS_DIR)
      message (FATAL_ERROR "Unable to determine the Qt plugins directory: ${qt_plugins_query_error_}")
    endif ()
    if (WIN32)
      file (TO_CMAKE_PATH "${QT_PLUGINS_DIR}" QT_PLUGINS_DIR)
    endif ()
  endif ()
else ()
  if (NOT Qt5Gui_PLUGINS)
    message (FATAL_ERROR "Qt did not provide any imported GUI plugin targets")
  endif ()
  list (GET Qt5Gui_PLUGINS 0 qt_plugin_target_)
  get_target_property (qt_plugin_file_ ${qt_plugin_target_} LOCATION)
  get_filename_component (qt_plugin_type_dir_ "${qt_plugin_file_}" DIRECTORY)
  get_filename_component (QT_PLUGINS_DIR "${qt_plugin_type_dir_}" DIRECTORY)
endif ()
message (STATUS "Qt plugins directory: ${QT_PLUGINS_DIR}")

# A host Qt query reports host paths, so cross builds require an explicit target path.
if (CMAKE_CROSSCOMPILING)
  if (NOT WSJT_QT_TARGET_TRANSLATIONS_DIR)
    message (FATAL_ERROR
      "WSJT_QT_TARGET_TRANSLATIONS_DIR is required when cross-compiling")
  endif ()
  set (QT_TRANSLATIONS_DIR "${WSJT_QT_TARGET_TRANSLATIONS_DIR}")
else ()
  execute_process (
    COMMAND ${qt_query_command_} QT_INSTALL_TRANSLATIONS
    RESULT_VARIABLE qt_translations_query_result_
    OUTPUT_VARIABLE QT_TRANSLATIONS_DIR
    ERROR_VARIABLE qt_translations_query_error_
    OUTPUT_STRIP_TRAILING_WHITESPACE
    )
  if (NOT "${qt_translations_query_result_}" STREQUAL "0" OR NOT QT_TRANSLATIONS_DIR)
    message (FATAL_ERROR
      "Unable to determine the Qt translations directory: ${qt_translations_query_error_}")
  endif ()
endif ()
file (TO_CMAKE_PATH "${QT_TRANSLATIONS_DIR}" QT_TRANSLATIONS_DIR)
message (STATUS "Qt translations directory: ${QT_TRANSLATIONS_DIR}")
