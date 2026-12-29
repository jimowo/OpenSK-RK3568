# Reuse the upstream frame scheduler with the RG DS graphics and audio backends.
add_executable(opensk
    ${app_common}
    main.c session.c input.c audio.c assets.c
    display.c vk.c texture.c pipeline.c render.c overlay.c
    ${OSK_ROOT}/engine/gfx/gfx_alloc.c)
add_dependencies(opensk osk_build_id)
target_include_directories(opensk SYSTEM PRIVATE
    "${SDK}/sysroot/include"
    "${SDK}/sysroot/include/libdrm"
    "${SDK}/sysroot/include/SDL2")
target_link_directories(opensk PRIVATE "${SDK}/sysroot/lib")
target_link_options(opensk PRIVATE -Wl,--gc-sections)
target_link_libraries(opensk PRIVATE
    -Wl,--start-group
    osk_ui osk_swf osk_chargen osk_inventory osk_save osk_actor osk_anim
    osk_dialogue osk_quest osk_script osk_magic osk_game osk_combat osk_hud
    osk_env osk_audio osk_grass osk_fx osk_world osk_asset osk_platform osk_core
    -Wl,--end-group
    SDL2 drm vulkan m pthread dl)
include(shaders.cmake)
