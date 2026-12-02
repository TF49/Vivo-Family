

add_executable(
    BudsDomainTests

    BudsDomainTests.cpp
    ${CMAKE_SOURCE_DIR}/Source/Resource/Resource.qrc
)

target_link_libraries(
    BudsDomainTests

    PRIVATE
    apd_core
    apd_presentation
    Qt6::Test
)

target_include_directories(BudsDomainTests PRIVATE "${CMAKE_SOURCE_DIR}")
target_compile_definitions(
    BudsDomainTests PRIVATE APD_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

add_test(NAME BudsDomainTests COMMAND BudsDomainTests)

add_executable(QuickConnectTests QuickConnectTests.cpp)

target_link_libraries(
    QuickConnectTests

    PRIVATE
    apd_core
    Qt6::Test
    Qt6::Widgets
)

target_include_directories(QuickConnectTests PRIVATE "${CMAKE_SOURCE_DIR}")

add_test(NAME QuickConnectTests COMMAND QuickConnectTests)

# Creates widgets: needs an interactive desktop. Also writes popup previews to Binary/popup-preview.
add_executable(PopupTests PopupTests.cpp ${CMAKE_SOURCE_DIR}/Source/Resource/Resource.qrc)

target_link_libraries(
    PopupTests

    PRIVATE
    apd_gui
    Qt6::Test
    Qt6::Widgets
)

target_include_directories(PopupTests PRIVATE "${CMAKE_SOURCE_DIR}")
target_compile_definitions(PopupTests PRIVATE APD_BINARY_DIR="${CMAKE_BINARY_DIR}")
add_dependencies(PopupTests apd_translations)

add_test(NAME PopupTests COMMAND PopupTests)

add_executable(WatcherPolicyTests WatcherPolicyTests.cpp)
target_link_libraries(WatcherPolicyTests PRIVATE Qt6::Core Qt6::Test)
target_include_directories(WatcherPolicyTests PRIVATE "${CMAKE_SOURCE_DIR}")
add_test(NAME WatcherPolicyTests COMMAND WatcherPolicyTests)

# The phone protocol and session, against a scripted companion app. No Bluetooth radio needed.
add_executable(PhoneTests PhoneTests.cpp)
target_link_libraries(PhoneTests PRIVATE apd_core apd_presentation Qt6::Test)
target_include_directories(PhoneTests PRIVATE "${CMAKE_SOURCE_DIR}")
add_test(NAME PhoneTests COMMAND PhoneTests)

# The direct watch connection, against a scripted watch, and the watch presentation.
add_executable(WatchTests WatchTests.cpp)
target_link_libraries(WatchTests PRIVATE apd_core apd_presentation Qt6::Test)
target_include_directories(WatchTests PRIVATE "${CMAKE_SOURCE_DIR}")
add_test(NAME WatchTests COMMAND WatchTests)

foreach(test_target BudsDomainTests QuickConnectTests PopupTests WatcherPolicyTests PhoneTests WatchTests)
    add_custom_command(
        TARGET ${test_target}
        POST_BUILD
        COMMAND
            ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:Qt6::Test>
            $<TARGET_FILE_DIR:${test_target}>
        COMMENT "Deploying Qt Test runtime for ${test_target}"
    )
endforeach()
