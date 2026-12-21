FILE(GLOB_RECURSE app_sources ${CMAKE_CURRENT_SOURCE_DIR}/*.*)

idf_component_register(SRCS ${app_sources}
                    INCLUDE_DIRS "."
                    REQUIRES jomjol_image_proc jomjol_logfile jomjol_flowcontroll jomjol_helper)

# The firmware is built with -Os (CONFIG_COMPILER_OPTIMIZATION_SIZE), but the tensor input
# conversion and the model handling run for every ROI of every round.
# -O2 gives a significant speedup here; the flash overhead is limited to this component.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
