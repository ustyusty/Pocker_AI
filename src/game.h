#pragma once
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <stdexcept>
#include <utility>
#include <cmath>
#include <set>
#include "players.h"
#include "cards.h"


enum class GameRound{
    Preflop,
    Flop,
    Turn,
    River,
    Showdown
};

struct PlayerHandResult {
    int id;
    int stack;
    int contributed;
    int payout;
    std::vector<Card> cards;
};

struct HandResult {
    int number;
    int dealerId;
    std::string description;
    std::vector<Card> board;
    std::vector<HandAction> actions;
    std::vector<PlayerHandResult> players;
};

class GameEngine {
private:
    GameRound currentRound_ = GameRound::Preflop;
    std::vector<Card> board_;
    std::set<int> playersToAct_;
    int pot_ = 0;
    int currentBet_ = 0;
    std::vector<Player> players_;
    std::map<int, std::unique_ptr<IPlayerConnection>> connections_;
    std::size_t currentPlayerIndex_ = 0;
    PlayerGameView makeViewFor(int playerId) const;
    Deck deck_;
    std::mt19937 generator_;

    void moveToNextPlayer();
    void addToPot(int value) {pot_+=value;}
    void applyAction(Player& player, const PlayerAction& action);
    void preparePlayersToAct();
    void resetPlayersToActAfterRaise(int raiserId);
    bool isActionAllowed(const PlayerGameView& view, const PlayerAction& action) const ;
    std::vector<ActionType> getAvailableActions(
        int playerId
    ) const;

    int smallBlind_;
    int bigBlind_;

    std::size_t dealerIndex_ = 0;
    std::size_t smallBlindIndex_ = 0;
    std::size_t bigBlindIndex_ = 0;
    
    bool buttonAssigned_ = false;
    std::size_t nextInHand(std::size_t index) const;
    void postBlind(std::size_t index, int amount);
    int minimumRaise_ = 1;
    bool settled_ = false;
    std::string result_;
    std::vector<HandAction> actionHistory_;
    std::vector<int> payouts_;
    int handNumber_ = 0;
    std::map<int, int> lastActedBet_;
    void broadcastViews();
    bool canRaise(int playerId) const;
public:
    explicit GameEngine(int smallBlind = 10, int bigBlind = 20, std::uint32_t seed = std::random_device{}());
    void addPlayer(
        Player player,
        std::unique_ptr<IPlayerConnection> connection
    ); // добавить игрока
    bool startHand(); //раздача
    bool playTurn(); //один ход 
    void nextRound();
    bool isHandFinished() const;
    void finishHand();
    HandResult handResult() const;
    void resetStacks(int cash, bool resetButton = true);
};
