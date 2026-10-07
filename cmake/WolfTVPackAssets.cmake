# Script mode (cmake -P), called by the wolftv_pk3 target.
# Inputs: SRC_DIR, GEN_DIR, STAGE_DIR, OUT
# Re-packs OUT only when the set of files or their content changed.

foreach(VAR SRC_DIR GEN_DIR STAGE_DIR OUT)
	if(NOT DEFINED ${VAR})
		message(FATAL_ERROR "WolfTVPackAssets: ${VAR} not set")
	endif()
endforeach()

# rel path -> source file; generated files override same-named sources
file(GLOB_RECURSE SRC_REL RELATIVE "${SRC_DIR}" "${SRC_DIR}/*")
list(REMOVE_ITEM SRC_REL "README.md")
file(GLOB_RECURSE GEN_REL RELATIVE "${GEN_DIR}" "${GEN_DIR}/*")

set(ALL_REL ${SRC_REL} ${GEN_REL})
list(REMOVE_DUPLICATES ALL_REL)
list(SORT ALL_REL)

set(SIG "")
foreach(REL ${ALL_REL})
	list(FIND GEN_REL "${REL}" IDX)
	if(IDX GREATER -1)
		set(FILE_${REL} "${GEN_DIR}/${REL}")
	else()
		set(FILE_${REL} "${SRC_DIR}/${REL}")
	endif()
	file(SHA1 "${FILE_${REL}}" HASH)
	string(APPEND SIG "${REL} ${HASH}\n")
endforeach()

# kept outside the mod folder so legacy/ only ever holds the pk3
set(SIG_FILE "${STAGE_DIR}.sig")
if(EXISTS "${OUT}" AND EXISTS "${SIG_FILE}")
	file(READ "${SIG_FILE}" OLD_SIG)
	if(OLD_SIG STREQUAL SIG)
		return()
	endif()
endif()

message(STATUS "Packing wolftv_assets.pk3")

file(REMOVE_RECURSE "${STAGE_DIR}")
foreach(REL ${ALL_REL})
	get_filename_component(REL_DIR "${REL}" DIRECTORY)
	file(COPY "${FILE_${REL}}" DESTINATION "${STAGE_DIR}/${REL_DIR}")
endforeach()

get_filename_component(OUT_DIR "${OUT}" DIRECTORY)
file(MAKE_DIRECTORY "${OUT_DIR}")
file(REMOVE "${OUT}" "${SIG_FILE}")

execute_process(
	COMMAND "${CMAKE_COMMAND}" -E tar c "${OUT}" --format=zip ${ALL_REL}
	WORKING_DIRECTORY "${STAGE_DIR}"
	RESULT_VARIABLE RES
)
if(NOT RES EQUAL 0)
	message(FATAL_ERROR "WolfTVPackAssets: creating ${OUT} failed (${RES})")
endif()

file(WRITE "${SIG_FILE}" "${SIG}")
