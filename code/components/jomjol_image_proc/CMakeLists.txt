FILE(GLOB_RECURSE app_sources ${CMAKE_CURRENT_SOURCE_DIR}/*.*)

idf_component_register(SRCS ${app_sources}
                    INCLUDE_DIRS "."
                    REQUIRES jomjol_helper jomjol_logfile esp_http_server jomjol_fileserver_ota)

# The firmware is built with -Os (CONFIG_COMPILER_OPTIMIZATION_SIZE), but the template matching,
# rotation and cut paths in this component are the hot loops of every round.
# -O2 gives a significant speedup here; the flash overhead is limited to this component.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
