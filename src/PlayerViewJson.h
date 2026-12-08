#pragma once

#include "players.h"
#include "json.hpp"

nlohmann::json cardsToJson(const std::vector<Card>& cards);
nlohmann::json handActionsToJson(const std::vector<HandAction>& actions);
nlohmann::json playerViewToJson(const PlayerGameView& view);
