cmake_minimum_required(VERSION 3.16)
project(NerevarineOrganizer VERSION 0.78 LANGUAGES CXX)

# A build configured without a type gets RelWithDebInfo: optimised, with line
# tables, so the frames of a crash block in the log resolve to file:line
# (addr2line -e <binary> <address - base>). Without a type the dev binary was
# -O0 with no debug info, and a crash named a function at best. CI and the
# release scripts name their build type explicitly.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# C++23 covers everything actually used here (std::expected, std::println).
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# -- Compiler warnings ------------------------------------------------
# Every target opts in through nrv_warnings(): the app, and each test in
# tests/CMakeLists.txt. -Werror is a cache option so the CI gates (ci.yml,
# scripts/sanitize.sh) are strict while a local build with a newer compiler
# that invents a new warning still goes through.
option(NRV_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
function(nrv_warnings target)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual
            -Wimplicit-fallthrough)
        if(NRV_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network Concurrent)

# -- Generated translation-key enum -----------------------------------
# Builds <build>/generated/translation_keys.h from translations/english.ini.
# The generator script is idempotent (mtime-based no-op when output is
# unchanged) so re-running CMake doesn't trigger spurious rebuilds.  The
# header underpins translator.h's T(Tk::some_key) overload, which makes
# misspelled translation keys a compile error.
set(TRANSLATION_ENUM_HEADER ${CMAKE_BINARY_DIR}/generated/translation_keys.h)
set(TRANSLATION_ENUM_SCRIPT ${CMAKE_SOURCE_DIR}/scripts/gen_translation_enum.sh)
set(TRANSLATION_ENUM_INPUT  ${CMAKE_SOURCE_DIR}/translations/english.ini)
add_custom_command(
    OUTPUT  ${TRANSLATION_ENUM_HEADER}
    COMMAND bash ${TRANSLATION_ENUM_SCRIPT}
                 ${TRANSLATION_ENUM_INPUT}
                 ${TRANSLATION_ENUM_HEADER}
    DEPENDS ${TRANSLATION_ENUM_INPUT} ${TRANSLATION_ENUM_SCRIPT}
    COMMENT "Generating translation_keys.h from english.ini"
    VERBATIM
)
add_custom_target(translation_keys_header
    DEPENDS ${TRANSLATION_ENUM_HEADER}
)

# -- Build identity ---------------------------------------------------
# <build>/generated/build_info.h: the git commit this binary is built from,
# for the log's session line and crash blocks (logging.cpp). Re-run on every
# build; the script rewrites the header only when the commit changes.
set(BUILD_INFO_HEADER ${CMAKE_BINARY_DIR}/generated/build_info.h)
add_custom_target(build_info_header
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${BUILD_INFO_HEADER}
            -P ${CMAKE_SOURCE_DIR}/cmake/build_info.cmake
    BYPRODUCTS ${BUILD_INFO_HEADER}
    COMMENT "Recording the git commit in build_info.h"
    VERBATIM
)

# Optional: qt6keychain for secure API-key storage (libsecret / KWallet /
# DPAPI backend).  When present, the Nexus API key is stored there instead
# of in plain-text QSettings.  When absent, the app falls back to QSettings
# so builds don't break on systems without the library.
find_package(Qt6Keychain QUIET)
if(Qt6Keychain_FOUND)
    message(STATUS "qt6keychain found - API key will be stored in the system keyring.")
else()
    message(STATUS "qt6keychain NOT found - API key falls back to plain-text QSettings.")
endif()

