#
# Macros for processing ActiveX and COM controls with ActiveQt
#

if (WIN32)
  include (CMakeParseArguments)

  if (TARGET ${WSJT_QT_PACKAGE}::dumpcpp)
    get_target_property (DUMPCPP_Executable ${WSJT_QT_PACKAGE}::dumpcpp LOCATION)
  else ()
    get_target_property (_qt_qmake ${WSJT_QT_PACKAGE}::qmake LOCATION)
    get_filename_component (_qt_tools_dir "${_qt_qmake}" DIRECTORY)
    find_program (DUMPCPP_Executable
      NAMES dumpcpp-qt${WSJTX_QT_MAJOR} dumpcpp
      PATHS "${_qt_tools_dir}" NO_DEFAULT_PATH)
  endif ()
  if (NOT DUMPCPP_Executable)
    message (FATAL_ERROR "dumpcpp was not found in the selected ${WSJT_QT_PACKAGE} installation")
  endif ()

  set (_qt_ax_command "${DUMPCPP_Executable}")
  set (_qt_ax_dependencies "${DUMPCPP_Executable}")
  if (WSJTX_QT_MAJOR STREQUAL "6")
    get_target_property (_qt_moc Qt6::moc LOCATION)
    get_filename_component (_qt_moc "${_qt_moc}" REALPATH)
    get_filename_component (_qt_dumpcpp_dir "${DUMPCPP_Executable}" DIRECTORY)
    get_filename_component (_qt_sibling_moc "${_qt_dumpcpp_dir}/moc.exe" REALPATH)
    list (APPEND _qt_ax_dependencies "${_qt_moc}")
    if (NOT _qt_moc STREQUAL _qt_sibling_moc)
      # dumpcpp launches moc.exe by name. Windows searches beside dumpcpp before PATH.
      set (_qt_ax_tools_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/qt-ax-tools")
      configure_file ("${DUMPCPP_Executable}" "${_qt_ax_tools_dir}/dumpcpp.exe" COPYONLY)
      configure_file ("${_qt_moc}" "${_qt_ax_tools_dir}/moc.exe" COPYONLY)
      set (_qt_ax_command "${CMAKE_COMMAND}" -E env
        --modify "PATH=path_list_prepend:${_qt_dumpcpp_dir}"
        "${_qt_ax_tools_dir}/dumpcpp.exe")
      list (APPEND _qt_ax_dependencies
        "${_qt_ax_tools_dir}/dumpcpp.exe" "${_qt_ax_tools_dir}/moc.exe")
    endif ()
  endif ()

  # wrap_ax_server (outfiles inputfile ...)

  function (WRAP_AX_SERVER outfiles)
    set (options)
    set (oneValueArgs)
    set (multiValueArgs OPTIONS)
    
    cmake_parse_arguments (_WRAP_AX_SERVER "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
    
    set (ax_server_files ${_WRAP_AX_SERVER_UNPARSED_ARGUMENTS})
    set (ax_server_options ${_WRAP_AX_SERVER_OPTIONS})

    foreach (it ${ax_server_files})
      get_filename_component (outfile ${it} NAME_WE)
      get_filename_component (infile ${it} ABSOLUTE)
      set (outfile ${CMAKE_CURRENT_BINARY_DIR}/${outfile})
      add_custom_command (
	OUTPUT ${outfile}.h ${outfile}.cpp
	COMMAND ${_qt_ax_command}
	ARGS ${ax_server_options} -o "${outfile}" "${infile}"
	DEPENDS ${_qt_ax_dependencies}
	MAIN_DEPENDENCY ${infile} VERBATIM)
      list (APPEND ${outfiles} ${outfile}.cpp)
    endforeach()
    set(${outfiles} ${${outfiles}} PARENT_SCOPE)
  endfunction ()

endif (WIN32)
