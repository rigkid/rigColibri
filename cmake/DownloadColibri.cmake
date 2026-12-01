# Script mode: download COLIBRI_URL to COLIBRI_OUT and verify COLIBRI_SHA256.
if(NOT COLIBRI_URL OR NOT COLIBRI_OUT OR NOT COLIBRI_SHA256)
	message(FATAL_ERROR "DownloadColibri.cmake needs COLIBRI_URL, COLIBRI_OUT, COLIBRI_SHA256")
endif()

get_filename_component(_dir "${COLIBRI_OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_dir}")

if(EXISTS "${COLIBRI_OUT}")
	file(SHA256 "${COLIBRI_OUT}" _have)
	string(TOLOWER "${_have}" _have)
	string(TOLOWER "${COLIBRI_SHA256}" _want)
	if(_have STREQUAL _want)
		return()
	endif()
	file(REMOVE "${COLIBRI_OUT}")
endif()

message(STATUS "[rigColibri] downloading ${COLIBRI_URL}")
file(DOWNLOAD "${COLIBRI_URL}" "${COLIBRI_OUT}"
	SHOW_PROGRESS
	STATUS _st
	TLS_VERIFY ON
)
list(GET _st 0 _code)
if(NOT _code EQUAL 0)
	list(GET _st 1 _msg)
	file(REMOVE "${COLIBRI_OUT}")
	message(FATAL_ERROR "[rigColibri] download failed: ${_msg}")
endif()

file(SHA256 "${COLIBRI_OUT}" _have)
string(TOLOWER "${_have}" _have)
string(TOLOWER "${COLIBRI_SHA256}" _want)
if(NOT _have STREQUAL _want)
	file(REMOVE "${COLIBRI_OUT}")
	message(FATAL_ERROR
		"[rigColibri] SHA256 mismatch for ${COLIBRI_OUT}\n  got ${_have}\n  want ${_want}")
endif()
