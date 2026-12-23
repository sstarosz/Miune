# Examples. Those with a window need the Win32 host, so they are Windows-only for
# now.
if(TARGET miune_win32)
  add_executable(miune_demo demo/main.cpp)
  target_link_libraries(miune_demo PRIVATE Miune::win32 miune_warnings)

  add_executable(miune_drawing_demo drawing/main.cpp)
  target_link_libraries(miune_drawing_demo PRIVATE Miune::win32 miune_warnings)

  add_executable(miune_live_demo live/main.cpp)
  target_link_libraries(miune_live_demo PRIVATE Miune::win32 miune_warnings)
endif()

if(TARGET miune_app)
  add_executable(miune_screenshots screenshots/main.cpp)
  target_link_libraries(miune_screenshots PRIVATE Miune::app miune_warnings)
endif()
