#pragma once

#include "IProvider.hpp"
#include "players.h"

#include <iosfwd>
#include <memory>
#include <string_view>

enum class MemoryMode { None, StrategyOnly, Full };

class LLMConnection : public IPlayerConnection {
public:
    explicit LLMConnection(std::unique_ptr<llm_core::IProvider> provider,
                           llm_core::GenerationConfig generation = {},
                           std::ostream* history = nullptr,
                           MemoryMode memory = MemoryMode::Full, std::string initialStrategy = {});

    PlayerAction getAction(const PlayerGameView& view) override;
    void updateView(const PlayerGameView& view) override;
    const std::string& strategy() const { return strategy_; }
    const std::string& previousHandSummary() const { return previousHandSummary_; }
    bool lastReviewAccepted() const { return lastReviewAccepted_; }
    std::size_t fallbackActions() const { return fallbackActions_; }

private:
    llm_core::Response generate(const PlayerGameView& view, std::string_view phase,
                                std::string_view instructions, const nlohmann::json& state,
                                const llm_core::GenerationConfig& config);

    std::unique_ptr<llm_core::IProvider> provider_;
    llm_core::GenerationConfig generation_;
    std::ostream* history_;
    MemoryMode memory_;
    std::size_t fallbackActions_ = 0;
    long long seriesNetChips_ = 0;
    bool lastReviewAccepted_ = false;
    std::string strategy_;
    std::string previousHandSummary_;
    nlohmann::json decisions_ = nlohmann::json::array();
};
