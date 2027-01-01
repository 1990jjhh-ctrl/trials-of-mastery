find_package(nlohmann_json CONFIG REQUIRED)
find_package(SimpleIni CONFIG REQUIRED)

# Game-independent formula and configuration core.
add_library(tom_stats_core STATIC
    core/src/actor_lifecycle.cpp
    core/src/actor_stats.cpp
    core/src/address_library.cpp
    core/src/check.cpp
    core/src/code_scan.cpp
    core/src/config/configuration.cpp
    core/src/config/settings.cpp
    core/src/config/table_reader.cpp
    core/src/config/tables.cpp
    core/src/csf_skills.cpp
    core/src/curve.cpp
    core/src/curve_parse.cpp
    core/src/effects.cpp
    core/src/kept_record.cpp
    core/src/level_up_batch.cpp
    core/src/persistence.cpp
    core/src/skill_level_ups.cpp
    core/src/skill_xp.cpp
    core/src/stat_box_format.cpp
    core/src/stat_box_key.cpp
    core/src/stat_box_model.cpp
    core/src/stat_box_sections.cpp
    core/src/stat_registry.cpp
    core/src/stats_service.cpp
    core/src/stat_value.cpp
    core/src/table_folder.cpp
    core/src/table_merge.cpp
    core/src/training.cpp
    core/src/xp_modifiers.cpp
)
target_include_directories(tom_stats_core PUBLIC core/include)
target_link_libraries(tom_stats_core
    PUBLIC nlohmann_json::nlohmann_json
    PRIVATE SimpleIni::SimpleIni
)
tom_enable_warnings(tom_stats_core)

if(TOM_BUILD_TESTS)
    find_package(Catch2 3 CONFIG REQUIRED)
    include(Catch)

    add_executable(tom_stats_core_tests
        tests/unit/actor_lifecycle_test.cpp
        tests/unit/actor_stats_test.cpp
        tests/unit/address_library_test.cpp
        tests/unit/av_application_test.cpp
        tests/unit/check_test.cpp
        tests/unit/code_scan_test.cpp
        tests/unit/configuration_test.cpp
        tests/unit/csf_skills_test.cpp
        tests/unit/curve_parse_test.cpp
        tests/unit/curve_test.cpp
        tests/unit/default_tables_test.cpp
        tests/unit/effects_test.cpp
        tests/unit/json_schema.cpp
        tests/unit/kept_record_test.cpp
        tests/unit/level_up_batch_test.cpp
        tests/unit/persistence_test.cpp
        tests/unit/settings_test.cpp
        tests/unit/skill_level_ups_test.cpp
        tests/unit/skill_xp_test.cpp
        tests/unit/stat_box_format_test.cpp
        tests/unit/stat_box_key_test.cpp
        tests/unit/stat_box_model_test.cpp
        tests/unit/stat_box_sections_test.cpp
        tests/unit/stat_registry_test.cpp
        tests/unit/stats_service_crit_test.cpp
        tests/unit/stats_service_events_test.cpp
        tests/unit/stats_service_level_up_test.cpp
        tests/unit/stats_service_progression_test.cpp
        tests/unit/stats_service_save_state_test.cpp
        tests/unit/stats_service_test.cpp
        tests/unit/stats_service_training_test.cpp
        tests/unit/stat_value_test.cpp
        tests/unit/table_folder_test.cpp
        tests/unit/table_merge_test.cpp
        tests/unit/tables_test.cpp
        tests/unit/training_test.cpp
        tests/unit/xp_modifiers_test.cpp
    )
    target_link_libraries(tom_stats_core_tests PRIVATE tom_stats_core Catch2::Catch2WithMain)
    # The shipped INI and tables, which the tests load as they are.
    target_compile_definitions(tom_stats_core_tests PRIVATE TOM_STATS_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
    tom_enable_warnings(tom_stats_core_tests)
    catch_discover_tests(tom_stats_core_tests)
endif()

if(TOM_BUILD_PLUGIN)
    add_library(tom_stats_plugin SHARED
        plugin/src/ActorLifecycle.cpp
        plugin/src/AddressLibrary.cpp
        plugin/src/AvApplier.cpp
        plugin/src/BreathDuration.cpp
        plugin/src/CritChance.cpp
        plugin/src/CsfSkills.cpp
        plugin/src/DamageRedirection.cpp
        plugin/src/FallDamage.cpp
        plugin/src/GameConfig.cpp
        plugin/src/HookSites.cpp
        plugin/src/LevelUpHook.cpp
        plugin/src/LevelUps.cpp
        plugin/src/main.cpp
        plugin/src/MessageBox.cpp
        plugin/src/Messaging.cpp
        plugin/src/Serialization.cpp
        plugin/src/Service.cpp
        plugin/src/SkillTraining.cpp
        plugin/src/SkillXp.cpp
        plugin/src/StatBox.cpp
        plugin/src/StatMenu.cpp
    )
    # A test build for the in-game checks (plugin/src/TestHooks.h): on in the
    # plugin-test preset only, never for a release.
    option(TOM_STATS_TEST_HOOKS "Build the Stats plugin with the hooks of the in-game checks" OFF)
    if(TOM_STATS_TEST_HOOKS)
        target_sources(tom_stats_plugin PRIVATE plugin/src/TestHooks.cpp plugin/src/TestStatMenu.cpp)
    else()
        target_sources(tom_stats_plugin PRIVATE plugin/src/NoTestHooks.cpp)
    endif()
    set_target_properties(tom_stats_plugin PROPERTIES OUTPUT_NAME "trials-of-mastery-stats")
    target_precompile_headers(tom_stats_plugin PRIVATE plugin/src/PCH.h)
    target_link_libraries(tom_stats_plugin PRIVATE tom_stats_core CommonLibSSE::CommonLibSSE)
    # SKSE plugin version data. Addresses come from the Address Library, so one
    # DLL covers every AE runtime (docs/PRD.md#4-shared-constraints).
    #
    # The default StructCompatibility (Independent, SKSE's NoStructUse) is a
    # deliberate claim: the DLL loads on both sides of 1.6.629, where some game
    # struct layouts changed. It stays true only while every member whose
    # layout differs between runtimes is reached through CommonLibSSE-NG's
    # runtime accessors, never by a fixed offset.
    target_commonlibsse_properties(tom_stats_plugin
        NAME "trials-of-mastery-stats"
        AUTHOR "Joel Hirsbrunner"
        USE_ADDRESS_LIBRARY
    )
    tom_enable_warnings(tom_stats_plugin)
    # The stat menu's movie, which the repository holds built (menu/build-swf.sh),
    # in the package folder's layout (docs/stats/PLAN.md, assumption 2).
    install(FILES menu/stat-menu.swf DESTINATION Interface/trials-of-mastery COMPONENT trials-of-mastery)
endif()
