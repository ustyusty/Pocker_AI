#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include "game.h"
#include "players.h"
#include "CloudProvider.hpp"
#include "ConfigLoader.hpp"
#include "Experiment.h"
#include "LLMConnection.h"

namespace {

llm_console::AppConfig loadModelConfig() {
    llm_console::AppConfig config;
    for (const auto* path : {".env", "LLM_Orchestrator/.env"}) {
        if (!std::filesystem::exists(path)) continue;
        auto loaded = llm_console::load_config_file(path);
        if (!loaded.ok())
            throw std::invalid_argument(std::string(path) + " — " + loaded.error->message);
        config = std::move(loaded.config);
        break;
    }

    if (const char* value = std::getenv("BASE_URL")) config.client.base_url = value;
    if (const char* value = std::getenv("MODEL_NAME")) config.client.model_name = value;
    if (const char* value = std::getenv("API_KEY")) config.client.api_key = value;
    if (const char* value = std::getenv("REASONING_EFFORT"))
        config.generation.reasoning_effort = *value ? std::optional<std::string>{value} : std::nullopt;
    if (const auto error = llm_providers::validate_client_config(config.client))
        throw std::invalid_argument(error->message);
    return config;
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        if (argc > 1 && std::string_view(argv[1]) == "--experiment") {
            runExperiment(std::span<char*>(argv + 2, argc - 2));
            return 0;
        }
        if (argc != 1 && !(argc == 2 && std::string_view(argv[1]) == "--llm")) {
            std::cerr << "Usage: " << argv[0]
                      << " [--llm | --experiment [--no-memory] [--seed N] [--output-dir PATH]"
                         " <hands> <agent.env> ...]\n";
            return 1;
        }

        auto config = loadModelConfig();
        std::error_code directoryError;
        std::filesystem::create_directories("output", directoryError);
        std::ofstream llmHistory;
        if (!directoryError) llmHistory.open("output/llm-history.jsonl", std::ios::app);
        if (!llmHistory.is_open()) std::cerr << "Не удалось открыть output/llm-history.jsonl\n";

        GameEngine game;

        game.addPlayer(
            Player{1, 1000, "Alex"},
            std::make_unique<TerminalConnection>()
        );
        game.addPlayer(
            Player{2, 1000, "LLM"},
            std::make_unique<LLMConnection>(
                std::make_unique<llm_providers::CloudProvider>(std::move(config.client)),
                std::move(config.generation), llmHistory.is_open() ? &llmHistory : nullptr)
        );

        while (true) {
            if (!game.startHand()) {
                std::cout << "Not enough players with chips. Start a new match with 1000 chips? [y/n]: ";
                std::string answer;
                if (!(std::cin >> answer) || (answer != "y" && answer != "Y")) break;
                game.resetStacks(1000);
                continue;
            }
            while (!game.isHandFinished()) {
                const bool roundFinished = game.playTurn();
                if (roundFinished && !game.isHandFinished()) game.nextRound();
            }
            game.finishHand();
            std::cout << "\nPlay next hand? [y/n]: ";
            std::string answer;
            if (!(std::cin >> answer) || (answer != "y" && answer != "Y")) break;
        }
    }
    catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
