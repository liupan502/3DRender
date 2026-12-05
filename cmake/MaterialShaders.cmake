function(zr_add_material_shaders target shader_root output_root material_dir)
    file(GLOB_RECURSE material_files CONFIGURE_DEPENDS "${material_dir}/*.mat")
    if(NOT material_files)
        return()
    endif()

    # Custom material hooks live next to the .mat files. Recompile when either
    # the material definitions or their hook sources change.
    file(GLOB material_source_files CONFIGURE_DEPENDS
        "${material_dir}/*.vert" "${material_dir}/*.frag" "${material_dir}/*.comp")

    find_package(Python3 COMPONENTS Interpreter)
    if(NOT Python3_Interpreter_FOUND)
        message(FATAL_ERROR "Python3 is required to compile custom material shaders")
    endif()

    if(NOT ZR_GLSLC_EXECUTABLE)
        find_program(ZR_GLSLC_EXECUTABLE NAMES glslc
            HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin")
    endif()
    if(NOT ZR_GLSLC_EXECUTABLE)
        message(FATAL_ERROR "glslc not found. Set VULKAN_SDK or add glslc to PATH")
    endif()

    set(compiler "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/compile_material.py")
    set(package "${output_root}/shaders/spv/material/materials.zmat")
    set(stamp "${output_root}/shaders/spv/material/.stamp")

    add_custom_command(
        OUTPUT "${package}" "${stamp}"
        COMMAND "${Python3_EXECUTABLE}" "${compiler}"
            --shader-root "${shader_root}"
            --output "${package}"
            --glslc "${ZR_GLSLC_EXECUTABLE}"
            --stamp "${stamp}"
            ${material_files}
        DEPENDS
            ${material_files}
            ${material_source_files}
            "${shader_root}/material/material.vert"
            "${shader_root}/material/material.frag"
            "${compiler}"
        COMMENT "Compiling material shader package"
        VERBATIM
    )

    add_custom_target(${target} ALL DEPENDS "${package}")
endfunction()
