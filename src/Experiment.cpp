#include "Experiment.h"

#include "CloudProvider.hpp"
#include "ConfigLoader.hpp"
#include "LLMConnection.h"
#include "PlayerViewJson.h"
#include "game.h"

#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
#include <sstream>
#include <string_view>

namespace {

using nlohmann::json;
namespace fs = std::filesystem;

struct Agent {
    llm_console::AppConfig config;
    std::string initialStrategy;
    MemoryMode memory = MemoryMode::Full;
    const LLMConnection* connection = nullptr;
    long long netChips = 0;
    std::size_t handsWithPayout = 0;
    std::size_t raises = 0;
    std::size_t folds = 0;
    std::ofstream strategyLog;
    std::string lastPlayedStrategy;
};

std::string_view memoryName(MemoryMode mode) {
    switch (mode) {
        case MemoryMode::None: return "none";
        case MemoryMode::StrategyOnly: return "strategy-only";
        case MemoryMode::Full: return "full";
    }
    throw std::logic_error("Неизвестный режим памяти");
}

std::uint32_t parseSeed(std::string_view value) {
    std::uint32_t seed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), seed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size())
        throw std::invalid_argument("Seed должен быть целым числом от 0 до 4294967295");
    return seed;
}

int parseHandCount(std::string_view value) {
    int count = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), count);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || count < 1)
        throw std::invalid_argument("Число раздач должно быть положительным целым");
    return count;
}

std::string readStrategy(const fs::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Не удалось открыть стратегию " + path.string());
    std::string strategy{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) throw std::runtime_error("Не удалось прочитать стратегию " + path.string());
    if (strategy.find_first_not_of(" \t\r\n") == std::string::npos)
        throw std::runtime_error("Начальная стратегия пуста: " + path.string());
    return strategy;
}

void writeQuote(std::ostream& out, const std::string& text) {
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);)
        out << "> " << line << '\n';
    out << '\n';
}

std::string strategyFilename(std::size_t id) {
    return "strategy-" + std::to_string(id) + ".md";
}

fs::path createRunDirectory() {
    fs::create_directories("output");
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    const fs::path base = fs::path("output") / ("experiment-" + std::to_string(timestamp));
    auto path = base;
    for (int suffix = 1; !fs::create_directory(path); ++suffix)
        path = base.string() + "-" + std::to_string(suffix);
    return path;
}

} // namespace

