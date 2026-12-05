add_executable(test_main_menu_accounts WIN32)
init_target(test_main_menu_accounts "(tests)")

target_include_directories(test_main_menu_accounts PRIVATE ${src_loc})
nice_target_sources(test_main_menu_accounts ${src_loc}
PRIVATE
    tests/test_main.cpp
    tests/test_main.h
    tests/test_main_menu_accounts.cpp
    window/window_main_menu_accounts.cpp
    window/window_main_menu_accounts.h
)

nice_target_sources(test_main_menu_accounts ${res_loc}
PRIVATE
    qrc/emoji_1.qrc
    qrc/emoji_2.qrc
    qrc/emoji_3.qrc
    qrc/emoji_4.qrc
    qrc/emoji_5.qrc
    qrc/emoji_6.qrc
    qrc/emoji_7.qrc
    qrc/emoji_8.qrc
)

target_link_libraries(test_main_menu_accounts
PRIVATE
    desktop-app::lib_base
    desktop-app::lib_crl
    desktop-app::lib_ui
    desktop-app::external_qt
    desktop-app::external_qt_static_plugins
)

set_target_properties(test_main_menu_accounts PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
)
target_prepare_qrc(test_main_menu_accounts)
