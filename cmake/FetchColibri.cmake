# Pin + optional fetch of the upstream colibri release archive.
# Pack never builds colibri engines from source (Pi / rebuild cost).
# Apps that want a local copy call: rigcolibri_deploy(<target>).
# That build compares RIGCOLIBRI_VERSION to the latest GitHub release.

set(RIGCOLIBRI_VERSION "2.2.0" CACHE STRING "Pinned colibri release version (no leading v)")
option(RIGCOLIBRI_CHECK_RELEASE
	"Warn at build time when the pinned colibri release is behind upstream" ON)
set(RIGCOLIBRI_RELEASE_CHECK_SECONDS 86400 CACHE STRING
	"Seconds between GitHub release checks (0 contacts GitHub on every build)")
option(RIGCOLIBRI_FETCH_RUNTIME
	"Download the pinned colibri release when rigcolibri_deploy is used" ON)
option(RIGCOLIBRI_FETCH_PYTHON
	"On Windows, also fetch embeddable CPython next to the runtime" ON)

set(RIGCOLIBRI_RUNTIME_DIR "" CACHE PATH
	"Path to extracted colibri runtime (set by rigcolibri_deploy)")

set(RIGCOLIBRI_SHA_linux_aarch64
	"1e340e5bda50863303e7d2b3e2cd530f48926967c1bb390049c2df4dd43af602"
	CACHE INTERNAL "colibri linux aarch64 sha256")
set(RIGCOLIBRI_SHA_linux_x86_64
	"b1e2bc8a650b2b216e17357614cfcb4355a83fb9d3077d61f8e1d63beea14d72"
	CACHE INTERNAL "colibri linux x86_64 sha256")
set(RIGCOLIBRI_SHA_macos_arm64
	"6fce6e344131e527f904d012e2701044345e615be5a2ca3611f6b2f905d864d9"
	CACHE INTERNAL "colibri macos arm64 sha256")
set(RIGCOLIBRI_SHA_windows_x86_64
	"e0591f374bbfd95c181cf0212d494edd09660455d0677288232853f00ba063e1"
	CACHE INTERNAL "colibri windows x86_64 sha256")

set(RIGCOLIBRI_PY_VERSION "3.12.8" CACHE STRING "Pinned embeddable CPython (Windows)")
set(RIGCOLIBRI_SHA_python_embed_amd64
	"8d3f33be9eb810f23c102f08475af2854e50484b8e4e06275e937be61ce3d2fb"
	CACHE INTERNAL "python embed amd64 sha256")

