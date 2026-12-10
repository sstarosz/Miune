# miune_warnings — compiler warnings/flags for Miune's own compiled code and
# tests. Linked as $<BUILD_INTERFACE:...> so it never leaks into consumers.
add_library(miune_warnings INTERFACE)
if(MSVC)
  target_compile_options(miune_warnings INTERFACE /W3 /EHsc /permissive- /utf-8)
else()
  target_compile_options(miune_warnings INTERFACE -Wall -Wextra)
endif()
