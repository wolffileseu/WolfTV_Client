#-----------------------------------------------------------------
# WolfTV branding
#-----------------------------------------------------------------
# 1. The PNGs in wolftv/branding/ are compiled into the client as
#    gfx/wolftv/<name>.png (wtv_branding_data.c, generated at build time by
#    cmake/WolfTVEmbed.cmake). src/client/cl_wtvbranding.c serves them to the
#    renderer from memory; menus and the connect/loading overlay use them.
# 2. The legacy menu overrides in wolftv/menus/*.menu are configured with
#    WOLFTV_VERSION into <build>/${MODNAME}/ui/ and shipped as loose files in
#    legacy/ui/ (loose files are searched before every pk3).

set(WOLFTV_BRANDING_DIR "${CMAKE_CURRENT_SOURCE_DIR}/wolftv/branding")
set(WOLFTV_BRANDING_FILES
	"${WOLFTV_BRANDING_DIR}/logo.png"
	"${WOLFTV_BRANDING_DIR}/badge.png"
	"${WOLFTV_BRANDING_DIR}/powered.png"
	"${WOLFTV_BRANDING_DIR}/menu_bg.png"
	"${WOLFTV_BRANDING_DIR}/icon.png"
)
set(WOLFTV_BRANDING_C "${CMAKE_CURRENT_BINARY_DIR}/wolftv_branding/wtv_branding_data.c")

add_custom_command(
	OUTPUT "${WOLFTV_BRANDING_C}"
	COMMAND ${CMAKE_COMMAND}
		"-DOUT=${WOLFTV_BRANDING_C}"
		"-DFILES=${WOLFTV_BRANDING_FILES}"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WolfTVEmbed.cmake"
	DEPENDS ${WOLFTV_BRANDING_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WolfTVEmbed.cmake"
	COMMENT "Embedding WolfTV branding images"
	VERBATIM
)
target_sources(etl PRIVATE "${WOLFTV_BRANDING_C}")
target_include_directories(etl PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/client")

# legacy menu overrides
set(WOLFTV_MENU_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/${MODNAME}/ui")
file(GLOB WOLFTV_MENUS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/wolftv/menus/*.menu")
set(WOLFTV_MENU_OUTPUTS "")
foreach(menu ${WOLFTV_MENUS})
	get_filename_component(menu_name "${menu}" NAME)
	configure_file("${menu}" "${WOLFTV_MENU_OUT_DIR}/${menu_name}" @ONLY)
	list(APPEND WOLFTV_MENU_OUTPUTS "${WOLFTV_MENU_OUT_DIR}/${menu_name}")
endforeach()

install(FILES ${WOLFTV_MENU_OUTPUTS}
	DESTINATION "${INSTALL_DEFAULT_MODDIR}/${MODNAME}/ui"
)
