#include "LLMConnection.h"
#include "PlayerViewJson.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

using nlohmann::json;

std::string_view trim(std::string_view text) {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto first = text.find_first_not_of(whitespace);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(whitespace) - first + 1);
}

std::string loadPrompt(const char* filename) {
    const auto path = std::filesystem::path(POKER_PROMPTS_DIR) / filename;
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Не удалось открыть промпт " + path.string());
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad() || trim(text).empty())
        throw std::runtime_error("Не удалось прочитать промпт " + path.string());
    return text;
}

std::string_view jsonContent(std::string_view text) {
    text = trim(text);
    if (text.starts_with("<think>")) {
        constexpr std::string_view close = "</think>";
        const auto end = text.find(close);
        if (end == std::string_view::npos) return {};
        text = trim(text.substr(end + close.size()));
    }

    if (text.starts_with("```") && text.ends_with("```")) {
        const auto newline = text.find('\n');
        if (newline == std::string_view::npos || newline >= text.size() - 3) return text;
        const auto language = trim(text.substr(3, newline - 3));
        if (language.empty() || language == "json" || language == "JSON")
            return trim(text.substr(newline + 1, text.size() - newline - 4));
    }
    return text;
}

std::optional<PlayerAction> parseAction(const json& reply, const PlayerGameView& view) {
    if (!reply.is_object() || !reply.contains("action") || !reply["action"].is_string())
        return std::nullopt;

    const auto& name = reply["action"].get_ref<const std::string&>();
    for (const auto action : view.availableActions) {
        const auto expected = actionToString(action);
        if (!std::equal(name.begin(), name.end(), expected.begin(), expected.end(),
                        [](unsigned char a, unsigned char b) {
                            return std::tolower(a) == std::tolower(b);
                        })) continue;

        if (action != ActionType::Bet && action != ActionType::Raise)
            return PlayerAction{action};

        if (!reply.contains("amount") || !reply["amount"].is_number_integer())
            return std::nullopt;
        const auto& amount = reply["amount"];
        if (amount.is_number_unsigned()) {
            if (amount.get<std::uint64_t>() > static_cast<std::uint64_t>(view.cash))
                return std::nullopt;
        }
        const auto chips = amount.get<std::int64_t>();
        if (chips < view.minimumBet || chips > view.cash) return std::nullopt;
        return PlayerAction{action, static_cast<int>(chips)};
    }

    return std::nullopt;
}

} // namespace

LLMConnection::LLMConnection(std::unique_ptr<llm_core::IProvider> provider,
                             llm_core::GenerationConfig generation, std::ostream* history,
                             MemoryMode memory, std::string initialStrategy)
    : provider_(std::move(provider)), generation_(std::move(generation)), history_(history),
      memory_(memory), strategy_(std::move(initialStrategy)) {
    if (!provider_) throw std::invalid_argument("LLMConnection requires a provider");
}

llm_core::Response LLMConnection::generate(const PlayerGameView& view, std::string_view phase,
                                          std::string_view instructions, const json& state,
                                          const llm_core::GenerationConfig& config) {
    using llm_core::Role;
    const std::vector<llm_core::Message> messages{
        {Role::System, std::string(instructions), {}, std::nullopt},
        {Role::User, state.dump(), {}, std::nullopt}
    };
    const auto startedAt = std::chrono::system_clock::now();
    auto response = provider_->generate(messages, config);
    if (!history_) return response;

    json record = {
        {"timestampMs", std::chrono::duration_cast<std::chrono::milliseconds>(
                            startedAt.time_since_epoch()).count()},
        {"playerId", view.selfId},
        {"handNumber", view.handNumber},
        {"phase", phase},
        {"messages", json::array({
            {{"role", "system"}, {"content", *messages[0].content}},
            {{"role", "user"}, {"content", *messages[1].content}}
        })},
        {"response", {
            {"model", response.model_name},
            {"text", response.text},
            {"promptTokens", response.prompt_tokens},
            {"completionTokens", response.completion_tokens}
        }}
    };
    if (response.error) {
        auto& error = record["response"]["error"];
        error["code"] = llm_core::error_code_name(response.error->code);
        if (response.error->http_status) error["httpStatus"] = *response.error->http_status;
        if (response.error->code == llm_core::ErrorCode::Network)
            error["message"] = response.error->message;
    }

    *history_ << record.dump(-1, ' ', false, json::error_handler_t::replace) << '\n' << std::flush;
    if (!*history_) {
        std::cerr << "Не удалось записать историю общения с LLM\n";
        history_ = nullptr;
    }
    return response;
}

