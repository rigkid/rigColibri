# Extract COLIBRI_ARCHIVE into COLIBRI_DEST.
# .zip on Windows: PowerShell Expand-Archive (MSYS cmake -E tar fails restoring times).
# Else: cmake -E tar.
if(NOT COLIBRI_ARCHIVE OR NOT COLIBRI_DEST)
	message(FATAL_ERROR "ExtractArchive.cmake needs COLIBRI_ARCHIVE and COLIBRI_DEST")
endif()
if(NOT EXISTS "${COLIBRI_ARCHIVE}")
	message(FATAL_ERROR "missing archive: ${COLIBRI_ARCHIVE}")
endif()

file(MAKE_DIRECTORY "${COLIBRI_DEST}")

set(_use_powershell FALSE)
if(COLIBRI_ARCHIVE MATCHES "\\.[Zz][Ii][Pp]$")
	if(WIN32 OR CMAKE_HOST_WIN32 OR "$ENV{OS}" STREQUAL "Windows_NT")
		set(_use_powershell TRUE)
	endif()
endif()

if(_use_powershell)
	# Prefer pwsh, then WindowsPowerShell - MSYS cmake's PATH may not find either first.
	set(_ps "")
	if(EXISTS "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
		set(_ps "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
	elseif(EXISTS "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/pwsh.exe")
		set(_ps "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/pwsh.exe")
	else()
		find_program(_ps NAMES pwsh powershell)
	endif()
	if(_ps STREQUAL "")
		message(FATAL_ERROR "PowerShell not found; cannot extract ${COLIBRI_ARCHIVE}")
	endif()
	execute_process(
		COMMAND "${_ps}" -NoProfile -Command
			"Expand-Archive -LiteralPath '${COLIBRI_ARCHIVE}' -DestinationPath '${COLIBRI_DEST}' -Force"
		RESULT_VARIABLE _rc
		ERROR_VARIABLE _err
	)
	if(NOT _rc EQUAL 0)
		message(FATAL_ERROR "Expand-Archive failed (${_rc}): ${_err}")
	endif()
else()
	execute_process(
		COMMAND ${CMAKE_COMMAND} -E chdir "${COLIBRI_DEST}"
			${CMAKE_COMMAND} -E tar xf "${COLIBRI_ARCHIVE}"
		RESULT_VARIABLE _rc
		ERROR_VARIABLE _err
	)
	if(NOT _rc EQUAL 0)
		message(FATAL_ERROR "cmake tar extract failed (${_rc}): ${_err}")
	endif()
endif()
