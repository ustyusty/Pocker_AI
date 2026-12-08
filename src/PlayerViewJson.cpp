#include "PlayerViewJson.h"

#include <utility>

using json = nlohmann::json;

json cardsToJson(const std::vector<Card>& cards) {
    json arr = json::array();
    for (const Card& card : cards) {
        arr.push_back(card.power() + card.suit());
    }
    return arr;
}

json handActionsToJson(const std::vector<HandAction>& actions) {
    auto history = json::array();
    for (const auto& action : actions) {
        history.push_back({
            {"playerId", action.playerId}, {"action", actionToString(action.type)},
            {"chips", action.chips}, {"boardCards", action.boardCards}
        });
    }
    return history;
}

namespace {

std::string playerStatus(const PublicPlayerView& player) {
    if (player.folded)   return "Folded";
    if (!player.inHand)  return "Out";
    return "Playing";
}

} // namespace

json playerViewToJson(const PlayerGameView& view) {
    json msg;
    msg["board"]       = cardsToJson(view.board);
    msg["ownCards"]    = cardsToJson(view.ownCards);
    msg["pot"]         = view.pot;
    msg["currentBet"]  = view.currentBet;
    msg["amountToCall"] = view.amountToCall;
    msg["cash"]        = view.cash;
    msg["selfId"]      = view.selfId;
    msg["minimumBet"] = view.minimumBet;
    msg["handFinished"] = view.handFinished;
    msg["result"] = view.result;
    msg["smallBlind"] = view.smallBlind;
    msg["bigBlind"] = view.bigBlind;
    msg["dealerId"] = view.dealerId;
    msg["smallBlindId"] = view.smallBlindId;
    msg["bigBlindId"] = view.bigBlindId;

    // Название текущей комбинации (как в терминале).
    msg["hand"] = view.board.size() + view.ownCards.size() < 5
        ? std::string{}
        : handsToString(determineHand(view.board, view.ownCards));

    json players = json::array();
    for (const PublicPlayerView& p : view.players) {
        players.push_back({
            {"id",     p.id},
            {"name",   p.name},
            {"cash",   p.cash},
            {"roundBet", p.roundBet},
            {"status", playerStatus(p)},
            {"isSelf", p.id == view.selfId}
        });
    }
    msg["players"] = std::move(players);

    json actions = json::array();
    for (ActionType action : view.availableActions) {
        actions.push_back(actionToString(action));
    }
    msg["availableActions"] = std::move(actions);
    msg["actionHistory"] = handActionsToJson(view.actionHistory);

    return msg;
}