function(rigcolibri_deploy app_target)
	if(NOT TARGET ${app_target})
		message(WARNING "[rigColibri] rigcolibri_deploy: unknown target ${app_target}")
		return()
	endif()
	if(RIGCOLIBRI_CHECK_RELEASE)
		if(NOT TARGET colibri_release_check)
			set(_stamp "${CMAKE_BINARY_DIR}/tools/colibri-release-check.txt")
			add_custom_target(colibri_release_check
				COMMAND ${CMAKE_COMMAND}
					-DRIGCOLIBRI_VERSION=${RIGCOLIBRI_VERSION}
					"-DCOLIBRI_CHECK_STAMP=${_stamp}"
					-DCOLIBRI_CHECK_MAX_AGE=${RIGCOLIBRI_RELEASE_CHECK_SECONDS}
					-P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CheckColibriRelease.cmake"
				COMMENT "[rigColibri] check pinned release against upstream"
				VERBATIM
			)
		endif()
		add_dependencies(${app_target} colibri_release_check)
	endif()
	if(NOT RIGCOLIBRI_FETCH_RUNTIME)
		message(STATUS
			"[rigColibri] fetch OFF - place a colibri release under <exeDir>/data/colibri/runtime")
		return()
	endif()

	set(_proc "${CMAKE_HOST_SYSTEM_PROCESSOR}")
	if(_proc STREQUAL "")
		set(_proc "${CMAKE_SYSTEM_PROCESSOR}")
	endif()
	string(TOLOWER "${_proc}" _proc)

	set(_asset "")
	set(_sha "")
	set(_is_zip FALSE)

	if(WIN32)
		set(_asset "colibri-v${RIGCOLIBRI_VERSION}-windows-x86_64.zip")
		set(_sha "${RIGCOLIBRI_SHA_windows_x86_64}")
		set(_is_zip TRUE)
	elseif(APPLE)
		if(_proc MATCHES "arm64|aarch64")
			set(_asset "colibri-v${RIGCOLIBRI_VERSION}-macos-arm64.tar.gz")
			set(_sha "${RIGCOLIBRI_SHA_macos_arm64}")
		endif()
	elseif(UNIX)
		if(_proc MATCHES "aarch64|arm64")
			set(_asset "colibri-v${RIGCOLIBRI_VERSION}-linux-aarch64.tar.gz")
			set(_sha "${RIGCOLIBRI_SHA_linux_aarch64}")
		elseif(_proc MATCHES "x86_64|amd64")
			set(_asset "colibri-v${RIGCOLIBRI_VERSION}-linux-x86_64.tar.gz")
			set(_sha "${RIGCOLIBRI_SHA_linux_x86_64}")
		endif()
	endif()

	if(_asset STREQUAL "" OR _sha STREQUAL "")
		message(WARNING
			"[rigColibri] no prebuilt colibri for ${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}")
		return()
	endif()

	set(_ver "${RIGCOLIBRI_VERSION}")
	set(_url "https://github.com/JustVugg/colibri/releases/download/v${_ver}/${_asset}")
	set(_cache_dir "${CMAKE_BINARY_DIR}/tools/colibri-v${_ver}")
	set(_cached "${_cache_dir}/${_asset}")
	set(_extract_dir "${_cache_dir}/runtime")
	set(_stamp "${_extract_dir}/.rigcolibri_extracted")
	set(_download_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/DownloadColibri.cmake")

	set(_extract_script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ExtractArchive.cmake")

	if(NOT TARGET colibri_fetch)
		add_custom_command(
			OUTPUT "${_cached}"
			COMMAND ${CMAKE_COMMAND}
				-DCOLIBRI_URL=${_url}
				-DCOLIBRI_SHA256=${_sha}
				-DCOLIBRI_OUT=${_cached}
				-P "${_download_script}"
			COMMENT "[rigColibri] fetch colibri v${_ver} (${_asset})"
			VERBATIM
		)
		add_custom_command(
			OUTPUT "${_stamp}"
			COMMAND ${CMAKE_COMMAND} -E rm -rf "${_extract_dir}"
			COMMAND ${CMAKE_COMMAND} -E make_directory "${_extract_dir}"
			COMMAND ${CMAKE_COMMAND}
				-DCOLIBRI_ARCHIVE=${_cached}
				-DCOLIBRI_DEST=${_extract_dir}
				-P "${_extract_script}"
			COMMAND ${CMAKE_COMMAND} -E touch "${_stamp}"
			DEPENDS "${_cached}"
			COMMENT "[rigColibri] extract ${_asset}"
			VERBATIM
		)
		add_custom_target(colibri_fetch DEPENDS "${_stamp}")
	endif()
	add_dependencies(${app_target} colibri_fetch)

	set(RIGCOLIBRI_RUNTIME_DIR "${_extract_dir}" CACHE PATH
		"Path to extracted colibri runtime" FORCE)

	add_custom_command(TARGET ${app_target} POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E make_directory
			"$<TARGET_FILE_DIR:${app_target}>/data/colibri/runtime"
		COMMAND ${CMAKE_COMMAND} -E copy_directory
			"${_extract_dir}"
			"$<TARGET_FILE_DIR:${app_target}>/data/colibri/runtime"
		COMMENT "[rigColibri] deploy runtime next to ${app_target}"
		VERBATIM
	)

	if(WIN32 AND RIGCOLIBRI_FETCH_PYTHON)
		set(_py_ver "${RIGCOLIBRI_PY_VERSION}")
		set(_py_asset "python-${_py_ver}-embed-amd64.zip")
		set(_py_url "https://www.python.org/ftp/python/${_py_ver}/${_py_asset}")
		set(_py_sha "${RIGCOLIBRI_SHA_python_embed_amd64}")
		set(_py_cached "${_cache_dir}/${_py_asset}")
		set(_py_extract "${_cache_dir}/python")
		set(_py_stamp "${_py_extract}/.rigcolibri_py_extracted")

		if(NOT TARGET colibri_python_fetch)
			add_custom_command(
				OUTPUT "${_py_cached}"
				COMMAND ${CMAKE_COMMAND}
					-DCOLIBRI_URL=${_py_url}
					-DCOLIBRI_SHA256=${_py_sha}
					-DCOLIBRI_OUT=${_py_cached}
					-P "${_download_script}"
				COMMENT "[rigColibri] fetch embeddable Python ${_py_ver}"
				VERBATIM
			)
			add_custom_command(
				OUTPUT "${_py_stamp}"
				COMMAND ${CMAKE_COMMAND} -E rm -rf "${_py_extract}"
				COMMAND ${CMAKE_COMMAND} -E make_directory "${_py_extract}"
				COMMAND ${CMAKE_COMMAND}
					-DCOLIBRI_ARCHIVE=${_py_cached}
					-DCOLIBRI_DEST=${_py_extract}
					-P "${_extract_script}"
				COMMAND ${CMAKE_COMMAND}
					-DPYTHON_DIR=${_py_extract}
					-P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PatchPythonPth.cmake"
				COMMAND ${CMAKE_COMMAND} -E touch "${_py_stamp}"
				DEPENDS "${_py_cached}"
				COMMENT "[rigColibri] extract ${_py_asset}"
				VERBATIM
			)
			add_custom_target(colibri_python_fetch DEPENDS "${_py_stamp}")
		endif()
		add_dependencies(${app_target} colibri_python_fetch)

		add_custom_command(TARGET ${app_target} POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E make_directory
				"$<TARGET_FILE_DIR:${app_target}>/data/colibri/runtime/python"
			COMMAND ${CMAKE_COMMAND} -E copy_directory
				"${_py_extract}"
				"$<TARGET_FILE_DIR:${app_target}>/data/colibri/runtime/python"
			COMMENT "[rigColibri] deploy embeddable Python next to ${app_target}"
			VERBATIM
		)
	endif()
endfunction()
