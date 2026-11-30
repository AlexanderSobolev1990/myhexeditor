add_executable(myhexeditor-cli main.cpp)
target_link_libraries(myhexeditor-cli PRIVATE myhexeditor_core)
install(TARGETS myhexeditor-cli RUNTIME DESTINATION opt/myhexeditor/bin COMPONENT cli)
