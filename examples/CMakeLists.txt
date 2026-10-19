# Examples: logger demo + hello_plugin

# ============================================================
# 示例：日志 demo + 示例插件
# ============================================================
add_executable(logger_demo ${CMAKE_CURRENT_SOURCE_DIR}/logger_demo.c ${PROJECT_SOURCE_DIR}/src/utils/logger.c)
target_include_directories(logger_demo PRIVATE "${PROJECT_SOURCE_DIR}/src")
set_target_properties(logger_demo PROPERTIES WIN32_EXECUTABLE FALSE)

add_library(hello_plugin SHARED ${CMAKE_CURRENT_SOURCE_DIR}/hello_plugin.c)
target_include_directories(hello_plugin PRIVATE
    "${PROJECT_SOURCE_DIR}/sdk" "${PROJECT_SOURCE_DIR}/src")
if(NOT WIN32)
    set_target_properties(hello_plugin PROPERTIES PREFIX "")
endif()
set_target_properties(hello_plugin PROPERTIES OUTPUT_NAME "hello_plugin")
add_dependencies(hello_plugin yiacore)
add_custom_command(TARGET hello_plugin POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${YIA_PLUGIN_OUTPUT_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:hello_plugin>" "${YIA_PLUGIN_OUTPUT_DIR}")