PlayerAction LLMConnection::getAction(const PlayerGameView& view) {
    if (view.availableActions.empty()) throw std::logic_error("LLM player has no legal action");

    auto state = playerViewToJson(view);
    state["strategy"] = strategy_;
    state["previousHandSummary"] = memory_ == MemoryMode::Full ? previousHandSummary_ : "";

    static const auto instructions = loadPrompt("action.txt");
    const auto response = generate(view, "action", instructions, state, generation_);

    if (response.ok()) {
        const auto reply = json::parse(jsonContent(response.text), nullptr, false);
        if (const auto action = parseAction(reply, view)) {
            const auto comment = reply.find("comment");
            if (memory_ != MemoryMode::None && comment != reply.end() && comment->is_string()) {
                decisions_.push_back({{"historyIndex", view.actionHistory.size()}, {"comment", *comment}});
            }
            return *action;
        }
        std::cerr << "LLM player " << view.selfId << " returned an invalid action\n";
    } else {
        const auto& error = *response.error;
        std::cerr << "LLM player " << view.selfId << " request failed ("
                  << llm_core::error_code_name(error.code) << ")";
        if (error.code == llm_core::ErrorCode::Network) std::cerr << " — " << error.message;
        std::cerr << '\n';
    }

    ++fallbackActions_;
    for (const auto action : {ActionType::Check, ActionType::Fold}) {
        if (std::find(view.availableActions.begin(), view.availableActions.end(), action)
            != view.availableActions.end()) return {action};
    }
    throw std::logic_error("LLM player has no check or fold fallback");
}

void LLMConnection::updateView(const PlayerGameView& view) {
    if (memory_ == MemoryMode::None || !view.handFinished || view.ownCards.empty()) return;

    lastReviewAccepted_ = false;
    seriesNetChips_ += view.netChips;
    auto state = playerViewToJson(view);
    state["netChips"] = view.netChips;
    if (memory_ == MemoryMode::Full) state["seriesNetChips"] = seriesNetChips_;
    state["strategy"] = strategy_;
    state["decisions"] = std::move(decisions_);
    decisions_ = json::array();
    previousHandSummary_ = view.result;

    auto reviewConfig = generation_;
    reviewConfig.max_tokens = std::max(reviewConfig.max_tokens, 4096);
    static const auto instructions = loadPrompt("review.txt");
    const auto response = generate(view, "review", instructions, state, reviewConfig);

    if (!response.ok()) {
        const auto& error = *response.error;
        std::cerr << "LLM player " << view.selfId << ": ошибка запроса разбора ("
                  << llm_core::error_code_name(error.code);
        if (error.http_status) std::cerr << ", HTTP " << *error.http_status;
        std::cerr << ")";
        if (error.code == llm_core::ErrorCode::Network) std::cerr << " — " << error.message;
        std::cerr << '\n';
        return;
    }

    const auto content = jsonContent(response.text);
    const auto reply = json::parse(content, nullptr, false);
    if (reply.is_object() && reply.contains("summary") && reply["summary"].is_string()
        && reply.contains("strategy") && reply["strategy"].is_string()) {
        const auto summary = trim(reply["summary"].get_ref<const std::string&>());
        const auto strategy = trim(reply["strategy"].get_ref<const std::string&>());
        if (!summary.empty() && !strategy.empty()) {
            previousHandSummary_ = summary;
            strategy_ = strategy;
            lastReviewAccepted_ = true;
            return;
        }
    }

    const auto* reason = content.empty() ? "нет итогового текста"
        : !reply.is_object() ? "ожидался JSON-объект"
        : "ожидались непустые строки summary и strategy";
    std::cerr << "LLM player " << view.selfId << ": ошибка формата разбора — " << reason
              << " (токены ответа: " << response.completion_tokens
              << ", лимит: " << reviewConfig.max_tokens << ")\n";
}
