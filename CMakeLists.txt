cmake_minimum_required(VERSION 3.24)
project(BackupMaster VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT MSVC OR MSVC_VERSION LESS 1929 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "BackupMaster requires MSVC 19.29 or newer (x64)")
endif()
add_compile_options(/W4 /utf-8 "$<$<COMPILE_LANGUAGE:CXX>:/permissive->")
add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
find_package(GTest 1.14 CONFIG REQUIRED)

option(BM_ENABLE_VERIFY "Build standalone archive verification" ON)

set(core_sources
    src/core/automation/realtime_backup_service.cpp
    src/core/filesystem/windows_directory_watcher.cpp
    src/core/automation/retention_manager.cpp
    src/core/automation/backup_scheduler.cpp
    src/core/automation/execution_log.cpp
    src/core/automation/schedule_store.cpp
    src/core/automation/credential_store.cpp
    src/core/operations/backup/filter_engine.cpp
    src/core/filesystem/special_file_handler.cpp
    src/core/filesystem/metadata_service.cpp
    src/core/codec/stream/cipher_stream.cpp
    src/core/codec/crypto/aes_cbc_cipher.cpp
    src/core/codec/stream/compression_stream.cpp
    src/core/codec/compress/lz77_codec.cpp
    src/core/codec/compress/huffman_codec.cpp
    src/core/codec/compress/rle_codec.cpp
    src/core/operations/restore/restore_service.cpp
    src/core/operations/backup/backup_service.cpp
    src/core/operations/restore/restore_planner.cpp
    src/core/operations/backup/write_entries.cpp
    src/core/operations/restore/destination.cpp
    src/core/archive/bkm_writer.cpp
    src/core/archive/bkm_reader.cpp
    src/core/archive/bkm_format.cpp
    src/core/common/path_validator.cpp
    src/core/operations/backup/directory_scanner.cpp
    src/core/codec/crypto/checksum.cpp
    src/core/archive/stream/file_stream.cpp
    src/core/filesystem/file_system_adapter.cpp
)
if(BM_ENABLE_VERIFY)
    list(APPEND core_sources src/core/operations/verify/verify_service.cpp)
endif()
add_library(backup_core SHARED src/api/core.cpp src/api/execute.cpp src/api/automation.cpp ${core_sources})
if(BM_ENABLE_VERIFY)
    target_sources(backup_core PRIVATE src/api/verify.cpp)
else()
    target_compile_definitions(backup_core PUBLIC BM_DISABLE_VERIFY)
endif()
target_compile_definitions(backup_core PRIVATE BM_BUILD_DLL BM_VERSION="${PROJECT_VERSION}")
target_include_directories(backup_core PUBLIC include PRIVATE src)
target_link_libraries(backup_core PRIVATE OpenSSL::Crypto crypt32 kernel32 advapi32)

add_executable(backup_master src/cli/main.cpp src/cli/automation.cpp)
set_target_properties(backup_master PROPERTIES OUTPUT_NAME backup-master)
target_link_libraries(backup_master PRIVATE backup_core)

qt6_wrap_cpp(gui_moc src/gui/core_client.h)
set(gui_sources src/gui/core_client.cpp src/gui/main_window.cpp ${gui_moc})
add_executable(backup_master_gui WIN32 src/gui/main.cpp ${gui_sources})
set_target_properties(backup_master_gui PROPERTIES OUTPUT_NAME backup-master-gui)
target_link_libraries(backup_master_gui PRIVATE backup_core Qt6::Widgets)
add_custom_command(TARGET backup_master_gui POST_BUILD
    COMMAND "$<TARGET_FILE_DIR:Qt6::Core>/windeployqt.exe"
        --no-translations --no-compiler-runtime "$<TARGET_FILE:backup_master_gui>"
    VERBATIM)

enable_testing()
add_executable(backup_core_tests
    ${core_sources}
    tests/api_test.cpp
    $<$<BOOL:${BM_ENABLE_VERIFY}>:tests/verify_test.cpp>
    $<$<BOOL:${BM_ENABLE_VERIFY}>:tests/verify_api_test.cpp>
    tests/automatic_api_test.cpp
    tests/schedule_lock_test.cpp
    tests/realtime_test.cpp
    tests/watcher_test.cpp
    tests/retention_test.cpp
    tests/scheduler_test.cpp
    tests/execution_log_test.cpp
    tests/schedule_store_test.cpp
    tests/filter_test.cpp
    tests/metadata_test.cpp
    tests/aes_test.cpp
    tests/compression_stream_test.cpp
    tests/lz77_codec_test.cpp
    tests/huffman_codec_test.cpp
    tests/rle_codec_test.cpp
    tests/cli_test.cpp
    tests/gui_test.cpp
    ${gui_sources}
    tests/workflow_test.cpp
    tests/operation_test.cpp
    tests/archive_io_test.cpp
    tests/bkm_format_test.cpp
    tests/archive_types_test.cpp
    tests/byte_stream_test.cpp
    tests/c_header.c
    tests/checksum_test.cpp
    tests/error_test.cpp
    tests/filesystem_test.cpp
    tests/progress_test.cpp
    tests/scanner_test.cpp
    tests/task_coordinator_test.cpp
    tests/version_test.cpp
)
target_include_directories(backup_core_tests PRIVATE src)
add_dependencies(backup_core_tests backup_master backup_master_gui)
target_link_libraries(backup_core_tests PRIVATE backup_core GTest::gtest_main OpenSSL::Crypto crypt32 Qt6::Widgets)
include(GoogleTest)
gtest_discover_tests(backup_core_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 30
    TEST_LIST backup_test_cases)
set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/tests/scheduler_lock.cmake")
add_test(NAME cli_help COMMAND backup_master --help)
set_tests_properties(cli_help PROPERTIES PASS_REGULAR_EXPRESSION "backup-master")
add_test(NAME cli_missing_args COMMAND backup_master backup)
set_tests_properties(cli_missing_args PROPERTIES WILL_FAIL TRUE)
add_test(NAME gui_smoke COMMAND backup_master_gui --smoke-test)
set_tests_properties(gui_smoke PROPERTIES TIMEOUT 15 RESOURCE_LOCK backup_master_scheduler)
