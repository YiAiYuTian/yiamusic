# CTest unit tests

# 单元测试
# ============================================================
if(YIA_ENABLE_TESTS)
    include(CTest)
    if(BUILD_TESTING)
        add_executable(yia_tests
            ${CMAKE_CURRENT_SOURCE_DIR}/test_main.c
            ${PROJECT_SOURCE_DIR}/src/utils/utils.c
            ${PROJECT_SOURCE_DIR}/src/utils/hash.c
            ${PROJECT_SOURCE_DIR}/src/utils/array.c
            ${PROJECT_SOURCE_DIR}/src/utils/std.c

            ${PROJECT_SOURCE_DIR}/src/utils/memory.c
            ${PROJECT_SOURCE_DIR}/src/utils/logger.c
            ${PROJECT_SOURCE_DIR}/src/config/config.c
            ${PROJECT_SOURCE_DIR}/src/config/settings.c
            ${PROJECT_SOURCE_DIR}/src/app/theme.c
            ${PROJECT_SOURCE_DIR}/src/audio/lyrics.c)
        target_include_directories(yia_tests PRIVATE
            "${PROJECT_SOURCE_DIR}/src"
            "${PROJECT_SOURCE_DIR}/sdk")
        target_link_libraries(yia_tests PRIVATE ${YIA_SDL3} ${YIA_PLATFORM_LIBS})
        add_test(NAME yia_tests COMMAND yia_tests)
    endif()
endif()