# Some distros (Arch/CachyOS) ship Qt6 compiled with -mno-direct-extern-access
# and propagate the flag through their mkspecs. It's GCC-only; clang
# (and therefore a clang-based build or clangd for LSP) errors on it.
# Strip it whenever the compiler isn't GCC so a clang build works too.
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    string(REPLACE "-mno-direct-extern-access" ""
           CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    string(REPLACE "-mno-direct-extern-access" ""
           CMAKE_C_FLAGS "${CMAKE_C_FLAGS}")
endif()

set(CORE_SOURCES
    src/prompts.cpp
    src/subprocess.cpp
    src/theme.cpp
    src/mainwindow.cpp
    src/mainwindow_install.cpp
    src/mainwindow_nexus.cpp
    src/mainwindow_config.cpp
    src/mainwindow_list.cpp
    src/mainwindow_setup.cpp
    src/mainwindow_games.cpp
    src/separatordialog.cpp
    src/modlistdelegate.cpp
    src/row_caption.cpp
    src/translator.cpp
    src/qt_strings.cpp
    src/standard_buttons.cpp
    src/fomodwizard.cpp
    src/fomod_copy.cpp
    src/fomod_hint.cpp
    src/fomod_choices.cpp
    src/file_pick.cpp
    src/game_store.cpp
    src/markup_protect.cpp
    src/pe_info.cpp
    src/game_runtime.cpp
    src/game_detect.cpp
    src/game_dlc.cpp
    src/skse_check.cpp
    src/kid_check.cpp
    src/vram_check.cpp
    src/save_check.cpp
    src/wine_path.cpp
    src/proton_tools.cpp
    src/tool_presets.cpp
    src/plugin_deleted.cpp
    src/caseless_fs.cpp
    src/lod_preflight.cpp
    src/lod_relevance.cpp
    src/tool_fetch.cpp
    src/tool_locate.cpp
    src/modlist_doctor.cpp
    src/process_log_dialog.cpp
    src/tool_runner.cpp
    src/lod_flow.cpp
    src/mod_aliases.cpp
    src/mod_match.cpp
    src/bain_hint.cpp
    src/fomod_install.cpp
    src/fomod_plan.cpp
    src/fomod_conditions.cpp
    src/fomod_facts.cpp
    src/steam_client.cpp
    src/install_job.cpp
    src/fomod_path.cpp
    src/fomod_scripts.cpp
    src/bain.cpp
    src/data_folder_choice.cpp
    src/bainwizard.cpp
    src/load_order_merge.cpp
    src/modentry.cpp
    src/deploy_flow.cpp
    src/import_flow.cpp
    src/library_flow.cpp
    src/import_formats.cpp
    src/umo_cache.cpp
    src/modlist_model.cpp
    src/modlistview.cpp
    src/modrow.cpp
    src/modlist_serializer.cpp
    src/modlist_summary.cpp
    src/modlist_summary_dialog.cpp
    src/pluginparser.cpp
    src/plugin_records.cpp
    src/plugin_strings.cpp
    src/vanilla_text.cpp
    src/translation_coverage.cpp
    src/translation_names.cpp
    src/enb_detect.cpp
    src/scan_overlay.cpp
    src/variant_picker.cpp
    src/firstrunwizard.cpp
    src/openmwconfigwriter.cpp
    src/openmw_paths.cpp
    src/opengothic.cpp
    src/nvrs.cpp
    src/fomod_fomm.cpp
    src/fommwizard.cpp
    src/kcd_mods.cpp
    src/ue4ss_mods.cpp
    src/gtav_mods.cpp
    src/mod_order_list.cpp
    src/game_visibility.cpp
    src/menu_search.cpp
    src/reshade_check.cpp
    src/store_scan.cpp
    src/download_watch.cpp
    src/proton_paths.cpp
    src/dll_overrides.cpp
    src/bethesda_deploy.cpp
    src/bethesda_loadorder.cpp
    src/root_routes.cpp
    src/bethesda_archives.cpp
    src/fear_archcfg.cpp
    src/bulk_check.cpp
    src/bethesda_custom_ini.cpp
    src/creations.cpp
    src/extract_errors.cpp
    src/archive_magic.cpp
    src/archive_policy.cpp
    src/log_triage.cpp
    src/log_triage_attrib.cpp
    src/log_triage_dialog.cpp
    src/plugin_collisions.cpp
    src/post_install.cpp
    src/placeholder_state.cpp
    src/mod_sharing.cpp
    src/asset_collisions.cpp
    src/modlist_sync_guard.cpp
    src/settings.cpp
    src/settings_migrations.cpp
    src/master_satisfaction.cpp
    src/bsareader.cpp
    src/safe_fs.cpp
    src/user_state_paths.cpp
    src/deps_resolver.cpp
    src/deps_snapshot.cpp
    src/dep_graph.cpp
    src/installcontroller.cpp
    src/install_layout.cpp
    src/mod_naming.cpp
    src/mod_cleanup.cpp
    src/modlist_io.cpp
    src/loadordercontroller.cpp
    src/nexusclient.cpp
    src/file_status.cpp
    src/nexuscontroller.cpp
    src/nxmurl.cpp
    src/downloadqueue.cpp
    src/download_integrity.cpp
    src/undo_stack.cpp
    src/zoom_controller.cpp
    src/filter_bar.cpp
    src/notify_banner.cpp
    src/column_header.cpp
    src/forbidden_mods.cpp
    src/game_profiles.cpp
    src/game_adapters.cpp
    src/ini_doc.cpp
    src/nexus_name.cpp
    src/conflict_scan.cpp
    src/conflict_direction.cpp
    src/game_match.cpp
    src/plugin_writer.cpp
    src/plugin_text.cpp
    src/target_language.cpp
    src/language_guess.cpp
    src/lore_overrides.cpp
    src/mod_package.cpp
    src/term_protect.cpp
    src/translation_rules.cpp
    src/google_translate.cpp
    src/libre_translate.cpp
    src/translation_store.cpp
    src/translation_progress.cpp
    src/translation_mod.cpp
    src/translate_dialog.cpp
    src/conflict_inspector.cpp
    src/deployment_report.cpp
    src/report_dialog.cpp
    src/reboot_check.cpp
    src/toolbar_customization.cpp
    src/scan_cache.cpp
    src/heroic_launch.cpp
    src/update_budget.cpp
    src/update_sweep.cpp
    src/scan_coordinator.cpp
    src/backup_manager.cpp
    src/backup_ops.cpp
    src/bulk_install_queue.cpp
    src/review_updates_dialog.cpp
    src/launch_env.cpp
    src/launch_warnings.cpp
    src/launch_watch.cpp
    src/modlist_sort.cpp
    src/send_to_dialog.cpp
    src/logging.cpp
    include/mainwindow.h
    include/mainwindow_internal.h
    include/theme.h
    include/undo_stack.h
    include/zoom_controller.h
    include/filter_bar.h
    include/notify_banner.h
    include/column_header.h
    include/forbidden_mods.h
    include/game_profiles.h
    include/game_adapter.h
    include/ini_doc.h
    include/nexus_name.h
    include/conflict_scan.h
    include/conflict_direction.h
    include/game_match.h
    include/plugin_records.h
    include/plugin_strings.h
    include/plugin_writer.h
    include/plugin_text.h
    include/target_language.h
    include/language_guess.h
    include/translation_names.h
    include/enb_detect.h
    include/lore_overrides.h
    include/mod_package.h
    include/term_protect.h
    include/translation_rules.h
    include/google_translate.h
    include/translation_store.h
    include/translation_mod.h
    include/translate_dialog.h
    include/scan_overlay.h
    include/variant_picker.h
    include/log_triage_attrib.h
    include/log_triage_dialog.h
    include/conflict_inspector.h
    include/deployment_report.h
    include/report_dialog.h
    include/reboot_check.h
    include/toolbar_customization.h
    include/scan_coordinator.h
    include/backup_manager.h
    include/backup_ops.h
    include/bulk_install_queue.h
    include/review_updates_dialog.h
    include/launch_ui.h
    include/launch_env.h
    include/launch_warnings.h
    include/modlist_sort.h
    include/send_to_dialog.h
    include/logging.h
    include/downloadqueue.h
    include/archive_policy.h
    include/download_integrity.h
    include/installcontroller.h
    include/install_layout.h
    include/loadordercontroller.h
    include/nexusclient.h
    include/nexuscontroller.h
    include/nxmurl.h
    include/separatordialog.h
    include/modlistdelegate.h
    include/row_caption.h
    include/fomodwizard.h
    include/fommwizard.h
    include/fomod_install.h
    include/fomod_plan.h
    include/fomod_conditions.h
    include/fomod_facts.h
    include/steam_client.h
    include/qt_strings.h
    include/standard_buttons.h
    include/install_job.h
    include/fs_progress.h
    include/fomod_path.h
    include/fomod_scripts.h
    include/bain.h
    include/bainwizard.h
    include/load_order_merge.h
    include/deploy_flow.h
    include/import_flow.h
    include/library_flow.h
    include/modlist_model.h
    include/modlistview.h
    include/modlist_serializer.h
    include/modlist_summary.h
    include/modlist_summary_dialog.h
    include/pluginparser.h
    include/post_install.h
    include/placeholder_state.h
    include/mod_sharing.h
    include/firstrunwizard.h
    include/fs_utils.h
    include/openmwconfigwriter.h
    include/openmw_paths.h
    include/kcd_mods.h
    include/ue4ss_mods.h
    include/gtav_mods.h
    include/mod_order_list.h
    include/game_visibility.h
    include/master_satisfaction.h
    include/bsareader.h
    include/safe_fs.h
    include/deps_resolver.h
    include/store_scan.h
    include/download_watch.h
    include/dep_graph.h
    include/settings.h
    include/wine_path.h
    include/proton_tools.h
    include/tool_presets.h
    include/plugin_deleted.h
    include/caseless_fs.h
    include/lod_preflight.h
    include/tool_fetch.h
    include/tool_locate.h
    include/modlist_doctor.h
    include/process_log_dialog.h
    include/tool_runner.h
    include/lod_flow.h
)

# Linux only. A Windows cross build (MXE) was carried for a while, unbuilt
# and untested, and was dropped; macOS was never supported.
if(NOT (UNIX AND NOT APPLE))
    message(FATAL_ERROR "Nerevarine Organizer builds on Linux only.")
endif()

# Everything but main() in a static library that the app and every test link.
# One compile per source (the per-test source lists compiled pluginparser.cpp
# seven times), and a test can no longer fail to link because its list missed
# the file a new function landed in.
#
# The usage requirements are PUBLIC on purpose: the include dirs, the Qt
# modules, the generated translation header and HAVE_QTKEYCHAIN reach every
# consumer, so a test lists nothing but its own file. resources.qrc stays on
# the executable: inside a static library a resource bundle's initializer is
# dropped by the linker unless something references it, and nothing does.
add_library(nerevarine_core STATIC ${CORE_SOURCES})
nrv_warnings(nerevarine_core)
target_include_directories(nerevarine_core PUBLIC
    include
    ${CMAKE_BINARY_DIR}/generated
)
add_dependencies(nerevarine_core translation_keys_header build_info_header)
target_link_libraries(nerevarine_core PUBLIC
    Qt6::Core
    Qt6::Widgets
    Qt6::Network
    Qt6::Concurrent
)

add_executable(nerevarine_organizer main.cpp resources.qrc)
nrv_warnings(nerevarine_organizer)
# The line tables a RelWithDebInfo build carries take the binary from 16 to
# 135 MB; zlib-compressed at link time they cost a third of that, and
# addr2line and gdb read them as they are.
target_link_options(nerevarine_organizer PRIVATE
    $<$<CONFIG:RelWithDebInfo>:-Wl,--compress-debug-sections=zlib>)
target_link_libraries(nerevarine_organizer PRIVATE nerevarine_core)

# Single-source the app version: main.cpp reads NR_APP_VERSION instead of
# hardcoding a literal, so project(... VERSION) above is the only place a
# release has to bump. Scoped to main.cpp so bumping it doesn't recompile the
# whole app.
set_property(SOURCE main.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS NR_APP_VERSION="${PROJECT_VERSION}")

# GCC 14 keeps std::print / std::println symbols in libstdc++exp.a; GCC 15
# promoted them into libstdc++. CI builds with GCC 14.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
        AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL "14"
        AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS "15")
    target_link_libraries(nerevarine_core PUBLIC stdc++exp)
