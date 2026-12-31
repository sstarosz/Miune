if(TARGET miune_app)
  add_executable(miune_demo demo/main.cpp)
  target_link_libraries(miune_demo PRIVATE Miune::app miune_warnings)

  add_executable(miune_drawing_demo drawing/main.cpp)
  target_link_libraries(miune_drawing_demo PRIVATE Miune::app miune_warnings)

  add_executable(miune_live_demo live/main.cpp)
  target_link_libraries(miune_live_demo PRIVATE Miune::app miune_warnings)

  add_executable(miune_menus_demo menus/main.cpp)
  target_link_libraries(miune_menus_demo PRIVATE Miune::app miune_warnings)

  add_executable(miune_split_demo split/main.cpp)
  target_link_libraries(miune_split_demo PRIVATE Miune::app miune_warnings)

  add_executable(miune_table_demo table/main.cpp)
  target_link_libraries(miune_table_demo PRIVATE Miune::app miune_warnings)

  add_executable(miune_screenshots screenshots/main.cpp)
  target_link_libraries(miune_screenshots PRIVATE Miune::app miune_warnings)
  if(MSVC)
    target_compile_options(miune_screenshots PRIVATE /bigobj)   # a debug build has too many sections
  endif()
endif()
