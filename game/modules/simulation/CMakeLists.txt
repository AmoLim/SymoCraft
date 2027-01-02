# SPDX-License-Identifier: MIT AND Apache-2.0
# Historical code through a6620be9 remains MIT (LICENSE-MIT).
add_library(symocraft_simulation STATIC
    src/Camera.cpp
    src/character_system.cpp
    src/physics_system.cpp
    src/physics_adapter.cpp
    src/session.cpp
    src/item_drops.cpp
    src/inventory.cpp
    src/content.cpp
    src/npc.cpp
    # Modified for standalone navigation. These five sources are registered under Apache-2.0 (LICENSE).
    src/navigation.cpp
    src/navigation_search.cpp
    src/navigation_regions.cpp
    src/navigation_fields.cpp
    src/navigation_village.cpp
    src/npc_ai.cpp
    src/player.cpp
    src/playercontroller.cpp
    src/transform_system.cpp)
target_compile_features(symocraft_simulation PUBLIC cxx_std_20)
target_include_directories(symocraft_simulation PUBLIC include PRIVATE src)
target_link_libraries(symocraft_simulation
    PUBLIC symocraft_foundation symocraft_scene symocraft_ecs symocraft_world)
target_link_libraries(symocraft_simulation PRIVATE symocraft_physics)
target_link_libraries(symocraft_simulation PRIVATE symocraft_behaviortree)
target_include_directories(symocraft_simulation PRIVATE
    "${SYMOCRAFT_REPOSITORY_ROOT}/vendor/behaviortree_cpp/3rdparty/tinyxml2")
if(MSVC)
    target_compile_options(symocraft_simulation PRIVATE /W4 /utf-8)
endif()
