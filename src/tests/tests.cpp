#include "game.h"
#include <cassert>
#include <functional>

struct TestConnection : IPlayerConnection {
    PlayerGameView latest{};
    std::function<PlayerAction(const PlayerGameView&)> act;
    PlayerAction getAction(const PlayerGameView& view) override { return act(view); }
    void updateView(const PlayerGameView& view) override { latest = view; }
};

bool offers(const PlayerGameView& v, ActionType action) {
    return std::find(v.availableActions.begin(), v.availableActions.end(), action) != v.availableActions.end();
}
void play(GameEngine& game) {
    int turns = 0;
    while (!game.isHandFinished()) {
        assert(++turns < 100);
        if (game.playTurn() && !game.isHandFinished()) game.nextRound();
    }
    game.finishHand();
}
HandRank rank(const PlayerGameView& v) {
    auto cards = v.board;
    cards.insert(cards.end(), v.ownCards.begin(), v.ownCards.end());
    return rankHand(cards);
}

int main() {
    // Pair rank, kickers, wheel, flush, two pair and full-house ordering.
    auto c = [](int value, int suit = 0) { return Card(suit, value - 2); };
    assert(rankHand({c(14),c(14,1),c(13),c(8,2),c(3,3)}) >
           rankHand({c(14),c(14,1),c(12),c(8,2),c(3,3)}));
    assert(rankHand({c(6),c(5,1),c(4),c(3,2),c(2,3)}) >
           rankHand({c(14),c(5,1),c(4),c(3,2),c(2,3)}));
    assert(rankHand({c(14),c(11),c(8),c(5),c(2)}) >
           rankHand({c(14),c(10),c(8),c(5),c(2)}));
    assert(rankHand({c(13),c(13,1),c(2),c(2,1),c(14)}) >
           rankHand({c(12),c(12,1),c(11),c(11,1),c(14)}));
    assert(rankHand({c(10),c(10,1),c(10,2),c(2),c(2,1)}) >
           rankHand({c(9),c(9,1),c(9,2),c(14),c(14,1)}));
    assert(rankHand({c(10),c(11),c(12),c(13),c(14),c(2,1),c(3,1)})[0] ==
           static_cast<int>(Hands::RoyalFlush));

    assert(rankHand({c(10),c(11),c(12),c(13),c(14),c(2,1),c(3,1)}) ==
           rankHand({c(10),c(11),c(12),c(13),c(14),c(8,2),c(9,2)}));
    {
        GameEngine game;
        TestConnection* con[3];
        int actions[3]{};
        for (int i = 0; i < 3; ++i) {
            auto connection = std::make_unique<TestConnection>();
            con[i] = connection.get();
            connection->act = [&, i](const PlayerGameView& v) -> PlayerAction {
                int n = actions[i]++;
                if (i == 2) { assert(n == 0); return {ActionType::Fold}; }
                if (i == 0 && n == 0) return {ActionType::Raise, -10};
                if (i == 0 && n == 1) { assert(v.cash == 1000 && v.pot == 30); return {ActionType::Raise, 100}; }
                if (i == 1 && n == 0) { assert(v.minimumBet == 170); return {ActionType::Raise, 190}; }
                if (i == 0 && n == 2) {
                    assert(v.cash == 900 && v.amountToCall == 100 && v.pot == 320);
                    return {ActionType::Check}; // Cannot check facing a bet.
                }
                if (i == 0 && n == 3) { assert(v.cash == 900); return {ActionType::Call}; }
                return {ActionType::Check};
            };
            game.addPlayer(Player(i, 1000, std::to_string(i)), std::move(connection));
        }
        assert(game.startHand());
        play(game);
        assert(con[0]->latest.cash + con[1]->latest.cash + con[2]->latest.cash == 3000);
        assert(con[2]->latest.cash == 980 && con[2]->latest.players[2].folded);
        assert(con[0]->latest.handFinished && con[0]->latest.pot == 0);
        const auto& history = con[0]->latest.actionHistory;
        assert(history.size() == 10);
        assert(history[0].playerId == 0 && history[0].type == ActionType::Raise && history[0].chips == 100);
        assert(history[3].type == ActionType::Call && history[3].chips == 100 && history[3].boardCards == 0);
        assert(history[4].type == ActionType::Check && history[4].boardCards == 3);
        const int cash = con[0]->latest.cash;
        game.finishHand();
        assert(con[0]->latest.cash == cash); // No duplicate payment.
        for (auto* connection : con) connection->act = [](const PlayerGameView&) { return PlayerAction{ActionType::Fold}; };
        assert(game.startHand());
        assert(con[2]->latest.board.empty() && !con[2]->latest.players[2].folded);
        assert(con[0]->latest.result.empty());
        assert(con[0]->latest.actionHistory.empty());
        play(game);
    }
    {
        GameEngine game;
        TestConnection* con[3];
        int actions[3]{};
        for (int i = 0; i < 3; ++i) {
            auto connection = std::make_unique<TestConnection>();
            con[i] = connection.get();
            connection->act = [&, i](const PlayerGameView& v) -> PlayerAction {
                int n = actions[i]++;
                if (i == 0 && n == 0) return {ActionType::Raise, 100};
                if (i == 1) { assert(n == 0); return {ActionType::Shove}; }
                if (i == 2 && n == 0) return {ActionType::Call};
                if (i == 0 && n == 1) {
                    assert(v.amountToCall == 50 && !offers(v, ActionType::Raise) && !offers(v, ActionType::Shove));
                    return {ActionType::Call};
                }
                if (i == 0) return {ActionType::Shove};
                return {v.amountToCall > 0 ? ActionType::Call : ActionType::Check};
            };
            game.addPlayer(Player(i, i == 1 ? 150 : 1000, std::to_string(i)), std::move(connection));
        }
        assert(game.startHand());
        play(game);
        const auto a = rank(con[0]->latest), b = rank(con[1]->latest), c = rank(con[2]->latest);
        int expected[3]{};
        auto pay = [&](std::vector<int> eligible, int pot) {
            const HandRank ranks[]{a,b,c};
            HandRank best{};
            for (int i : eligible) best = std::max(best, ranks[i]);
            std::vector<int> winners;
            for (int i : eligible) if (ranks[i] == best) winners.push_back(i);
            const int dealer = con[0]->latest.dealerId;
            std::sort(winners.begin(), winners.end(), [dealer](int a, int b) {
                return (a + 3 - dealer - 1) % 3 < (b + 3 - dealer - 1) % 3;
            });
            for (std::size_t j = 0; j < winners.size(); ++j)
                expected[winners[j]] += pot / winners.size() + (j < pot % winners.size());
        };
        pay({0,1,2}, 450);
        pay({0,2}, 1700);
        for (int i = 0; i < 3; ++i) assert(con[i]->latest.cash == expected[i]);
        assert(con[0]->latest.board.size() == 5 && con[0]->latest.pot == 0);
    }
    {
        GameEngine game;
        auto first = std::make_unique<TestConnection>();
        auto second = std::make_unique<TestConnection>();
        auto* winner = first.get();
        first->act = [](const PlayerGameView&) { return PlayerAction{ActionType::Shove}; };
        second->act = [](const PlayerGameView&) { return PlayerAction{ActionType::Fold}; };
        game.addPlayer(Player(1, 1000, "A"), std::move(first));
        game.addPlayer(Player(2, 1000, "B"), std::move(second));
        assert(game.startHand());
        play(game);
        assert(winner->latest.cash == 1020 && winner->latest.board.empty());
    }
    {
        GameEngine game;
        auto first = std::make_unique<TestConnection>();
        auto second = std::make_unique<TestConnection>();
        auto* a = first.get();
        auto* b = second.get();
        first->act = [](const PlayerGameView& v) {
            assert(v.board.empty());
            return PlayerAction{ActionType::Raise, 90};
        };
        second->act = [](const PlayerGameView& v) {
            assert(v.cash == 30 && v.amountToCall == 80);
            return PlayerAction{ActionType::Call};
        };
        game.addPlayer(Player(1, 1000, "A"), std::move(first));
        game.addPlayer(Player(2, 50, "B"), std::move(second));
        assert(game.startHand());
        play(game);
        assert(a->latest.cash + b->latest.cash == 1050);
        const auto ar = rank(a->latest), br = rank(b->latest);
        assert(b->latest.cash == (br > ar ? 100 : br == ar ? 50 : 0));
        game.resetStacks(1000);
        assert(game.startHand());
        assert(a->latest.cash == 990 && b->latest.cash == 980);
    }
    // Heads-up and larger tables: blinds, full BB option, order on each street,
    // button rotation and skipping a busted seat.
    for (int size : {2, 3, 4}) {
        GameEngine game(5, 10);
        std::vector<TestConnection*> con;
        std::vector<int> seats = size == 4 ? std::vector<int>{0,2,3} :
                                size == 3 ? std::vector<int>{0,1,2} : std::vector<int>{0,1};
        std::vector<std::pair<int, int>> order;
        for (int i = 0; i < size; ++i) {
            auto connection = std::make_unique<TestConnection>();
            con.push_back(connection.get());
            connection->act = [&, i](const PlayerGameView& v) {
                order.emplace_back(static_cast<int>(v.board.size()), i);
                if (v.board.empty() && i == v.bigBlindId) {
                    assert(v.amountToCall == 0 && offers(v, ActionType::Check));
                    assert(offers(v, ActionType::Raise));
                    assert(v.minimumBet == 10);
                }
                if (!v.board.empty()) assert(v.minimumBet == 10);
                return PlayerAction{v.amountToCall ? ActionType::Call : ActionType::Check};
            };
            game.addPlayer(Player(i, size == 4 && i == 1 ? 0 : 1000, "P"), std::move(connection));
        }
        assert(game.startHand());
        const int sb = size == 2 ? seats[0] : seats[1];
        const int bb = size == 2 ? seats[1] : seats[2];
        assert(con[0]->latest.dealerId == 0 && con[0]->latest.smallBlindId == sb && con[0]->latest.bigBlindId == bb);
        assert(con[0]->latest.pot == 15 && con[sb]->latest.cash == 995 && con[bb]->latest.cash == 990);
        assert(con[sb]->latest.players[sb].roundBet == 5 && con[bb]->latest.players[bb].roundBet == 10);
        play(game);
        std::size_t n = 0;
        for (int seat : seats) assert(order[n++] == std::make_pair(0, seat));
        for (int street : {3,4,5}) {
            for (std::size_t j = 1; j <= seats.size(); ++j)
                assert(order[n++] == std::make_pair(street, seats[j % seats.size()]));
        }
        assert(n == order.size());
        for (auto* c : con) c->act = [](const PlayerGameView&) { return PlayerAction{ActionType::Fold}; };
        assert(game.startHand());
        assert(con[0]->latest.dealerId == seats[1]);
        assert(con[0]->latest.smallBlindId == (size == 2 ? seats[1] : seats[2]));
        assert(con[0]->latest.bigBlindId == seats[0]);
        play(game);
    }
    // Blinds can put one or both players all-in without requesting empty turns.
    for (const auto stacks : {std::pair<int,int>{4,100}, {100,4}, {4,7}, {100,15}}) {
        GameEngine game;
        TestConnection* con[2];
        int turns = 0;
        for (int i = 0; i < 2; ++i) {
            auto connection = std::make_unique<TestConnection>();
            con[i] = connection.get();
            connection->act = [&](const PlayerGameView& v) {
                ++turns;
                assert(stacks.second == 15 && v.selfId == 0 && v.amountToCall == 5);
                assert(!offers(v, ActionType::Raise));
                return PlayerAction{ActionType::Call};
            };
            game.addPlayer(Player(i, i == 0 ? stacks.first : stacks.second, "P"), std::move(connection));
        }
        assert(game.startHand());
        assert(con[0]->latest.pot == std::min(10, stacks.first) + std::min(20, stacks.second));
        play(game);
        assert(turns == (stacks.second == 15 ? 1 : 0));
        assert(con[0]->latest.cash + con[1]->latest.cash == stacks.first + stacks.second);
        assert(con[0]->latest.board.size() == 5);
    }
    {
        GameEngine game;
        TestConnection* con[3];
        for (int i = 0; i < 3; ++i) {
            auto connection = std::make_unique<TestConnection>();
            con[i] = connection.get();
            connection->act = [](const PlayerGameView& v) {
                if (v.board.empty()) {
                    assert(v.currentBet == 20);
                    if (v.selfId == 0) assert(v.amountToCall == 20 && v.minimumBet == 40);
                    if (v.selfId == 1) assert(v.amountToCall == 10 && v.minimumBet == 30);
                }
                return PlayerAction{v.amountToCall ? ActionType::Call : ActionType::Check};
            };
            game.addPlayer(Player(i, i == 2 ? 5 : 1000, "P"), std::move(connection));
        }
        assert(game.startHand());
        assert(con[0]->latest.pot == 15);
        play(game);
        assert(con[0]->latest.cash + con[1]->latest.cash + con[2]->latest.cash == 2005);
    }
    bool invalidBlinds = false;
    try { GameEngine invalid(20, 10); } catch (const std::invalid_argument&) { invalidBlinds = true; }
    assert(invalidBlinds);
    std::cout << "All poker checks passed\n";
}