void runExperiment(std::span<char*> args) {
    bool useMemory = true;
    std::optional<std::uint32_t> seed;
    fs::path directory;
    while (!args.empty()) {
        const std::string_view option = args.front();
        if (option == "--no-memory") {
            useMemory = false;
            args = args.subspan(1);
        } else if (option == "--seed" || option == "--output-dir") {
            if (args.size() < 2) throw std::invalid_argument("Укажите значение для " + std::string(option));
            if (option == "--seed") seed = parseSeed(args[1]);
            else directory = args[1];
            args = args.subspan(2);
        } else {
            break;
        }
    }
    if (args.size() < 3)
        throw std::invalid_argument("--experiment [--no-memory] [--seed N] [--output-dir PATH] <раздачи> <агент.env> <агент.env> ...");
    const int handCount = parseHandCount(args.front());

    std::vector<Agent> agents;
    for (std::size_t i = 1; i < args.size();) {
        const std::string_view path = args[i++];
        if (path.starts_with("--")) throw std::invalid_argument("Ожидался путь к .env агента");
        auto loaded = llm_console::load_config_file(path);
        if (!loaded.ok()) throw std::invalid_argument(std::string(path) + " — " + loaded.error->message);
        if (const auto error = llm_providers::validate_client_config(loaded.config.client))
            throw std::invalid_argument(std::string(path) + " — " + error->message);

        Agent agent;
        agent.config = std::move(loaded.config);
        while (i < args.size() && std::string_view(args[i]).starts_with("--")) {
            const std::string_view option = args[i++];
            if (option == "--strategy") {
                if (i >= args.size()) throw std::invalid_argument("После --strategy нужен файл");
                agent.initialStrategy = readStrategy(args[i++]);
            } else if (option == "--memory") {
                if (i >= args.size()) throw std::invalid_argument("После --memory нужен режим памяти");
                const std::string_view value = args[i++];
                if (value == "none") agent.memory = MemoryMode::None;
                else if (value == "strategy-only") agent.memory = MemoryMode::StrategyOnly;
                else if (value == "full") agent.memory = MemoryMode::Full;
                else throw std::invalid_argument("Режим памяти должен быть none, strategy-only или full");
            } else {
                throw std::invalid_argument("Неизвестный параметр агента: " + std::string(option));
            }
        }
        if (!useMemory) agent.memory = MemoryMode::None;
        if (agent.initialStrategy.empty()) agent.initialStrategy = readStrategy(POKER_INITIAL_STRATEGY);
        agents.push_back(std::move(agent));
        if (agents.size() > 4) throw std::invalid_argument("За столом могут играть от 2 до 4 моделей");
    }
    if (agents.size() < 2) throw std::invalid_argument("Нужно указать минимум двух агентов");

    constexpr int startingStack = 1000;
    constexpr int smallBlind = 10;
    constexpr int bigBlind = 20;
    if (directory.empty()) directory = createRunDirectory();
    else if (!fs::create_directories(directory))
        throw std::runtime_error("Каталог эксперимента уже существует: " + directory.string());
    const auto deckSeed = seed ? *seed : std::random_device{}();
    const bool anyMemory = std::any_of(agents.begin(), agents.end(), [](const Agent& agent) {
        return agent.memory != MemoryMode::None;
    });
    const auto finalStrategies = directory / "strategies";
    fs::create_directory(finalStrategies);
    std::ofstream history(directory / "llm-history.jsonl");
    std::ofstream hands(directory / "hands.jsonl");
    if (!history || !hands) throw std::runtime_error("Не удалось открыть журналы эксперимента");
    std::cout << "Эксперимент: " << directory.string() << '\n' << std::flush;

    GameEngine game(smallBlind, bigBlind, deckSeed);
    auto report = json::array();
    for (std::size_t i = 0; i < agents.size(); ++i) {
        const int id = static_cast<int>(i + 1);
        auto& agent = agents[i];
        const std::string model = agent.config.client.model_name;
        report.push_back({
            {"id", id}, {"model", model}, {"initialStrategy", agent.initialStrategy},
            {"memory", memoryName(agent.memory)},
            {"temperature", agent.config.generation.temperature},
            {"reasoningEffort", agent.config.generation.reasoning_effort.value_or("")}
        });
        agent.strategyLog.open(directory / strategyFilename(id));
        if (!agent.strategyLog) throw std::runtime_error("Не удалось открыть журнал стратегии");
        agent.strategyLog << "# Стратегия агента " << id << "\n\nМодель — " << model
                          << "\n\n## Начальная стратегия\n\n";
        writeQuote(agent.strategyLog, agent.initialStrategy);
        agent.strategyLog << std::flush;
        if (!agent.strategyLog) throw std::runtime_error("Не удалось записать начальную стратегию");
        auto connection = std::make_unique<LLMConnection>(
            std::make_unique<llm_providers::CloudProvider>(std::move(agent.config.client)),
            std::move(agent.config.generation), &history, agent.memory, std::move(agent.initialStrategy));
        agent.connection = connection.get();
        game.addPlayer(Player{id, startingStack, model + " #" + std::to_string(id)}, std::move(connection));
    }

    for (int i = 0; i < handCount; ++i) {
        for (auto& agent : agents) agent.lastPlayedStrategy = agent.connection->strategy();
        game.resetStacks(startingStack, false);
        if (!game.startHand()) throw std::logic_error("Не удалось начать раздачу");
        while (!game.isHandFinished()) {
            if (game.playTurn() && !game.isHandFinished()) game.nextRound();
        }
        game.finishHand();
        const auto result = game.handResult();
        for (const auto& action : result.actions) {
            auto& agent = agents.at(action.playerId - 1);
            agent.raises += action.type == ActionType::Raise;
            agent.folds += action.type == ActionType::Fold;
        }

        auto players = json::array();
        for (const auto& player : result.players) {
            auto& agent = agents.at(player.id - 1);
            const auto net = player.payout - player.contributed;
            agent.netChips += net;
            agent.handsWithPayout += player.payout > 0;
            const auto& connection = *agent.connection;
            auto& markdown = agent.strategyLog;
            markdown << "## Раздача " << result.number << "\n\n"
                     << "Чистый результат — " << std::showpos << net
                     << " фишек. Итог серии — " << agent.netChips << " фишек.\n\n" << std::noshowpos;
            if (connection.lastReviewAccepted()) {
                markdown << "**Разбор модели**\n\n";
                writeQuote(markdown, connection.previousHandSummary());
            } else if (agent.memory != MemoryMode::None) {
                markdown << "Не удалось получить разбор. Использована прежняя стратегия.\n\n";
            }
            markdown << "**Стратегия после раздачи**\n\n";
            writeQuote(markdown, connection.strategy());
            markdown << std::flush;
            if (!markdown) throw std::runtime_error("Не удалось записать историю стратегии");
            players.push_back({
                {"id", player.id}, {"cards", cardsToJson(player.cards)}, {"stack", player.stack},
                {"contributed", player.contributed}, {"payout", player.payout}, {"netChips", net},
                {"strategy", connection.strategy()}, {"analysis", connection.previousHandSummary()},
                {"reviewAccepted", connection.lastReviewAccepted()}
            });
        }
        const json entry = {
            {"handNumber", result.number}, {"dealerId", result.dealerId}, {"result", result.description},
            {"board", cardsToJson(result.board)}, {"actions", handActionsToJson(result.actions)},
            {"players", std::move(players)}
        };
        hands << entry.dump(-1, ' ', false, json::error_handler_t::replace) << '\n' << std::flush;
        if (!hands || !history) throw std::runtime_error("Не удалось записать журналы эксперимента");
        std::cout << "Раздача " << result.number << '/' << handCount << ". "
                  << result.description << '\n' << std::flush;
    }

    for (std::size_t i = 0; i < agents.size(); ++i) {
        const auto& agent = agents[i];
        std::ofstream finalStrategy(finalStrategies / strategyFilename(i + 1));
        finalStrategy << agent.connection->strategy() << '\n' << std::flush;
        if (!finalStrategy) throw std::runtime_error("Не удалось сохранить итоговую стратегию");
        report[i].update({
            {"netChips", agent.netChips}, {"handsWithPayout", agent.handsWithPayout},
            {"raises", agent.raises}, {"folds", agent.folds},
            {"fallbackActions", agent.connection->fallbackActions()},
            {"lastPlayedStrategy", agent.lastPlayedStrategy},
            {"finalStrategy", agent.connection->strategy()}
        });
        std::cout << "Агент " << i + 1 << " (" << report[i]["model"].get<std::string>()
                  << "): баланс " << agent.netChips << ", раздач с выплатой "
                  << agent.handsWithPayout << '/' << handCount << '\n';
    }

    std::vector<std::size_t> ranking(agents.size());
    std::iota(ranking.begin(), ranking.end(), 0);
    std::stable_sort(ranking.begin(), ranking.end(), [&](std::size_t a, std::size_t b) {
        return agents[a].netChips > agents[b].netChips;
    });

    std::ofstream results(directory / "results.md");
    results << "# Итоги эксперимента\n\n"
            << "Раздач — " << handCount << ". Стартовый стек — " << startingStack
            << ". Блайнды — " << smallBlind << '/' << bigBlind
            << ". Seed колоды — " << deckSeed << ".\n\n"
            << "| Агент | Чистый выигрыш, фишки | Раздач с выплатой | Рейзы | Фолды | Запасные ходы | Итоговая стратегия |\n"
            << "|---|---:|---:|---:|---:|---:|---|\n";
    for (const auto index : ranking) {
        const auto id = index + 1;
        const auto& agent = agents[index];
        results << "| [Агент " << id << "](" << strategyFilename(id) << ") | "
                << std::showpos << agent.netChips << std::noshowpos << " | " << agent.handsWithPayout
                << " | " << agent.raises << " | " << agent.folds << " | "
                << agent.connection->fallbackActions() << " | [Открыть](strategies/"
                << strategyFilename(id) << ") |\n";
    }

    const auto winningScore = agents[ranking.front()].netChips;
    auto winnerIds = json::array();
    results << "\n## Итоговые стратегии лидеров\n\n"
            << "Лидеры определены по суммарному чистому выигрышу. Итоговая версия стратегии "
            << "записана после разбора последней раздачи.\n\n";
    for (const auto index : ranking) {
        const auto& agent = agents[index];
        if (agent.netChips != winningScore) break;
        const auto id = index + 1;
        winnerIds.push_back(id);
        results << "### Агент " << id << "\n\n";
        writeQuote(results, agent.connection->strategy());
        if (agent.lastPlayedStrategy != agent.connection->strategy()) {
            results << "**Стратегия перед последней раздачей**\n\n";
            writeQuote(results, agent.lastPlayedStrategy);
        }
    }
    results << std::flush;
    if (!results) throw std::runtime_error("Не удалось сохранить results.md");

    const json summary = {
        {"handCount", handCount}, {"memory", anyMemory}, {"seed", deckSeed}, {"startingStack", startingStack},
        {"smallBlind", smallBlind}, {"bigBlind", bigBlind}, {"agents", std::move(report)},
        {"winnerIds", std::move(winnerIds)}
    };
    std::ofstream output(directory / "summary.json");
    output << summary.dump(2, ' ', false, json::error_handler_t::replace) << '\n' << std::flush;
    if (!output) throw std::runtime_error("Не удалось сохранить итоги эксперимента");
    std::cout << "Итоги: " << (directory / "results.md").string() << '\n';
}