endif()
if(Qt6Keychain_FOUND)
    target_link_libraries(nerevarine_core PUBLIC Qt6Keychain::Qt6Keychain)
    target_compile_definitions(nerevarine_core PUBLIC HAVE_QTKEYCHAIN)
endif()

# Keep function names in the dynamic symbol table so the crash handler's
# backtrace_symbols_fd() prints them instead of bare offsets. strip keeps
# .dynsym, so the AppImage's stripped binary stays readable too.
target_link_options(nerevarine_organizer PRIVATE -rdynamic)

# -- Post-build: copy runtime assets next to the binary ---

add_custom_command(TARGET nerevarine_organizer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/nerevarine_prefs.ini
        $<TARGET_FILE_DIR:nerevarine_organizer>/nerevarine_prefs.ini
    COMMENT "Copying nerevarine_prefs.ini to build directory"
)

add_custom_command(TARGET nerevarine_organizer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/translations
        $<TARGET_FILE_DIR:nerevarine_organizer>/translations
    COMMENT "Copying translations to build directory"
)

# -- Install rules ---

include(GNUInstallDirs)

install(TARGETS nerevarine_organizer
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY translations
    DESTINATION ${CMAKE_INSTALL_DATADIR}/nerevarine_organizer
)

install(FILES nerevarine_prefs.ini
    DESTINATION ${CMAKE_INSTALL_DATADIR}/nerevarine_organizer
)

# Linux-only: .desktop entry and icon
if(UNIX)
    install(FILES nerevarine_organizer.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
    )

    install(FILES assets/icons/cystal_full_0.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
        RENAME nerevarine_organizer.png
    )

    # Refresh desktop and icon caches after a direct install only. Under
    # DESTDIR (a distro package, the AppImage's AppDir) the caches would be
    # packaged too, and they index every app on the system: pacman refuses a
    # package whose mimeinfo.cache or icon-theme.cache is already on disk.
    # Package managers refresh them with their own hooks.
    install(CODE "
        if(\"\$ENV{DESTDIR}\" STREQUAL \"\")
            execute_process(COMMAND update-desktop-database
                \"${CMAKE_INSTALL_FULL_DATADIR}/applications\"
                ERROR_QUIET)
            execute_process(COMMAND gtk4-update-icon-cache -f -t
                \"${CMAKE_INSTALL_FULL_DATADIR}/icons/hicolor\"
                ERROR_QUIET)
        endif()
    ")
endif()

# -- Tests -------------------------------------------------------------
# After the library: each test is one source file linked against it.
enable_testing()
add_subdirectory(tests)
