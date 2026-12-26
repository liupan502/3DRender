
project(z_renderer)

include_directories(../include/renderer ../include/renderer/core ../include/renderer/third_party ../include/renderer/third_party/jsoncpp ../third_party/vma/include ../third_party/glm)
add_compile_options(/FS)

file(GLOB RHI_VULKAN_SOURCES CONFIGURE_DEPENDS src/core/rhi/vulkan/*.cpp)

add_library(z_renderer
        STATIC
        #SHARED#
        #renderer
        src/render_context.cpp
        src/render_target.cpp
        src/renderer.cpp

        # engine
        src/engine/view.cpp

        # scenegraph
        src/scenegraph/scene.cpp
        src/scenegraph/node.cpp
        src/scenegraph/light_manager.cpp
        src/scenegraph/component.cpp
        src/scenegraph/components/camera.cpp
        src/scenegraph/components/light.cpp
        src/scenegraph/components/material.cpp
        src/scenegraph/components/mesh.cpp
        src/scenegraph/components/sampler.cpp
        src/scenegraph/components/texture.cpp
        src/scenegraph/components/transform.cpp
        src/scenegraph/components/skin.cpp

        #geometry
        src/scenegraph/geometry/rect_node.cpp
        src/scenegraph/geometry/line_path_node.cpp
        src/scenegraph/geometry/obj_node.cpp
        src/scenegraph/geometry/gltf_node.cpp
        src/scenegraph/geometry/geometry_node.cpp

        #animation
        src/scenegraph/components/animation/animation_channel.cpp
        src/scenegraph/components/animation/animation_clip.cpp
        src/scenegraph/components/animation/animation_manager.cpp
        src/scenegraph/components/animation/animation_controller.cpp
        src/scenegraph/components/animation/serialize_frame_animation.cpp

        # core
        src/core/buffer.cpp
        src/core/device.cpp
        src/core/vulkan_resource.cpp
        src/core/command_buffer.cpp
        src/core/command_pool.cpp
        src/core/descriptor.cpp
        src/core/material_package.cpp
        src/core/image.cpp
        src/core/physical_device.cpp
        src/core/pipeline.cpp
        src/core/pipeline_key.cpp
        src/core/pipeline_cache.cpp
        src/core/shader_layouts.cpp
        src/core/shader_module.cpp
        src/core/swapchain.cpp
        src/core/instance.cpp
        src/core/sampler.cpp
        src/core/vk_common.cpp
        src/core/queue.cpp
        src/core/pipeline_manager.cpp
        src/core/renderers/light_renderer.cpp
        src/core/renderers/shadow_renderer.cpp
        src/core/renderers/shadow_debug_renderer.cpp
        src/core/renderers/quad_renderer.cpp
        src/core/renderers/bloom.cpp
        src/core/renderers/color_grading.cpp
        src/core/renderers/taa_renderer.cpp
        src/core/renderers/sky_renderer.cpp
        

        # rhi
        src/core/rhi/rhi.cpp
        src/core/rhi/rhi_resource.cpp
        ${RHI_VULKAN_SOURCES}

        # fg
        src/core/fg/frame_graph.cpp
        src/core/fg/fg_render_pass.cpp
        src/core/fg/fg_render_resource.cpp
        src/core/fg/pipeline_profile.cpp

        src/core/render_world.cpp
        src/core/shadow_map.cpp
        src/core/render_resource_registry.cpp
        src/core/asset_manager.cpp

        # platform
        src/platform/platform.cpp
        src/platform/virtual_file_system.cpp

        #utils
        src/utils/obj_loader.cpp
        src/utils/file_helper.cpp
        src/utils/shader_generator.cpp
        src/utils/point_set_optimize.cpp
        #src/utils/tri.c
        #src/utils/monotone.c
        #src/utils/misc.c
        #src/utils/construct.c
        #src/utils/triangulate_warrper.cpp
        src/utils/vma_impl.cpp

        #jsoncpp
        ../include/renderer/third_party/jsoncpp/jsoncpp.cpp
        )


    #set_property(TARGET z_renderer PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

    if (ANDROID)
        target_link_libraries(z_renderer log android vulkan )
    elseif(APPLE)
        target_link_libraries(z_renderer pthread vulkan  "-framework Cocoa -framework OpenGL -framework IOKit" glfw)
    elseif(WIN32)
        target_link_libraries(z_renderer ${Vulkan_LIBRARY} glfw)
    else()
        target_link_libraries(z_renderer pthread vulkan )
    endif()
