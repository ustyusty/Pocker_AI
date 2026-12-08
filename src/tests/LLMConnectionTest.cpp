#include "LLMConnection.h"

#include <cassert>
#include <sstream>

namespace {

class TestProvider : public llm_core::IProvider {
public:
    llm_core::Response reply;
    std::vector<llm_core::Message> messages;
    int maxTokens = 0;

    llm_core::Response generate(const std::vector<llm_core::Message>& prompt,
                                const llm_core::GenerationConfig& config) override {
        messages = prompt;
        maxTokens = config.max_tokens;
        return reply;
    }

    llm_core::Response stream(const std::vector<llm_core::Message>&,
                              const llm_core::GenerationConfig&,
                              llm_core::StreamCallback, llm_core::StopCallback) override {
        assert(false);
        return {};
    }

    std::string get_provider_name() const override { return "test"; }
};

} // namespace

int main() {
    auto provider = std::make_unique<TestProvider>();
    auto& test = *provider;
    std::stringstream history;
    LLMConnection connection(std::move(provider), {}, &history);

    PlayerGameView view{};
    view.selfId = 2;
    view.cash = 100;
    view.minimumBet = 40;
    view.ownCards = {Card(0, 0), Card(1, 1)};
    view.availableActions = {ActionType::Call, ActionType::Raise, ActionType::Fold};
    view.actionHistory = {{1, ActionType::Bet, 20, 3}};

    connection.updateView(view);
    assert(test.messages.empty());
    assert(history.str().empty());

    test.reply.text = R"({"action":"raise","amount":40,"comment":"Ставлю на сильную руку"})";
    const auto raise = connection.getAction(view);
    assert(raise.type == ActionType::Raise && raise.amount == 40);
    const auto state = nlohmann::json::parse(test.messages.at(1).content.value());
    assert(state.at("ownCards").size() == 2);
    assert(state.at("availableActions") == nlohmann::json({"Call", "Raise", "Fold"}));
    assert(state.at("actionHistory").at(0).at("chips") == 20);
    assert(test.messages.front().content->find("техасский холдем") != std::string::npos);

    for (const auto* invalid : {
             "bad JSON", R"({"action":"Check"})", R"({"action":"Raise","amount":39})",
             R"({"action":"Raise","amount":40.5})", R"({"action":"Raise","amount":18446744073709551615})"
         }) {
        test.reply.text = invalid;
        assert(connection.getAction(view).type == ActionType::Fold);
    }

    test.reply.error = llm_core::Error{llm_core::ErrorCode::Network, "test", std::nullopt};
    view.availableActions = {ActionType::Check, ActionType::Fold};
    assert(connection.getAction(view).type == ActionType::Check);

    view.handFinished = true;
    view.netChips = -25;
    view.availableActions.clear();
    view.actionHistory.push_back({2, ActionType::Raise, 40, 3});
    view.result = "Hand finished.";
    test.reply.error.reset();
    test.reply.text = "<think>разбор</think>\n```json\n"
                      R"({"summary":"Соперник сделал ставку на флопе","strategy":"Учитывай размер банка"})"
                      "\n```";
    connection.updateView(view);
    auto review = nlohmann::json::parse(test.messages.at(1).content.value());
    assert(review.at("decisions").at(0).at("historyIndex") == 1);
    assert(review.at("decisions").at(0).at("comment") == "Ставлю на сильную руку");
    assert(review.at("result") == "Hand finished.");
    assert(review.at("netChips") == -25 && review.at("seriesNetChips") == -25);
    assert(connection.lastReviewAccepted());
    assert(test.messages.front().content->find("Разбери завершённую раздачу") != std::string::npos);
    assert(test.maxTokens == 4096);

    PlayerGameView nextView{};
    nextView.availableActions = {ActionType::Check, ActionType::Fold};
    test.reply.text = R"({"action":"check","amount":0})";
    assert(connection.getAction(nextView).type == ActionType::Check);
    const auto nextState = nlohmann::json::parse(test.messages.at(1).content.value());
    assert(nextState.at("strategy") == "Учитывай размер банка");
    assert(nextState.at("previousHandSummary") == "Соперник сделал ставку на флопе");
    assert(nextState.at("actionHistory").empty());
    assert(test.maxTokens == llm_core::GenerationConfig{}.max_tokens);

    std::ostringstream diagnostics;
    auto* previous = std::cerr.rdbuf(diagnostics.rdbuf());
    test.reply.text = R"({"summary":"Ответ без стратегии"})";
    connection.updateView(view);
    assert(!connection.lastReviewAccepted());
    test.reply.error = llm_core::Error{llm_core::ErrorCode::Http, "server details", 429};
    connection.updateView(view);
    std::cerr.rdbuf(previous);
    assert(diagnostics.str().find("ожидались непустые строки summary и strategy") != std::string::npos);
    assert(diagnostics.str().find("HTTP 429") != std::string::npos);
    assert(diagnostics.str().find("server details") == std::string::npos);

    test.reply.error.reset();
    test.reply.text = R"({"action":"check","amount":0})";
    assert(connection.getAction(nextView).type == ActionType::Check);
    const auto fallbackState = nlohmann::json::parse(test.messages.at(1).content.value());
    assert(fallbackState.at("strategy") == "Учитывай размер банка");
    assert(fallbackState.at("previousHandSummary") == view.result);

    std::vector<nlohmann::json> exchanges;
    for (std::string line; std::getline(history, line);)
        exchanges.push_back(nlohmann::json::parse(line));
    assert(exchanges.size() == 12);
    const auto& first = exchanges.front();
    assert(first.at("phase") == "action" && first.at("playerId") == 2);
    const auto& messages = first.at("messages");
    assert(messages.at(0).at("role") == "system");
    assert(messages.at(1).at("role") == "user");
    assert(nlohmann::json::parse(messages.at(1).at("content").get<std::string>()) == state);
    assert(first.at("response").at("text").get<std::string>().find("Ставлю на сильную руку") != std::string::npos);
    assert(exchanges.at(1).at("response").at("text") == "bad JSON");
    assert(exchanges.at(7).at("phase") == "review");
    assert(exchanges.at(7).at("response").at("text").get<std::string>().starts_with("<think>"));
    const auto& failure = exchanges.at(10).at("response").at("error");
    assert(failure.at("code") == "http" && failure.at("httpStatus") == 429);
}
