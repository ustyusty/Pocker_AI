#include "cards.h"

#include <stdexcept>

using namespace std;

namespace cardsType{
    const char* powers[13] = {
        "2", "3", "4", "5", "6", "7", "8",
        "9", "T", "J", "Q", "K", "A"
        };
    const char* suits[4] = {"♠️","♣️","♥️","♦️"};
};

Card::Card(int suit, int power) {
    power_ = cardsType::powers[power];
    suit_ =  cardsType::suits[suit];
}

void Card::printCard(const char sep) const {
    cout << '[' << power() << ' ' << suit() << " ]" << sep;
}


Deck::Deck (){
    cards_.reserve(52);
    for (int i=0; i< 4; i++){
        for (int j=0; j< 13; j++){
            cards_.emplace_back(Card(i, j));
        }
    }
}
void Deck::shuffleDeck() {
    random_device rd;
    mt19937 generator(rd());

    shuffle(cards_.begin(), cards_.end(), generator);
}

Card Deck::drawCard() {
    Card card = cards_.back();
    cards_.pop_back();
    return card;
}

void Deck::printDeck() const{
    for (const Card& card : cards_) {
        card.printCard('\n');
    }
}

std::string handsToString(Hands hand) {
    switch (hand) {
        case Hands::HighCard:
            return "HighCard";

        case Hands::Pair:
            return "Pair";

        case Hands::TwoPair:
            return "TwoPair";

        case Hands::Three:
            return "Three";

        case Hands::Straight:
            return "Straight";

        case Hands::Flush:
            return "Flush";

        case Hands::FullHouse:
            return "FullHouse";

        case Hands::Four:
            return "Four";

        case Hands::StraightFlush:
            return "StraightFlush";

        case Hands::RoyalFlush:
            return "RoyalFlush";
    }

    return "Unknown";
}

namespace {

HandRank rankFiveCards(const std::vector<Card>& cards) {
    std::map<int, int> counts;
    std::vector<int> values;
    bool flush = true;
    const std::string powers = "23456789TJQKA";
    for (const Card& card : cards) {
        int value = static_cast<int>(powers.find(card.power())) + 2;
        ++counts[value];
        values.push_back(value);
        flush = flush && card.suit() == cards.front().suit();
    }
    std::sort(values.rbegin(), values.rend());
    int straight = 0;
    if (counts.size() == 5) {
        if (values.front() - values.back() == 4) straight = values.front();
        if (values == std::vector<int>{14, 5, 4, 3, 2}) straight = 5;
    }
    // Sort by multiplicity first, then rank (pairs/trips before kickers).
    std::vector<std::pair<int, int>> groups;
    for (const auto& entry : counts) groups.emplace_back(entry.second, entry.first);
    std::sort(groups.rbegin(), groups.rend());
    Hands hand = Hands::HighCard;
    if (flush && straight) hand = straight == 14 ? Hands::RoyalFlush : Hands::StraightFlush;
    else if (groups[0].first == 4) hand = Hands::Four;
    else if (groups[0].first == 3 && groups[1].first == 2) hand = Hands::FullHouse;
    else if (flush) hand = Hands::Flush;
    else if (straight) hand = Hands::Straight;
    else if (groups[0].first == 3) hand = Hands::Three;
    else if (groups[0].first == 2 && groups[1].first == 2) hand = Hands::TwoPair;
    else if (groups[0].first == 2) hand = Hands::Pair;

    HandRank rank{};
    rank[0] = static_cast<int>(hand);
    if (straight && (hand == Hands::Straight || flush)) rank[1] = straight;
    else {
        std::size_t index = 1;
        for (const auto& group : groups) rank[index++] = group.second;
    }
    return rank;
}

} // namespace

HandRank rankHand(const std::vector<Card>& cards)
{
    if (cards.size() < 5 || cards.size() > 7) {
        throw invalid_argument("determineHand expects from 5 to 7 cards");
    }

    HandRank bestHand{};

    // Перебираем все сочетания из пяти карт. Для семи карт их всего 21.
    for (size_t first = 0; first + 4 < cards.size(); ++first) {
        for (size_t second = first + 1; second + 3 < cards.size(); ++second) {
            for (size_t third = second + 1; third + 2 < cards.size(); ++third) {
                for (size_t fourth = third + 1; fourth + 1 < cards.size(); ++fourth) {
                    for (size_t fifth = fourth + 1; fifth < cards.size(); ++fifth) {
                        const vector<Card> fiveCards{
                            cards[first], cards[second], cards[third],
                            cards[fourth], cards[fifth]
                        };

                        const HandRank hand = rankFiveCards(fiveCards);
                        if (hand > bestHand) {
                            bestHand = hand;
                        }
                    }
                }
            }
        }
    }

    return bestHand;
}

Hands determineHand(const std::vector<Card>& cards) {
    return static_cast<Hands>(rankHand(cards)[0]);
}

Hands determineHand(
    const std::vector<Card>& board,
    const std::vector<Card>& ownCards
)
{
    vector<Card> cards;
    cards.reserve(board.size() + ownCards.size());
    cards.insert(cards.end(), board.begin(), board.end());
    cards.insert(cards.end(), ownCards.begin(), ownCards.end());

    return determineHand(cards);
}
