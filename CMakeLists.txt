file(READ "${CMAKE_CURRENT_LIST_DIR}/pack.json" PACK_JSON)
string(JSON PACK_NAME GET "${PACK_JSON}" name)

foreach(_dep IN ITEMS rigAcp rigImGui rigComponent)
	if(NOT TARGET ${_dep})
		if(DEFINED RIGKIT_ROOT AND NOT RIGKIT_ROOT STREQUAL "")
			set(_dep_dir "${RIGKIT_ROOT}/packs/${_dep}")
		else()
			set(_dep_dir "${CMAKE_SOURCE_DIR}/packs/${_dep}")
		endif()
		if(EXISTS "${_dep_dir}/CMakeLists.txt")
			add_subdirectory("${_dep_dir}" "${CMAKE_BINARY_DIR}/packs/${_dep}")
		else()
			message(FATAL_ERROR "rigColibri requires ${_dep} under packs/${_dep}")
		endif()
	endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/FetchColibri.cmake")

add_library(${PACK_NAME} STATIC
	src/rigColibri.cpp
	src/rigColibri.h
	src/ColibriPrefs.h
	src/ColibriPaths.cpp
	src/ColibriPaths.h
	src/ColibriHttp.cpp
	src/ColibriHttp.h
	src/ColibriRuntime.cpp
	src/ColibriRuntime.h
	src/ColibriChat.cpp
	src/ColibriChat.h
	src/ColibriWindow.cpp
	src/ColibriWindow.h
)
target_link_libraries(${PACK_NAME} PUBLIC rigkit)
foreach(_dep IN ITEMS rigAcp rigImGui rigComponent)
	if(TARGET ${_dep})
		target_link_libraries(${PACK_NAME} PUBLIC ${_dep})
	endif()
endforeach()
if(WIN32)
	target_link_libraries(${PACK_NAME} PRIVATE ws2_32)
endif()
target_include_directories(${PACK_NAME} PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/src>
)
message(STATUS "Configured pack: ${PACK_NAME}")
