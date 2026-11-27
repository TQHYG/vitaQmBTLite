# Shared CMake helpers for the project.

# Set common compile definitions.
function(common_compile_definitions target)
  target_compile_definitions("${target}" PRIVATE
    MODULE_NAME="${MODULE_NAME}"
    PROJECT_NAME="${PROJECT_NAME}"
  )
endfunction()

# Set common include directories.
function(common_include_directories target)
  target_include_directories("${target}" PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_BINARY_DIR}/cmake_gen"
  )
endfunction()

# Set common compile options.
function(common_compile_options target)
  target_compile_options("${target}" PRIVATE
    -Wall
    $<$<COMPILE_LANGUAGE:C>:-Werror=strict-prototypes>
    -Werror=format-security
    -Werror=unused-function
    -Wformat=2
    -ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/src/=
  )
  # The PAF component requires RTTI and exceptions to be off; keep user code consistent with it.
  target_compile_options("${target}" PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>
    $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
  )
endfunction()

# Set common link options.
function(common_link_options target)
  target_link_options("${target}" PRIVATE
    -Wl,-e,module_start
    -Wl,-q
    -nostdlib
  )
endfunction()
