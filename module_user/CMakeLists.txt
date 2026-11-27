include("${CMAKE_SOURCE_DIR}/cmake/common.cmake" REQUIRED)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

# Set variables.
set(EXPORTS_YML "${CMAKE_CURRENT_BINARY_DIR}/cmake_gen/exports.yml")
set(MODULE_NAME "${PROJECT_NAME}User")
set(RESOURCE_RCO "${CMAKE_CURRENT_SOURCE_DIR}/resource/vitaQmBTLite.rco")

# Process template files.
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/exports.yml.in" "${EXPORTS_YML}" @ONLY)

set(MODULE_SOURCES
  src/main.c
  src/bt_state.c
  src/i18n.c
  src/kmod_event.c
  src/logfile.c
  src/sce_shell.c
  src/ui_state.c
  src/quickmenu_row.cpp
)

# The row is described by resource/vitaQmBTLite.xml. The compiled .rco is committed so that ordinary
# builds (and CI) need neither a host toolchain nor network access; regenerate it with `make rco`
# after editing the xml or its textures.
if(NOT EXISTS "${RESOURCE_RCO}")
  message(FATAL_ERROR "${RESOURCE_RCO} is missing. Run `make rco` to regenerate it.")
endif()

# Variants let one build be bisected on hardware (see module_user/src/main.c):
#   0 = module_start diagnostics only, 1 = + worker thread (no PAF), 2 = + Quick Menu row.
# Variant 2 is the plugin; 0 and 1 exist only in diagnostic (debug) builds.
# The reorder build also moves the row in front of the brightness slidebar, which pokes at SceShell's
# child list; it is a separate artifact so the plain build stays as close to "PAF only" as possible.
set(MODULE_BUILDS "2:0")
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
  set(MODULE_BUILDS "0:0" "1:0" "2:0" "2:1")
endif()

foreach(build IN LISTS MODULE_BUILDS)
  string(REPLACE ":" ";" build_parts "${build}")
  list(GET build_parts 0 variant)
  list(GET build_parts 1 reorder)

  set(target "${MODULE_NAME}_v${variant}_r${reorder}")

  add_executable("${target}" ${MODULE_SOURCES})

  target_compile_definitions("${target}" PRIVATE
    ENABLE_VITASDK_BUILD_ASSERT
    VQMBT_TARGET_VITA
    VQMBT_VARIANT=${variant}
    VQMBT_REORDER_ROW=${reorder}
  )
  common_compile_definitions("${target}")
  common_include_directories("${target}")
  common_compile_options("${target}")
  common_link_options("${target}")

  target_link_libraries("${target}" PRIVATE
    gcc

    # SceLibc_stub: not available, use sceClibMemset instead of `= {0}`.
    SceIofilemgr_stub
    SceAppMgr_stub
    SceKernelModulemgr_stub
    SceKernelThreadMgr_stub
    SceLibKernel_stub
    SceRegistryMgr_stub
    SceRtc_stub

    taihen_stub

    # ScePaf headers and import stubs, generated in third_party/paf.
    paf

    "${PROJECT_NAME}_stub"
  )

  add_dependencies("${target}" paf_stubs)

  if(variant EQUAL 2)
    if(reorder)
      set(self_name "${PROJECT_NAME}_reorder.suprx")
    else()
      set(self_name "${PROJECT_NAME}.suprx")
    endif()
  elseif(variant EQUAL 1)
    set(self_name "${PROJECT_NAME}_worker.suprx")
  else()
    set(self_name "${PROJECT_NAME}_diag.suprx")
  endif()

  vita_create_self("${self_name}"
    "${target}"
    CONFIG "${EXPORTS_YML}"
    UNSAFE
  )

  add_custom_command(TARGET "${target}" POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RESOURCE_RCO}"
            "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.rco"
    COMMENT "Staging ${PROJECT_NAME}.rco next to the plugin"
    VERBATIM
  )
endforeach()
