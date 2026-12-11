add_library(mod-installer STATIC
    ModDependencies.cpp ModDependencies.h
    ModInstaller.cpp ModInstaller.h
    ModLoadPreferences.cpp ModLoadPreferences.h
)
target_include_directories(mod-installer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mod-installer PUBLIC Qt6::Core PRIVATE nlohmann_json::nlohmann_json LibArchive::LibArchive)

if(BUILD_TESTING)
    qt_add_executable(mod-installer-tests ../../tests/mods/ModInstallerTests.cpp)
    target_link_libraries(mod-installer-tests PRIVATE mod-installer Qt6::Test LibArchive::LibArchive)
    add_test(NAME mod-installer-tests COMMAND mod-installer-tests)
    qt_add_executable(mod-load-preferences-tests ../../tests/mods/ModLoadPreferencesTests.cpp)
    target_link_libraries(mod-load-preferences-tests PRIVATE mod-installer Qt6::Test)
    add_test(NAME mod-load-preferences-tests COMMAND mod-load-preferences-tests)
endif()
