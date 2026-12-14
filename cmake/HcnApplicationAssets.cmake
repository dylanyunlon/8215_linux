# Runtime asset bundle for the PC simulator and Linux host.

set(HCN_UI_PROJECT "ytd" CACHE STRING "UI resource project")

set(HCN_LAYOUT_PACKAGE_FORMAT "uib" CACHE STRING "Packaged layout format: uib, json or both")
set_property(CACHE HCN_LAYOUT_PACKAGE_FORMAT PROPERTY STRINGS uib json both)
if(NOT HCN_UI_PROJECT MATCHES "^[A-Za-z_][A-Za-z0-9_-]*$")
    message(FATAL_ERROR "Invalid HCN_UI_PROJECT")
endif()

set(_HCN_APPLICATION_ASSET_MODULE_DIR "${CMAKE_CURRENT_LIST_DIR}")

function(hcn_application_stage_assets target app_dir out_dir)
    if(NOT TARGET ${target})
        message(FATAL_ERROR "hcn_application_stage_assets: target ${target} does not exist")
    endif()
    if(TARGET hcn_asset_bundle)
        message(FATAL_ERROR "hcn_application_stage_assets: hcn_asset_bundle already exists")
    endif()

    if(IS_DIRECTORY "${HCN_RESOURCES_ROOT}")
        find_program(_resource_node NAMES node nodejs REQUIRED)
        set(_bundle "${HCN_RESOURCES_ROOT}/generated/${HCN_UI_PROJECT}/assets")
        add_custom_target(hcn_asset_bundle ALL
            COMMAND "${_resource_node}" "${HCN_RESOURCES_ROOT}/tools/run_tools.js"
                package --project "${HCN_UI_PROJECT}" --layout-format "${HCN_LAYOUT_PACKAGE_FORMAT}" --no-open
            COMMAND "${CMAKE_COMMAND}"
                "-DEXPORTED_ASSETS=${_bundle}"
                "-DOUT_DIR=${out_dir}"
                -P "${_HCN_APPLICATION_ASSET_MODULE_DIR}/stage_assets.cmake"
            COMMENT "Generating and staging runtime assets"
            VERBATIM)
        foreach(_generator hcn_layout_generate hcn_strings_generate hcn_fonts_generate)
            if(TARGET ${_generator})
                add_dependencies(hcn_asset_bundle ${_generator})
            endif()
        endforeach()
    else()
        if(NOT IS_DIRECTORY "${app_dir}/assets/layout" OR
           NOT IS_DIRECTORY "${app_dir}/assets/font")
            message(FATAL_ERROR "Missing exported runtime assets: ${app_dir}/assets")
        endif()
        add_custom_target(hcn_asset_bundle ALL
            COMMAND "${CMAKE_COMMAND}"
                "-DEXPORTED_ASSETS=${app_dir}/assets"
                "-DOUT_DIR=${out_dir}"
                -P "${_HCN_APPLICATION_ASSET_MODULE_DIR}/stage_assets.cmake"
            COMMENT "Staging exported runtime assets"
            VERBATIM)
    endif()
    add_dependencies(${target} hcn_asset_bundle)
endfunction()
