find_package(Qt5 5.15 REQUIRED COMPONENTS Widgets)
add_library(myhexeditor_gui STATIC hex_view.cpp hex_view.hpp main_window.cpp main_window.hpp
    data_interpreter.cpp data_interpreter.hpp settings.cpp settings.hpp)
set_target_properties(myhexeditor_gui PROPERTIES AUTOMOC ON)
target_link_libraries(myhexeditor_gui PUBLIC myhexeditor_core Qt5::Widgets)
add_executable(myhexeditor main.cpp resources.qrc)
set_target_properties(myhexeditor PROPERTIES AUTORCC ON)
target_link_libraries(myhexeditor PRIVATE myhexeditor_gui)
install(TARGETS myhexeditor RUNTIME DESTINATION opt/myhexeditor/bin COMPONENT gui)
