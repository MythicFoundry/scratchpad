cmake_minimum_required(VERSION 3.16)
project(legacy-notepad VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Use static runtime for MSVC
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(LEGACY_NOTEPAD_WERROR "Treat warnings as errors" OFF)

if(MSVC)
    add_compile_options(/W4 /WX /permissive- /utf-8)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup")
else()
    add_compile_options(-Wall -Wextra -municode -Wno-error=missing-field-initializers)
    if(LEGACY_NOTEPAD_WERROR)
        add_compile_options(-Werror)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++ -mwindows")
    else()
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -mwindows")
    endif()
endif()

add_executable(legacy-notepad WIN32
    src/main.cpp
    src/core/globals.cpp
    src/core/encoding.cpp
    src/core/safe_write.cpp
    src/core/command_line.cpp
    src/core/draft_store.cpp
    src/lang/lang.cpp
    src/modules/theme.cpp
    src/modules/editor.cpp
    src/modules/file.cpp
    src/modules/recovery.cpp
    src/modules/ui.cpp
    src/modules/background.cpp
    src/modules/dialog.cpp
    src/modules/commands.cpp
    src/modules/menu.cpp
    src/modules/settings.cpp
    src/notepad.rc
)

# The product is Scratchpad: build the file as scratchpad.exe. The target keeps its old
# name, which scripts and docs use (cmake --build --target legacy-notepad).
set_target_properties(legacy-notepad PROPERTIES OUTPUT_NAME scratchpad)
target_include_directories(legacy-notepad PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/src/modules)
target_compile_definitions(legacy-notepad PRIVATE UNICODE _UNICODE)

target_link_libraries(legacy-notepad PRIVATE
    comctl32
    shlwapi
    comdlg32
    shell32
    ole32
    uuid
    gdiplus
    msimg32
    user32
    gdi32
    kernel32
    dwmapi
    uxtheme
)

# The application manifest (src/app.manifest) is embedded by src/notepad.rc as
# resource #1. Stop the MSVC linker from generating and embedding a second one.
set_property(SOURCE src/notepad.rc APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_SOURCE_DIR}/src/app.manifest)
if(MSVC)
    target_link_options(legacy-notepad PRIVATE /MANIFEST:NO)
endif()

if(NOT MSVC)
    target_link_options(legacy-notepad PRIVATE -mwindows -municode)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_link_options(legacy-notepad PRIVATE -static)
        target_link_libraries(legacy-notepad PRIVATE -static-libgcc -static-libstdc++)
    endif()
    if(CMAKE_STRIP)
        add_custom_command(TARGET legacy-notepad POST_BUILD COMMAND ${CMAKE_STRIP} --strip-all $<TARGET_FILE:legacy-notepad>)
    endif()
endif()

# Unit tests: windowless, console programs run by CTest.
enable_testing()
add_executable(encoding-tests
    tests/encoding_tests.cpp
    src/core/encoding.cpp
)
target_include_directories(encoding-tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(encoding-tests PRIVATE UNICODE _UNICODE)
# The application's linker flags select the GUI subsystem; the tests are console programs.
if(MSVC)
    target_link_options(encoding-tests PRIVATE /SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup)
else()
    target_link_options(encoding-tests PRIVATE -mconsole)
endif()
add_test(NAME encoding COMMAND encoding-tests)
set_tests_properties(encoding PROPERTIES LABELS unit)

add_executable(safe-write-tests
    tests/safe_write_tests.cpp
    src/core/safe_write.cpp
)
target_include_directories(safe-write-tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(safe-write-tests PRIVATE UNICODE _UNICODE)
target_link_libraries(safe-write-tests PRIVATE shell32 ole32)
if(MSVC)
    target_link_options(safe-write-tests PRIVATE /SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup)
else()
    target_link_options(safe-write-tests PRIVATE -mconsole)
endif()
add_test(NAME safe-write COMMAND safe-write-tests)
set_tests_properties(safe-write PROPERTIES LABELS unit)

add_executable(command-line-tests
    tests/command_line_tests.cpp
    src/core/command_line.cpp
)
target_include_directories(command-line-tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(command-line-tests PRIVATE UNICODE _UNICODE)
target_link_libraries(command-line-tests PRIVATE shell32)
if(MSVC)
    target_link_options(command-line-tests PRIVATE /SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup)
else()
    target_link_options(command-line-tests PRIVATE -mconsole)
endif()
add_test(NAME command-line COMMAND command-line-tests)
set_tests_properties(command-line PROPERTIES LABELS unit)

add_executable(draft-store-tests
    tests/draft_store_tests.cpp
    src/core/draft_store.cpp
)
target_include_directories(draft-store-tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(draft-store-tests PRIVATE UNICODE _UNICODE)
target_link_libraries(draft-store-tests PRIVATE ole32)
if(MSVC)
    target_link_options(draft-store-tests PRIVATE /SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup)
else()
    target_link_options(draft-store-tests PRIVATE -mconsole)
endif()
add_test(NAME draft-store COMMAND draft-store-tests)
set_tests_properties(draft-store PROPERTIES LABELS unit)

add_executable(recovery-schedule-tests
    tests/recovery_schedule_tests.cpp
)
target_include_directories(recovery-schedule-tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(recovery-schedule-tests PRIVATE UNICODE _UNICODE)
if(MSVC)
    target_link_options(recovery-schedule-tests PRIVATE /SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup)
else()
    target_link_options(recovery-schedule-tests PRIVATE -mconsole)
endif()
add_test(NAME recovery-schedule COMMAND recovery-schedule-tests)
set_tests_properties(recovery-schedule PROPERTIES LABELS unit)

# Installation
install(TARGETS legacy-notepad DESTINATION .)
install(FILES LICENSE README.md DESTINATION .)

# Installer / packaging (CPack with NSIS)
set(CPACK_GENERATOR "NSIS")
# The uninstall registry key is how a new installer finds the previous install and runs its
# uninstaller first (CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL). CPack's default is
# "<package name> <version>", which changes with every version, so an upgrade would miss the
# old install. Pin it to the key the 0.1.0 installers wrote, so every later version finds and
# replaces them. The package name and vendor stay as they were for the same reason.
set(CPACK_PACKAGE_NAME "legacy-notepad")
set(CPACK_PACKAGE_VENDOR "Legacy Notepad")
set(CPACK_PACKAGE_INSTALL_REGISTRY_KEY "legacy-notepad 0.1.0")
# New installs go to "Program Files\Scratchpad"; an upgrade removes the old folder's copy first.
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Scratchpad")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
if(CMAKE_GENERATOR_PLATFORM)
    set(CPACK_PACKAGE_FILE_NAME "scratchpad-${PROJECT_VERSION}-${CMAKE_GENERATOR_PLATFORM}")
else()
    set(CPACK_PACKAGE_FILE_NAME "scratchpad-${PROJECT_VERSION}")
endif()
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
set(CPACK_NSIS_DISPLAY_NAME "Scratchpad")
set(CPACK_NSIS_PACKAGE_NAME "Scratchpad")
set(CPACK_NSIS_URL_INFO_ABOUT "https://github.com/fromanan/scratchpad")
set(CPACK_NSIS_MODIFY_PATH ON)
set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
set(CPACK_NSIS_MUI_ICON "${CMAKE_SOURCE_DIR}/src/notepad.ico")
set(CPACK_NSIS_MUI_UNIICON "${CMAKE_SOURCE_DIR}/src/notepad.ico")

include(CPack)
