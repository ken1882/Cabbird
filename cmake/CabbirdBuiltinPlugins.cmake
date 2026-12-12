# Built-in package declarations. cabbird_add_plugin owns staging and installation.

if(CABBIRD_BUILD_BUILTIN_PLUGINS)
cabbird_add_plugin(RouteCapture
    SOURCES plugins/RouteCapture/plugin.cpp
        plugins/RouteCapture/common/src/kibo_points.cpp
        plugins/RouteCapture/common/src/managed.cpp
        plugins/RouteCapture/common/src/teleport.cpp
    MANIFEST plugins/RouteCapture/manifest.json
    PACKAGE_NAME RouteCapture)
target_include_directories(RouteCapture PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins/RouteCapture/common/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/RouteCapture")
target_link_libraries(RouteCapture PRIVATE nlohmann_json::nlohmann_json advapi32)
target_compile_options(RouteCapture PRIVATE /utf-8)

# Embed the same catalog data shipped in the package. A clone builds without
# an external dump, data checkout, Python installation or another CMake project.
set(route_directory "${CMAKE_CURRENT_SOURCE_DIR}/plugins/RouteCapture/assets/data")
file(GLOB route_assets CONFIGURE_DEPENDS "${route_directory}/*.tsv")
set(route_header "${CMAKE_CURRENT_BINARY_DIR}/generated/RouteCapture/azur/embedded_data.hpp")
add_custom_command(OUTPUT "${route_header}"
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${route_directory}"
        "-DOUTPUT=${route_header}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedRouteCaptureSources.cmake"
    DEPENDS ${route_assets} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedRouteCaptureSources.cmake"
    VERBATIM)
target_sources(RouteCapture PRIVATE "${route_header}")

# The RouteCapture sources with the work kibo tabs instead of the lists, as a plugin of its own.
cabbird_add_plugin(WorkKibo
    SOURCES plugins/WorkKibo/plugin.cpp
        plugins/RouteCapture/common/src/kibo_points.cpp
        plugins/RouteCapture/common/src/managed.cpp
        plugins/RouteCapture/common/src/teleport.cpp
    MANIFEST plugins/WorkKibo/manifest.json
    PACKAGE_NAME WorkKibo)
target_include_directories(WorkKibo PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins/RouteCapture"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins/RouteCapture/common/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/RouteCapture"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/WorkKibo")
target_link_libraries(WorkKibo PRIVATE nlohmann_json::nlohmann_json advapi32)
target_compile_options(WorkKibo PRIVATE /utf-8)
set(work_directory "${CMAKE_CURRENT_SOURCE_DIR}/plugins/WorkKibo/assets/data")
file(GLOB work_assets CONFIGURE_DEPENDS "${work_directory}/*.tsv")
set(work_header "${CMAKE_CURRENT_BINARY_DIR}/generated/WorkKibo/azur/work_data.hpp")
add_custom_command(OUTPUT "${work_header}"
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${work_directory}"
        "-DOUTPUT=${work_header}" "-DNAMESPACE=work_sources"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedRouteCaptureSources.cmake"
    DEPENDS ${work_assets} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedRouteCaptureSources.cmake"
    VERBATIM)
target_sources(WorkKibo PRIVATE "${work_header}")
# One target generates the shared header; the other waits for it.
add_dependencies(WorkKibo RouteCapture)

# The RouteCapture sources with a patrol of the boss spawn points instead of the route planner.
cabbird_add_plugin(BossKibo
    SOURCES plugins/BossKibo/plugin.cpp
        plugins/RouteCapture/common/src/kibo_points.cpp
        plugins/RouteCapture/common/src/managed.cpp
        plugins/RouteCapture/common/src/teleport.cpp
    MANIFEST plugins/BossKibo/manifest.json
    PACKAGE_NAME BossKibo)
target_include_directories(BossKibo PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins/RouteCapture"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins/RouteCapture/common/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/RouteCapture")
target_link_libraries(BossKibo PRIVATE nlohmann_json::nlohmann_json advapi32)
target_compile_options(BossKibo PRIVATE /utf-8)
add_dependencies(BossKibo RouteCapture)

cabbird_add_plugin(HomeInventory
    SOURCES plugins/HomeInventory/plugin.cpp plugins/HomeInventory/release_assist.cpp
        plugins/HomeInventory/release_scan.cpp
    MANIFEST plugins/HomeInventory/manifest.json
    PACKAGE_NAME HomeInventory)
target_link_libraries(HomeInventory PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(HomeInventory PRIVATE /utf-8)
cabbird_add_plugin(HomeKiboPlanner
    SOURCES plugins/HomeKiboPlanner/plugin.cpp
            plugins/HomeKiboPlanner/home_plan.cpp
            plugins/HomeKiboPlanner/home_scan.cpp
            plugins/HomeKiboPlanner/home_dispatch.cpp
            plugins/HomeKiboPlanner/home_mcp.cpp
    MANIFEST plugins/HomeKiboPlanner/manifest.json
    PACKAGE_NAME HomeKiboPlanner)
target_link_libraries(HomeKiboPlanner PRIVATE nlohmann_json::nlohmann_json)
get_target_property(home_kibo_compile_options HomeKiboPlanner COMPILE_OPTIONS)
list(REMOVE_ITEM home_kibo_compile_options /EHsc)
set_property(TARGET HomeKiboPlanner PROPERTY COMPILE_OPTIONS "${home_kibo_compile_options}")
target_compile_options(HomeKiboPlanner PRIVATE /utf-8 /EHa)
set_property(TARGET HomeKiboPlanner PROPERTY DISABLE_PRECOMPILE_HEADERS ON)

cabbird_add_plugin(HomeAutomation
    SOURCES plugins/HomeAutomation/plugin.cpp
    MANIFEST plugins/HomeAutomation/manifest.json
    PACKAGE_NAME HomeAutomation)
target_link_libraries(HomeAutomation PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(HomeAutomation PRIVATE /utf-8)
cabbird_add_plugin(DormOutfit
    SOURCES plugins/DormOutfit/plugin.cpp
    MANIFEST plugins/DormOutfit/manifest.json
    PACKAGE_NAME DormOutfit)
target_link_libraries(DormOutfit PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(DormOutfit PRIVATE /utf-8)
cabbird_add_plugin(WorldTools
    SOURCES plugins/WorldTools/plugin.cpp
    MANIFEST plugins/WorldTools/manifest.json
    PACKAGE_NAME WorldTools)
target_link_libraries(WorldTools PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(WorldTools PRIVATE /utf-8)
cabbird_add_plugin(AutoShop
    SOURCES plugins/AutoShop/plugin.cpp
    MANIFEST plugins/AutoShop/manifest.json
    PACKAGE_NAME AutoShop)
target_link_libraries(AutoShop PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(EasyRotation
    SOURCES plugins/EasyRotation/plugin.cpp
    MANIFEST plugins/EasyRotation/manifest.json
    PACKAGE_NAME EasyRotation)
target_link_libraries(EasyRotation PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(CombatTools
    SOURCES plugins/CombatTools/plugin.cpp
    MANIFEST plugins/CombatTools/manifest.json
    PACKAGE_NAME CombatTools)
target_link_libraries(CombatTools PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(CombatTools PRIVATE /utf-8)

cabbird_add_plugin(AppearanceTools
    SOURCES plugins/AppearanceTools/plugin.cpp plugins/AppearanceTools/runtime.cpp
        plugins/AppearanceTools/world.cpp plugins/AppearanceTools/world_dorm.cpp
        plugins/AppearanceTools/world_wardrobe.cpp
    MANIFEST plugins/AppearanceTools/manifest.json
    PACKAGE_NAME AppearanceTools)
target_link_libraries(AppearanceTools PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(AppearanceTools PRIVATE /utf-8)

cabbird_add_plugin(ExplorationTools
    SOURCES plugins/ExplorationTools/plugin.cpp
    MANIFEST plugins/ExplorationTools/manifest.json
    PACKAGE_NAME ExplorationTools)
target_link_libraries(ExplorationTools PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(ExplorationTools PRIVATE /utf-8)

cabbird_add_plugin(LuaConsole
    SOURCES plugins/LuaConsole/plugin.cpp
    MANIFEST plugins/LuaConsole/manifest.json
    PACKAGE_NAME LuaConsole)
target_link_libraries(LuaConsole PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(LuaConsole PRIVATE /utf-8)

cabbird_add_plugin(TrialKibo
    SOURCES plugins/TrialKibo/plugin.cpp
    MANIFEST plugins/TrialKibo/manifest.json
    PACKAGE_NAME TrialKibo)
target_link_libraries(TrialKibo PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(TrialKibo PRIVATE /utf-8)

cabbird_add_plugin(EntityOverlay
    SOURCES plugins/EntityOverlay/plugin.cpp
    MANIFEST plugins/EntityOverlay/manifest.json
    PACKAGE_NAME EntityOverlay)
target_link_libraries(EntityOverlay PRIVATE nlohmann_json::nlohmann_json)

if(WIN32)
    target_link_libraries(EntityOverlay PRIVATE bcrypt)
endif()

cabbird_add_plugin(UnityDump
    SOURCES plugins/UnityDump/plugin.cpp
    MANIFEST plugins/UnityDump/manifest.json
    PACKAGE_NAME UnityDump)
target_link_libraries(UnityDump PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(StatusBar
    SOURCES plugins/StatusBar/plugin.cpp
    MANIFEST plugins/StatusBar/manifest.json
    PACKAGE_NAME StatusBar)
target_link_libraries(StatusBar PRIVATE nlohmann_json::nlohmann_json pdh)

cabbird_add_plugin(FakeUID
    SOURCES plugins/FakeUID/plugin.cpp plugins/FakeUID/uid_runtime.cpp
    MANIFEST plugins/FakeUID/manifest.json
    PACKAGE_NAME FakeUID)
target_link_libraries(FakeUID PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(FakeUID PRIVATE /utf-8)

cabbird_add_plugin(PlayerTeleport
    SOURCES plugins/PlayerTeleport/plugin.cpp
    MANIFEST plugins/PlayerTeleport/manifest.json
    PACKAGE_NAME PlayerTeleport)
target_link_libraries(PlayerTeleport PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(PlayerTeleport PRIVATE shell32)

cabbird_add_plugin(DamageReplay
    SOURCES plugins/DamageReplay/plugin.cpp
    MANIFEST plugins/DamageReplay/manifest.json
    PACKAGE_NAME DamageReplay)

target_link_libraries(DamageReplay PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(MoveSpeed
    SOURCES plugins/MoveSpeed/plugin.cpp
    MANIFEST plugins/MoveSpeed/manifest.json
    PACKAGE_NAME MoveSpeed)

target_link_libraries(MoveSpeed PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(StoryTools
    SOURCES plugins/StoryTools/plugin.cpp
    MANIFEST plugins/StoryTools/manifest.json
    PACKAGE_NAME StoryTools)
target_link_libraries(StoryTools PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(EntityTeleport
    SOURCES plugins/EntityTeleport/plugin.cpp
    MANIFEST plugins/EntityTeleport/manifest.json
    PACKAGE_NAME EntityTeleport)
target_link_libraries(EntityTeleport PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(FreeFlight
    SOURCES plugins/FreeFlight/plugin.cpp
    MANIFEST plugins/FreeFlight/manifest.json
    PACKAGE_NAME FreeFlight)
target_link_libraries(FreeFlight PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(GodMode
    SOURCES plugins/GodMode/plugin.cpp
    MANIFEST plugins/GodMode/manifest.json
    PACKAGE_NAME GodMode)

target_link_libraries(GodMode PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(BuffTools
    SOURCES plugins/BuffTools/plugin.cpp
    MANIFEST plugins/BuffTools/manifest.json
    PACKAGE_NAME BuffTools)
target_link_libraries(BuffTools PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(BackgroundMute
    SOURCES plugins/BackgroundMute/plugin.cpp
    MANIFEST plugins/BackgroundMute/manifest.json
    PACKAGE_NAME BackgroundMute)
target_link_libraries(BackgroundMute PRIVATE ole32)
target_compile_options(BackgroundMute PRIVATE /utf-8)

cabbird_add_plugin(NoCameraFade
    SOURCES plugins/NoCameraFade/plugin.cpp
    MANIFEST plugins/NoCameraFade/manifest.json
    PACKAGE_NAME NoCameraFade)

target_link_libraries(NoCameraFade PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(NoCameraFade PRIVATE /utf-8)

cabbird_add_plugin(SpecialKiboMarkers
    SOURCES plugins/SpecialKiboMarkers/plugin.cpp plugins/SpecialKiboMarkers/map_scan.cpp
    MANIFEST plugins/SpecialKiboMarkers/manifest.json
    PACKAGE_NAME SpecialKiboMarkers)
target_link_libraries(SpecialKiboMarkers PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(MapMarkers
    SOURCES plugins/MapMarkers/plugin.cpp
    MANIFEST plugins/MapMarkers/manifest.json
    PACKAGE_NAME MapMarkers)
target_link_libraries(MapMarkers PRIVATE nlohmann_json::nlohmann_json)
# Guarded map reads may fault inside nested IL2CPP calls while holding GC roots.
# Use asynchronous exception unwinding so those roots release on access violations.
get_target_property(map_markers_compile_options MapMarkers COMPILE_OPTIONS)
list(REMOVE_ITEM map_markers_compile_options /EHsc)
set_property(TARGET MapMarkers PROPERTY COMPILE_OPTIONS "${map_markers_compile_options}")
target_compile_options(MapMarkers PRIVATE /utf-8 /EHa)
# The shared plugin PCH uses /EHsc and cannot share this exception model.
set_property(TARGET MapMarkers PROPERTY DISABLE_PRECOMPILE_HEADERS ON)

cabbird_add_plugin(RarityScan
    SOURCES plugins/RarityScan/plugin.cpp plugins/RarityScan/pet_catch.cpp
    MANIFEST plugins/RarityScan/manifest.json
    PACKAGE_NAME RarityScan)
target_link_libraries(RarityScan PRIVATE nlohmann_json::nlohmann_json)
# The restored scan owns managed roots that must unwind after an SEH fault.
get_target_property(rarity_scan_compile_options RarityScan COMPILE_OPTIONS)
list(REMOVE_ITEM rarity_scan_compile_options /EHsc)
set_property(TARGET RarityScan PROPERTY COMPILE_OPTIONS "${rarity_scan_compile_options}")
target_compile_options(RarityScan PRIVATE /utf-8 /EHa)
# The shared plugin PCH uses /EHsc and cannot share this exception model.
set_property(TARGET RarityScan PROPERTY DISABLE_PRECOMPILE_HEADERS ON)

cabbird_add_plugin(Collectibles
    SOURCES plugins/Collectibles/plugin.cpp
    MANIFEST plugins/Collectibles/manifest.json
    PACKAGE_NAME Collectibles)
target_link_libraries(Collectibles PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(KiboRelease
    SOURCES plugins/KiboRelease/plugin.cpp
            plugins/KiboRelease/release_assist.cpp
            plugins/KiboRelease/release_scan.cpp
    MANIFEST plugins/KiboRelease/manifest.json
    PACKAGE_NAME KiboRelease)
target_link_libraries(KiboRelease PRIVATE nlohmann_json::nlohmann_json)
cabbird_add_plugin(BetterPose
    SOURCES plugins/BetterPose/plugin.cpp plugins/BetterPose/mmd_retarget.cpp
    MANIFEST plugins/BetterPose/manifest.json
    PACKAGE_NAME BetterPose)
target_link_libraries(BetterPose PRIVATE nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(BetterPose PRIVATE ole32 shell32 uuid winmm)
endif()
target_compile_options(BetterPose PRIVATE /utf-8)

cabbird_add_plugin(CameraTools
    SOURCES plugins/CameraTools/plugin.cpp
    MANIFEST plugins/CameraTools/manifest.json
    PACKAGE_NAME CameraTools)
target_link_libraries(CameraTools PRIVATE nlohmann_json::nlohmann_json)
target_compile_options(CameraTools PRIVATE /utf-8)

cabbird_add_plugin(FirstPerson
    SOURCES plugins/FirstPerson/plugin.cpp
    MANIFEST plugins/FirstPerson/manifest.json
    PACKAGE_NAME FirstPerson)
target_link_libraries(FirstPerson PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(NoSkillCD
    SOURCES plugins/NoSkillCD/plugin.cpp
    MANIFEST plugins/NoSkillCD/manifest.json
    PACKAGE_NAME NoSkillCD)

target_link_libraries(NoSkillCD PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(AutoPuzzle
    SOURCES plugins/AutoPuzzle/plugin.cpp
    MANIFEST plugins/AutoPuzzle/manifest.json
    PACKAGE_NAME AutoPuzzle)
target_link_libraries(AutoPuzzle PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(AutoLoot
    SOURCES plugins/AutoLoot/plugin.cpp
    MANIFEST plugins/AutoLoot/manifest.json
    PACKAGE_NAME AutoLoot)
target_link_libraries(AutoLoot PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(FpsUnlock
    SOURCES plugins/FpsUnlock/plugin.cpp
    MANIFEST plugins/FpsUnlock/manifest.json
    PACKAGE_NAME FpsUnlock)
target_link_libraries(FpsUnlock PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(GlobalSpeed
    SOURCES plugins/GlobalSpeed/plugin.cpp
    MANIFEST plugins/GlobalSpeed/manifest.json
    PACKAGE_NAME GlobalSpeed)
target_link_libraries(GlobalSpeed PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(CharacterScale
    SOURCES plugins/CharacterScale/plugin.cpp
    MANIFEST plugins/CharacterScale/manifest.json
    PACKAGE_NAME CharacterScale)
target_link_libraries(CharacterScale PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(AlwaysCrit
    SOURCES plugins/AlwaysCrit/plugin.cpp
    MANIFEST plugins/AlwaysCrit/manifest.json
    PACKAGE_NAME AlwaysCrit)
target_link_libraries(AlwaysCrit PRIVATE nlohmann_json::nlohmann_json)

cabbird_add_plugin(KeepOneHp
    SOURCES plugins/KeepOneHp/plugin.cpp
    MANIFEST plugins/KeepOneHp/manifest.json
    PACKAGE_NAME KeepOneHp)
target_link_libraries(KeepOneHp PRIVATE nlohmann_json::nlohmann_json)

if(MSVC AND CABBIRD_ENABLE_PLUGIN_PCH)
    # Shared precompiled header for in-tree builtin plugins (omitting <windows.h>
    # so plugins keep full control over Win32 header inclusion order).
    get_property(_cabbird_pch_targets GLOBAL PROPERTY CABBIRD_RELEASE_PLUGIN_TARGETS)
    set(_cabbird_pch_json_targets)
    set(_cabbird_pch_std_targets)
    foreach(_cabbird_pch_target IN LISTS _cabbird_pch_targets)
        get_target_property(_cabbird_pch_links ${_cabbird_pch_target} LINK_LIBRARIES)
        if(_cabbird_pch_links MATCHES "nlohmann_json")
            list(APPEND _cabbird_pch_json_targets ${_cabbird_pch_target})
        else()
            list(APPEND _cabbird_pch_std_targets ${_cabbird_pch_target})
        endif()
    endforeach()
    set(CABBIRD_PLUGIN_PCH_STUB "${CABBIRD_GENERATED_DIR}/cabbird_plugin_pch_stub.cpp")
    if(NOT EXISTS "${CABBIRD_PLUGIN_PCH_STUB}")
        file(WRITE "${CABBIRD_PLUGIN_PCH_STUB}" "namespace { int cabbird_pch_stub = 0; }\n")
    endif()
    set(_cabbird_pch_common_headers
        $<$<COMPILE_LANGUAGE:CXX>:<algorithm>>
        $<$<COMPILE_LANGUAGE:CXX>:<array>>
        $<$<COMPILE_LANGUAGE:CXX>:<atomic>>
        $<$<COMPILE_LANGUAGE:CXX>:<chrono>>
        $<$<COMPILE_LANGUAGE:CXX>:<cstdint>>
        $<$<COMPILE_LANGUAGE:CXX>:<cstring>>
        $<$<COMPILE_LANGUAGE:CXX>:<filesystem>>
        $<$<COMPILE_LANGUAGE:CXX>:<map>>
        $<$<COMPILE_LANGUAGE:CXX>:<memory>>
        $<$<COMPILE_LANGUAGE:CXX>:<mutex>>
        $<$<COMPILE_LANGUAGE:CXX>:<optional>>
        $<$<COMPILE_LANGUAGE:CXX>:<set>>
        $<$<COMPILE_LANGUAGE:CXX>:<string>>
        $<$<COMPILE_LANGUAGE:CXX>:<string_view>>
        $<$<COMPILE_LANGUAGE:CXX>:<unordered_map>>
        $<$<COMPILE_LANGUAGE:CXX>:<unordered_set>>
        $<$<COMPILE_LANGUAGE:CXX>:<vector>>
        $<$<COMPILE_LANGUAGE:CXX>:<cabbird/sdk/cpp.hpp>>
        $<$<COMPILE_LANGUAGE:CXX>:<cabbird/sdk/localization.hpp>>
        $<$<COMPILE_LANGUAGE:CXX>:<cabbird/sdk/profile.hpp>>)
    if(_cabbird_pch_json_targets)
        add_library(cabbird_pch_plugin_json STATIC "${CABBIRD_PLUGIN_PCH_STUB}")
        target_link_libraries(cabbird_pch_plugin_json PRIVATE Cabbird::sdk nlohmann_json::nlohmann_json)
        target_compile_options(cabbird_pch_plugin_json PRIVATE
            /W4
            $<$<COMPILE_LANGUAGE:CXX>:/Zc:threadSafeInit->
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->
            /EHsc)
        target_precompile_headers(cabbird_pch_plugin_json PRIVATE
            ${_cabbird_pch_common_headers}
            $<$<COMPILE_LANGUAGE:CXX>:<nlohmann/json.hpp>>)
        foreach(_cabbird_pch_target IN LISTS _cabbird_pch_json_targets)
            target_precompile_headers(${_cabbird_pch_target} REUSE_FROM cabbird_pch_plugin_json)
        endforeach()
    endif()
    if(_cabbird_pch_std_targets)
        add_library(cabbird_pch_plugin_std STATIC "${CABBIRD_PLUGIN_PCH_STUB}")
        target_link_libraries(cabbird_pch_plugin_std PRIVATE Cabbird::sdk)
        target_compile_options(cabbird_pch_plugin_std PRIVATE
            /W4
            $<$<COMPILE_LANGUAGE:CXX>:/Zc:threadSafeInit->
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->
            /EHsc)
        target_precompile_headers(cabbird_pch_plugin_std PRIVATE
            ${_cabbird_pch_common_headers})
        foreach(_cabbird_pch_target IN LISTS _cabbird_pch_std_targets)
            target_precompile_headers(${_cabbird_pch_target} REUSE_FROM cabbird_pch_plugin_std)
        endforeach()
    endif()
endif()

endif()

# Each preview build refreshes the same package inventory as the release.
get_property(CABBIRD_BUILTIN_PLUGIN_TARGETS GLOBAL PROPERTY CABBIRD_RELEASE_PLUGIN_TARGETS)
if(TARGET cabbird_platform_preview)
    foreach(cabbird_plugin_target IN LISTS CABBIRD_BUILTIN_PLUGIN_TARGETS)
        get_target_property(cabbird_package_name ${cabbird_plugin_target} CABBIRD_PACKAGE_NAME)
        get_target_property(cabbird_manifest ${cabbird_plugin_target} CABBIRD_PACKAGE_MANIFEST)
        get_filename_component(cabbird_package_source "${cabbird_manifest}" DIRECTORY)
        set(cabbird_preview_package "$<TARGET_FILE_DIR:cabbird_platform_preview>/Cabbird/plugins/${cabbird_package_name}")
        add_custom_target(${cabbird_plugin_target}_preview_package
            COMMAND "${CMAKE_COMMAND}"
                "-DCABBIRD_PACKAGE_SOURCE=${cabbird_package_source}"
                "-DCABBIRD_PACKAGE_MANIFEST=${cabbird_manifest}"
                "-DCABBIRD_PACKAGE_DIRECTORY=${cabbird_preview_package}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/sdk/SyncPluginPackage.cmake"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:${cabbird_plugin_target}>" "${cabbird_preview_package}/plugin.dll"
            DEPENDS ${cabbird_plugin_target}
            VERBATIM)
        add_dependencies(cabbird_platform_preview ${cabbird_plugin_target}_preview_package)
    endforeach()
endif()
