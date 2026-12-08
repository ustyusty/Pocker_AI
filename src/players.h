#pragma once
#include <algorithm>
#include <iostream>
#include <random>
#include <string>
#include <vector>
#include <iomanip>
#include <limits>
#include "cards.h"

enum class ActionType {
    Check,
    Bet,
    Call,
    Raise,
    Fold,
    Shove
};

std::string actionToString(ActionType action);

struct PlayerAction {
    ActionType type;
    int amount = 0;
};

struct HandAction {
    int playerId;
    ActionType type;
    int chips;
    std::size_t boardCards;
};

class Player{
private:
    int id_;
    std::vector<Card> cards_;
    int cash_;
    bool inHand_ = true; // в раздаче ли игрок
    bool folded_  = false; // сбросил ли карты
    int roundBet_ = 0;
    int handBet_ = 0;
    std::string name_;

public:
    Player(int id, int startingCash, std::string name) 
        : id_(id), cash_(startingCash), name_(name) {};
    ~Player() {};
    void giveCards(const std::vector<Card> newCards){cards_ = newCards;}

    const std::vector<Card> showCards() const {return cards_;}
    const std::string getName() const {return name_;}
    const int getId() const {return id_;}
    const int getCash() const {return cash_;}
    const bool isInHand() const {return inHand_;}
    const bool hasFolded() const {return folded_;}
    const int getRoundBet() const {return roundBet_;}
    void doFold() {folded_ = true;}
    void setRoundBet(int value) {
        roundBet_ += value;
        handBet_ += value;
        cash_ -= value;
    }
    int getHandBet() const { return handBet_; }
    void award(int value) { cash_ += value; }
    void resetHand() {
        cards_.clear();
        folded_ = false;
        inHand_ = cash_ > 0;
        roundBet_ = handBet_ = 0;
    }
    void resetCash(int value) { cash_ = value; }
    void resetRoundBet() {roundBet_ = 0;}
};

struct PublicPlayerView {
    int id;
    std::string name;
    int cash;
    bool inHand;
    bool folded;
    int roundBet = 0;
};

struct PlayerGameView {
    int selfId;
    std::vector<Card> ownCards;
    std::vector<Card> board;
    std::vector<PublicPlayerView> players;
    int cash;
    int pot;
    int currentBet;
    int amountToCall;
    int smallBlind = 10;
    int bigBlind = 20;
    int dealerId = -1;
    int smallBlindId = -1;
    int bigBlindId = -1;
    int minimumBet = 1; // Minimum additional chips for a bet/raise.
    bool handFinished = false;
    int netChips = 0;
    std::string result;

    std::vector<ActionType> availableActions;
    std::vector<HandAction> actionHistory;
    int handNumber = 0;
};

class IPlayerConnection {
public:
    virtual ~IPlayerConnection() = default;

    // Показать актуальное состояние и получить действие игрока.
    virtual PlayerAction getAction(
        const PlayerGameView& view
    ) = 0;

    // Просто обновить показанное игроку состояние.
    virtual void updateView(
        const PlayerGameView& view
    ) = 0;
};

class TerminalConnection : public IPlayerConnection {
public:
    PlayerAction getAction(
        const PlayerGameView& view
    ) override;

    void updateView(
        const PlayerGameView& view
    ) override;
};
