# Examples. The demo needs the Win32 host, so it is Windows-only for now.
if(TARGET miune_win32)
  add_executable(miune_demo demo/main.cpp)
  target_link_libraries(miune_demo PRIVATE Miune::win32 miune_warnings)
endif()
