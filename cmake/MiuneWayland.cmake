# miune_wayland_protocol(<target> <server-header|client-header> <xml>...)
#   generates the code of Wayland protocols and builds it into <target>. An
#   <xml> is a path in the wayland-protocols package.
enable_language(C)   # what the scanner generates

function(miune_wayland_protocol target side)
  find_package(PkgConfig REQUIRED)
  pkg_get_variable(folder wayland-protocols pkgdatadir)
  pkg_get_variable(scanner wayland-scanner wayland_scanner)
  if(NOT folder OR NOT scanner)
    message(FATAL_ERROR "Miune: wayland-protocols and wayland-scanner are needed for the Wayland window")
  endif()
  string(REPLACE "-header" "-protocol.h" suffix ${side})
  foreach(xml ${ARGN})
    cmake_path(GET xml STEM name)
    set(header ${CMAKE_CURRENT_BINARY_DIR}/wayland/${name}-${suffix})
    set(code ${CMAKE_CURRENT_BINARY_DIR}/wayland/${name}-protocol.c)
    add_custom_command(
      OUTPUT ${header} ${code}
      COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/wayland
      COMMAND ${scanner} ${side} ${folder}/${xml} ${header}
      COMMAND ${scanner} private-code ${folder}/${xml} ${code}
      DEPENDS ${folder}/${xml} VERBATIM)
    target_sources(${target} PRIVATE ${header} ${code})
  endforeach()
  target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/wayland)
endfunction()
