# pkg-config metadata is installed beneath <libdir>/pkgconfig.
function(cai_pkgconfig_prefix_from_libdir libdir output)
  # EXEC_PREFIX may put the libraries outside the header/data prefix.
  set(prefix "${CMAKE_INSTALL_PREFIX}")
  if(NOT prefix)
    set(prefix "/")
  endif()
  cmake_path(ABSOLUTE_PATH libdir BASE_DIRECTORY "${prefix}" NORMALIZE)
  file(RELATIVE_PATH relative "${libdir}/pkgconfig" "${prefix}")
  string(REGEX REPLACE "/$" "" relative "${relative}")
  set(${output} "${relative}" PARENT_SCOPE)
endfunction()
