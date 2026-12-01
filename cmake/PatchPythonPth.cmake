# Enable site + parent (colibri runtime) on embeddable CPython ._pth files.
if(NOT PYTHON_DIR)
	message(FATAL_ERROR "PatchPythonPth.cmake needs PYTHON_DIR")
endif()
file(GLOB _pths "${PYTHON_DIR}/python*._pth")
foreach(_pth IN LISTS _pths)
	file(READ "${_pth}" _txt)
	# Ensure the runtime folder (parent of python/) is on sys.path.
	if(NOT _txt MATCHES "(^|\n)\\.\\.")
		string(APPEND _txt "\n..\n")
	endif()
	if(NOT _txt MATCHES "(^|\n)import site")
		string(APPEND _txt "\nimport site\n")
	endif()
	# Comment out the isolate line if present.
	string(REGEX REPLACE "(^|\n)([ \t]*#?[ \t]*)import site" "\\1import site" _txt "${_txt}")
	file(WRITE "${_pth}" "${_txt}")
	message(STATUS "[rigColibri] patched ${_pth}")
endforeach()
