cmake_minimum_required(VERSION 3.20)
project(pokerAI LANGUAGES CXX)

find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)

set(ORCHESTRATOR_DIR "${PROJECT_SOURCE_DIR}/LLM_Orchestrator")

add_library(poker_engine STATIC src/cards.cpp src/game.cpp src/players.cpp)
target_compile_features(poker_engine PUBLIC cxx_std_17)
target_include_directories(poker_engine PUBLIC src)

add_library(poker_llm STATIC src/LLMConnection.cpp src/PlayerViewJson.cpp)
target_link_libraries(poker_llm PUBLIC poker_engine)
target_compile_features(poker_llm PUBLIC cxx_std_20)
target_include_directories(poker_llm PUBLIC "${ORCHESTRATOR_DIR}/include" "${ORCHESTRATOR_DIR}/third_party")
target_compile_definitions(poker_llm PRIVATE POKER_PROMPTS_DIR="${PROJECT_SOURCE_DIR}/prompts")

# Используем исходники транспорта с системным OpenSSL.
add_executable(poker
    src/main.cpp
    src/Experiment.cpp
    "${ORCHESTRATOR_DIR}/src/CloudProvider.cpp"
    "${ORCHESTRATOR_DIR}/src/ConfigLoader.cpp"
)
target_include_directories(poker PRIVATE "${ORCHESTRATOR_DIR}/src")
target_link_libraries(poker PRIVATE poker_llm OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
# DeepCode обрывает запросы с автоматически добавленным Expect: 100-continue.
target_compile_definitions(poker PRIVATE
    CPPHTTPLIB_OPENSSL_SUPPORT
    CPPHTTPLIB_EXPECT_100_THRESHOLD=0
    POKER_INITIAL_STRATEGY="${PROJECT_SOURCE_DIR}/strategies/initial.md"
)

if(APPLE)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    find_library(SECURITY_FRAMEWORK Security REQUIRED)
    target_link_libraries(poker PRIVATE "${COREFOUNDATION_FRAMEWORK}" "${SECURITY_FRAMEWORK}")
elseif(WIN32)
    target_compile_definitions(poker PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(poker PRIVATE ws2_32 crypt32)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(poker_engine_tests src/tests/tests.cpp)
    target_link_libraries(poker_engine_tests PRIVATE poker_engine)
    add_test(NAME poker_engine COMMAND poker_engine_tests)

    add_executable(poker_llm_tests src/tests/LLMConnectionTest.cpp)
    target_link_libraries(poker_llm_tests PRIVATE poker_llm)
    add_test(NAME poker_llm COMMAND poker_llm_tests)

    # Тесты проверяют результат через assert даже в Release.
    foreach(test_target poker_engine_tests poker_llm_tests)
        if(MSVC)
            target_compile_options(${test_target} PRIVATE /UNDEBUG)
        else()
            target_compile_options(${test_target} PRIVATE -UNDEBUG)
        endif()
    endforeach()
endif()
