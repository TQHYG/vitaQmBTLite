include("${CMAKE_SOURCE_DIR}/cmake/common.cmake" REQUIRED)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

# Set variables.
set(EXPORTS_YML "${CMAKE_CURRENT_BINARY_DIR}/cmake_gen/exports.yml")
set(MODULE_NAME "${PROJECT_NAME}User")
set(RESOURCE_RCO "${CMAKE_CURRENT_SOURCE_DIR}/resource/vitaQmBTLite.rco")

# Process template files.
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/exports.yml.in" "${EXPORTS_YML}" @ONLY)

add_executable("${MODULE_NAME}"
  src/main.cpp
  src/bt_impose.cpp
  src/bt_state.c
  src/i18n.c
  src/ui_state.c
  src/logfile.c
)

target_compile_definitions("${MODULE_NAME}" PRIVATE
  ENABLE_VITASDK_BUILD_ASSERT
  VQMBT_TARGET_VITA

  # The kernel module registers itself under the top-level key of module_kernel/exports.yml, which is
  # ${PROJECT_NAME}. Hand the same name over so the two can never drift apart again.
  VQMBT_KERNEL_MODULE_NAME="${PROJECT_NAME}"
)
common_compile_definitions("${MODULE_NAME}")
common_include_directories("${MODULE_NAME}")
common_compile_options("${MODULE_NAME}")
common_link_options("${MODULE_NAME}")

target_link_libraries("${MODULE_NAME}" PRIVATE
  gcc

  # SceLibc_stub: not available, use sceClibMemset instead of `= {0}`.
  SceIofilemgr_stub
  SceKernelThreadMgr_stub
  SceLibKernel_stub
  SceRegistryMgr_stub
  SceRtc_stub
  SceVshBridge_stub

  taihen_stub

  # ScePaf headers and import stubs, generated in third_party/paf.
  paf

  "${PROJECT_NAME}_stub"
)

add_dependencies("${MODULE_NAME}" paf_stubs)

vita_create_self("${PROJECT_NAME}.suprx"
  "${MODULE_NAME}"
  CONFIG "${EXPORTS_YML}"
  UNSAFE
)

# The block is described by resource/vitaQmBTLite.xml. The compiled .rco is committed so that ordinary
# builds (and CI) need neither a host toolchain nor network access; regenerate it with `make rco`
# after editing the xml or its textures.
if(NOT EXISTS "${RESOURCE_RCO}")
  message(FATAL_ERROR "${RESOURCE_RCO} is missing. Run `make rco` to regenerate it.")
endif()

add_custom_command(TARGET "${MODULE_NAME}" POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RESOURCE_RCO}"
          "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.rco"
  COMMENT "Staging ${PROJECT_NAME}.rco next to the plugin"
  VERBATIM
)
