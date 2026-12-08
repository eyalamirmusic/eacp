eacp_add_app(RetainedShapes Main.cpp DISPLAY_NAME "Retained Shapes")
target_link_libraries(RetainedShapes PRIVATE eacp-ui)
set_target_properties(RetainedShapes PROPERTIES MACOSX_BUNDLE TRUE)

eacp_set_gui_subsystem(RetainedShapes)
set_default_target_setting(RetainedShapes)
