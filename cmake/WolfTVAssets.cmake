#-----------------------------------------------------------------
# WolfTV asset pk3
#-----------------------------------------------------------------
# Packs wolftv/assets/ plus a generated wolftv/version.txt into
# <build>/${MODNAME}/wolftv_assets.pk3. Fixed name on purpose: pk3s are
# sorted with FS_PathCmp, so versioned names would order 1.0.10 before 1.0.9.
# Lives in the mod folder so it sorts after ${MODNAME}_*.pk3 and wins.
#
# The file list is collected at build time (cmake/WolfTVPackAssets.cmake), so
# added/removed assets are picked up in the same build; with a configure-time
# glob the Visual Studio generator lags one build behind.

set(WOLFTV_ASSETS_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/wolftv/assets")
set(WOLFTV_ASSETS_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/wolftv_assets_gen")
set(WOLFTV_ASSETS_STAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/wolftv_assets_stage")
set(WOLFTV_ASSETS_PK3 "${CMAKE_CURRENT_BINARY_DIR}/${MODNAME}/wolftv_assets.pk3")

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/wolftv_version.txt.in"
	"${WOLFTV_ASSETS_GEN_DIR}/wolftv/version.txt" @ONLY)

add_custom_target(wolftv_pk3 ALL
	COMMAND ${CMAKE_COMMAND}
		"-DSRC_DIR=${WOLFTV_ASSETS_SRC_DIR}"
		"-DGEN_DIR=${WOLFTV_ASSETS_GEN_DIR}"
		"-DSTAGE_DIR=${WOLFTV_ASSETS_STAGE_DIR}"
		"-DOUT=${WOLFTV_ASSETS_PK3}"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WolfTVPackAssets.cmake"
	BYPRODUCTS "${WOLFTV_ASSETS_PK3}"
	WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
	VERBATIM
)
set_target_properties(wolftv_pk3 PROPERTIES FOLDER ${CMAKE_TARGETS_FOLDER})

install(FILES "${WOLFTV_ASSETS_PK3}"
	DESTINATION "${INSTALL_DEFAULT_MODDIR}/${MODNAME}"
)
