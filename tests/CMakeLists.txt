include(GoogleTest)

# Stand-in simulation app, also used by the dev profiles in configs/systems/dev.toml.
add_executable(fake_sim_app fake_sim_app/main.cpp)

add_executable(simcore_tests
    simcore/test_config.cpp
    simcore/test_discovery.cpp
    simcore/test_protocol.cpp
    simcore/test_sessions.cpp)
target_link_libraries(simcore_tests PRIVATE SimControl::simcore GTest::gtest_main)
target_compile_definitions(simcore_tests PRIVATE SIMCONTROL_CONFIG_DIR="${PROJECT_SOURCE_DIR}/configs")
gtest_discover_tests(simcore_tests)

add_executable(client_tests client/test_process_manager.cpp)
target_link_libraries(client_tests PRIVATE simclient_core GTest::gtest_main)
target_compile_definitions(client_tests PRIVATE FAKE_SIM_APP="$<TARGET_FILE:fake_sim_app>")
add_dependencies(client_tests fake_sim_app)
gtest_discover_tests(client_tests)

add_executable(orchestrator_tests orchestrator/test_session_runner.cpp)
target_link_libraries(orchestrator_tests PRIVATE simorchestrator_core GTest::gtest_main)
gtest_discover_tests(orchestrator_tests)
