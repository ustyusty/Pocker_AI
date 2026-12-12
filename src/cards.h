#pragma once
#include <algorithm>
#include <array>
#include <iostream>
#include <random>
#include <string>
#include <map>
#include <vector>

class Card {
private:
    std::string power_;
    std::string suit_;
public:
    Card(int suit, int power);
    std::string power() const { return power_; }
    std::string suit() const { return suit_; }
    void printCard(const char sep) const;
    ~Card()= default;
};
class Deck{
private:
    std::vector<Card> cards_;
public:
    Deck();
    void shuffleDeck(std::mt19937& generator);
    Card drawCard();
    void printDeck() const;
    ~Deck()= default;
};

enum class Hands{
    HighCard, // одна старшая карта
    Pair,  // две карты одного номинала
    TwoPair, // две пары
    Three, // три карты одного номинала
    Straight, // пять карт по порядку
    Flush, // пять карт одной масти
    FullHouse, //сет + пара
    Four, // четыре карты одного номинала
    StraightFlush, // пять карт одной масти по порядку
    RoyalFlush // стрит флеш T-A
};

Hands determineHand(const std::vector<Card>& cards);
Hands determineHand(
    const std::vector<Card>& board,
    const std::vector<Card>& ownCards
);

std::string handsToString(Hands hand);

// Category followed by tie breakers, compared lexicographically.
using HandRank = std::array<int, 6>;
HandRank rankHand(const std::vector<Card>& cards);
