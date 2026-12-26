# Compiles GLSL to SPIR-V word lists that the renderers #include. Both builds use this.
# GLSLC is the compiler. Sets SPV_DIR, and SPV_FILES to list as sources.
function(compile_shaders)
    set(DIR ${CMAKE_CURRENT_BINARY_DIR}/spv)
    file(MAKE_DIRECTORY ${DIR})
    foreach(SHADER ${ARGN})
        add_custom_command(
            OUTPUT ${DIR}/${SHADER}.inc
            COMMAND ${GLSLC} --target-env=vulkan1.1 -O -mfmt=num
                    ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shaders/${SHADER} -o ${DIR}/${SHADER}.inc
            DEPENDS ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shaders/${SHADER} ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/shaders/depth.glsl)
        list(APPEND FILES ${DIR}/${SHADER}.inc)
    endforeach()
    set(SPV_DIR ${DIR} PARENT_SCOPE)
    set(SPV_FILES ${FILES} PARENT_SCOPE)
endfunction()
