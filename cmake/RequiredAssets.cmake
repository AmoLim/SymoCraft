set(SYMOCRAFT_REQUIRED_ASSETS
    configs/blockFormats.yaml
    configs/inventory.yaml
    configs/items.yaml
    configs/content/blocks.yaml
    configs/content/items.yaml
    configs/npc_blocks.yaml
    configs/npc_scene.yaml
    ai/human_harvest.xml
    ai/zombie_idle.xml
    ai/npc_nodes.xml
    characters/Bracken.glb
    characters/zombie.glb
    textures/texture_atlas.png
)
# Keep the two built-in fragments mandatory and stage new author-provided fragments too.
set(content_glob_options)
if(NOT CMAKE_SCRIPT_MODE_FILE)
    set(content_glob_options CONFIGURE_DEPENDS)
endif()
file(GLOB content_fragments LIST_DIRECTORIES false RELATIVE "${CMAKE_CURRENT_LIST_DIR}/../assets"
     ${content_glob_options} "${CMAKE_CURRENT_LIST_DIR}/../assets/configs/content/*.yaml")
list(APPEND SYMOCRAFT_REQUIRED_ASSETS ${content_fragments})
list(REMOVE_DUPLICATES SYMOCRAFT_REQUIRED_ASSETS)

if(NOT DEFINED SYMOCRAFT_RENDER_OPENGL OR SYMOCRAFT_RENDER_OPENGL)
    list(APPEND SYMOCRAFT_REQUIRED_ASSETS
    shaders/vs_BlockShader.glsl
    shaders/fs_BlockShader.glsl
    shaders/vs_FrameShader.glsl
    shaders/fs_FrameShader.glsl
    )
endif()
