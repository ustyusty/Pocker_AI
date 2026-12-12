#include "game.h"
#include <iterator>
#include <sstream>

GameEngine::GameEngine(int smallBlind, int bigBlind, std::uint32_t seed)
    : generator_(seed), smallBlind_(smallBlind), bigBlind_(bigBlind) {
    if (smallBlind <= 0 || bigBlind <= smallBlind)
        throw std::invalid_argument("Blinds must satisfy 0 < small blind < big blind");
}

std::size_t GameEngine::nextInHand(std::size_t index) const {
    do { index = (index + 1) % players_.size(); } while (!players_[index].isInHand());
    return index;
}

void GameEngine::postBlind(std::size_t index, int amount) {
    auto& player = players_[index];
    const int chips = std::min(amount, player.getCash());
    player.setRoundBet(chips);
    addToPot(chips);
}

bool GameEngine::playTurn() {
    if (isHandFinished() || playersToAct_.empty()) return true;
    if (!playersToAct_.count(players_[currentPlayerIndex_].getId())) moveToNextPlayer();
    Player& player = players_[currentPlayerIndex_];
    const int playerId = player.getId();
    const auto view = makeViewFor(playerId);
    const auto action = connections_.at(playerId)->getAction(view);
    if (!isActionAllowed(view, action)) {
        std::cout << "Invalid action or amount. Try again.\n";
        return false;
    }
    const int previousBet = currentBet_;
    const int previousCash = player.getCash();
    applyAction(player, action);
    actionHistory_.push_back({playerId, action.type, previousCash - player.getCash(), board_.size()});
    if (currentBet_ > previousBet) resetPlayersToActAfterRaise(playerId);
    else playersToAct_.erase(playerId);
    lastActedBet_[playerId] = currentBet_;
    moveToNextPlayer();
    if (isHandFinished()) finishHand();
    else broadcastViews();
    return playersToAct_.empty();
}

bool GameEngine::isActionAllowed(const PlayerGameView& view, const PlayerAction& action) const {
    if (std::find(view.availableActions.begin(), view.availableActions.end(), action.type)
        == view.availableActions.end()) return false;
    switch (action.type) {
        case ActionType::Check:
        case ActionType::Fold:
        case ActionType::Call:
        case ActionType::Shove:
            return action.amount == 0; // Fixed amounts are computed by the engine.
        case ActionType::Bet:
        case ActionType::Raise:
            return action.amount >= view.minimumBet && action.amount <= view.cash;
    }
    return false;
}

bool GameEngine::isHandFinished() const {
    if (currentRound_ == GameRound::Showdown) return true;
    return std::count_if(players_.begin(), players_.end(), [](const Player& p) {
        return p.isInHand() && !p.hasFolded();
    }) <= 1;
}

void GameEngine::preparePlayersToAct() {
    playersToAct_.clear();
    for (const auto& p : players_) {
        if (p.isInHand() && !p.hasFolded() && p.getCash() > 0)
            playersToAct_.insert(p.getId());
    }
    // A sole player with chips only acts if they still owe a call.
    if (playersToAct_.size() == 1) {
        for (const auto& p : players_) {
            if (playersToAct_.count(p.getId()) && p.getRoundBet() >= currentBet_)
                playersToAct_.clear();
        }
    }
}

void GameEngine::resetPlayersToActAfterRaise(int raiserId) {
    playersToAct_.clear();
    for (const auto& p : players_) {
        if (p.getId() != raiserId && p.isInHand() && !p.hasFolded() && p.getCash() > 0)
            playersToAct_.insert(p.getId());
    }
}

void GameEngine::nextRound() {
    if (isHandFinished() || !playersToAct_.empty()) return;
    currentBet_ = 0;
    minimumRaise_ = bigBlind_;
    lastActedBet_.clear();
    for (auto& p : players_) p.resetRoundBet();
    switch (currentRound_) {
        case GameRound::Preflop:
            currentRound_ = GameRound::Flop;
            for (int i = 0; i < 3; ++i) board_.push_back(deck_.drawCard());
            break;
        case GameRound::Flop:
            currentRound_ = GameRound::Turn;
            board_.push_back(deck_.drawCard());
            break;
        case GameRound::Turn:
            currentRound_ = GameRound::River;
            board_.push_back(deck_.drawCard());
            break;
        case GameRound::River: currentRound_ = GameRound::Showdown; break;
        case GameRound::Showdown: break;
    }
    preparePlayersToAct();
    currentPlayerIndex_ = dealerIndex_;
    moveToNextPlayer();
    if (isHandFinished()) finishHand();
    else broadcastViews();
}

void GameEngine::applyAction(Player& player, const PlayerAction& action) {
    if (action.type == ActionType::Fold) { player.doFold(); return; }
    int amount = action.amount;
    if (action.type == ActionType::Call)
        amount = std::min(player.getCash(), currentBet_ - player.getRoundBet());
    if (action.type == ActionType::Shove) amount = player.getCash();
    player.setRoundBet(amount);
    addToPot(amount);
    const int newBet = player.getRoundBet();
    if (newBet > currentBet_) {
        minimumRaise_ = std::max(minimumRaise_, newBet - currentBet_);
        currentBet_ = newBet;
    }
}

void GameEngine::moveToNextPlayer() {
    for (std::size_t i = 0; i < players_.size(); ++i) {
        currentPlayerIndex_ = (currentPlayerIndex_ + 1) % players_.size();
        if (playersToAct_.count(players_[currentPlayerIndex_].getId())) return;
    }
}

bool GameEngine::startHand() {
    if (std::count_if(players_.begin(), players_.end(), [](const Player& p) {
        return p.getCash() > 0;
    }) < 2) return false;
    board_.clear();
    pot_ = currentBet_ = 0;
    minimumRaise_ = bigBlind_;
    lastActedBet_.clear();
    result_.clear();
    actionHistory_.clear();
    ++handNumber_;
    settled_ = false;
    currentRound_ = GameRound::Preflop;
    deck_ = Deck{};
    deck_.shuffleDeck(generator_);
    for (auto& p : players_) {
        p.resetHand();
        if (p.isInHand()) p.giveCards({deck_.drawCard(), deck_.drawCard()});
    }
    if (buttonAssigned_) dealerIndex_ = nextInHand(dealerIndex_);
    else {
        dealerIndex_ = players_.size() - 1;
        dealerIndex_ = nextInHand(dealerIndex_);
        buttonAssigned_ = true;
    }
    const int active = std::count_if(players_.begin(), players_.end(), [](const Player& p) {
        return p.isInHand();
    });
    // Heads-up: the dealer posts the small blind and acts first preflop.
    smallBlindIndex_ = active == 2 ? dealerIndex_ : nextInHand(dealerIndex_);
    bigBlindIndex_ = nextInHand(smallBlindIndex_);
    postBlind(smallBlindIndex_, smallBlind_);
    postBlind(bigBlindIndex_, bigBlind_);
    currentBet_ = bigBlind_; // A short big blind does not reduce the full bring-in.
    const int withChips = std::count_if(players_.begin(), players_.end(), [](const Player& p) {
        return p.isInHand() && p.getCash() > 0;
    });
    if (withChips <= 1) {
        // With nobody able to raise, only actual outstanding chips need calling.
        currentBet_ = 0;
        for (const auto& p : players_) currentBet_ = std::max(currentBet_, p.getRoundBet());
    }
    preparePlayersToAct();
    currentPlayerIndex_ = bigBlindIndex_;
    moveToNextPlayer();
    broadcastViews();
    return true;
}

void GameEngine::addPlayer(Player player, std::unique_ptr<IPlayerConnection> connection) {
    const int id = player.getId();
    if (!connection || connections_.count(id) || player.getCash() < 0 || players_.size() >= 23)
        throw std::invalid_argument("Invalid player, connection or table size");
    players_.push_back(std::move(player));
    connections_[id] = std::move(connection);
}

PlayerGameView GameEngine::makeViewFor(int playerId) const {
    const auto it = std::find_if(players_.begin(), players_.end(), [playerId](const Player& p) {
        return p.getId() == playerId;
    });
    if (it == players_.end()) throw std::runtime_error("Player not found");
    PlayerGameView view{};
    view.selfId = playerId;
    view.ownCards = it->showCards();
    view.cash = it->getCash();
    view.board = board_;
    view.smallBlind = smallBlind_;
    view.bigBlind = bigBlind_;
    view.dealerId = players_[dealerIndex_].getId();
    view.smallBlindId = players_[smallBlindIndex_].getId();
    view.bigBlindId = players_[bigBlindIndex_].getId();
    view.pot = pot_;
    view.currentBet = currentBet_;
    view.amountToCall = std::max(0, currentBet_ - it->getRoundBet());
    view.minimumBet = view.amountToCall + minimumRaise_;
    view.handFinished = settled_;
    if (settled_)
        view.netChips = payouts_.at(std::distance(players_.cbegin(), it)) - it->getHandBet();
    view.result = result_;
    for (const auto& p : players_)
        view.players.push_back({p.getId(), p.getName(), p.getCash(), p.isInHand(), p.hasFolded(), p.getRoundBet()});
    view.availableActions = getAvailableActions(playerId);
    view.actionHistory = actionHistory_;
    view.handNumber = handNumber_;
    return view;
}

bool GameEngine::canRaise(int playerId) const {
    const auto it = lastActedBet_.find(playerId);
    if (it != lastActedBet_.end() && currentBet_ - it->second < minimumRaise_) return false;
    return std::any_of(players_.begin(), players_.end(), [playerId](const Player& p) {
        return p.getId() != playerId && p.isInHand() && !p.hasFolded() && p.getCash() > 0;
    });
}

std::vector<ActionType> GameEngine::getAvailableActions(int playerId) const {
    if (isHandFinished() || !playersToAct_.count(playerId) ||
        players_[currentPlayerIndex_].getId() != playerId) return {};
    const auto& p = players_[currentPlayerIndex_];
    const int call = currentBet_ - p.getRoundBet();
    std::vector<ActionType> actions{call == 0 ? ActionType::Check : ActionType::Call};
    const bool raise = canRaise(playerId);
    if (raise && p.getCash() >= call + minimumRaise_)
        actions.push_back(currentBet_ == 0 ? ActionType::Bet : ActionType::Raise);
    actions.push_back(ActionType::Fold);
    if (p.getCash() <= call || raise) actions.push_back(ActionType::Shove);
    return actions;
}

void GameEngine::broadcastViews() {
    for (const auto& p : players_) connections_.at(p.getId())->updateView(makeViewFor(p.getId()));
}

void GameEngine::finishHand() {
    if (settled_ || !isHandFinished()) return;
    std::vector<std::size_t> active;
    std::set<int> levels;
    std::vector<int> payouts(players_.size(), 0);
    std::vector<HandRank> ranks(players_.size());
    for (std::size_t i = 0; i < players_.size(); ++i) {
        const auto& p = players_[i];
        if (p.getHandBet() > 0) levels.insert(p.getHandBet());
        if (p.isInHand() && !p.hasFolded()) active.push_back(i);
    }
    if (active.size() == 1) payouts[active.front()] = pot_;
    else {
        for (auto i : active) {
            auto cards = board_;
            const auto own = players_[i].showCards();
            cards.insert(cards.end(), own.begin(), own.end());
            ranks[i] = rankHand(cards);
        }
        int previous = 0;
        for (int level : levels) {
            int amount = 0;
            std::vector<std::size_t> winners;
            HandRank best{};
            for (std::size_t i = 0; i < players_.size(); ++i)
                if (players_[i].getHandBet() >= level) amount += level - previous;
            for (auto i : active) {
                if (players_[i].getHandBet() < level) continue;
                if (winners.empty() || ranks[i] > best) { best = ranks[i]; winners.clear(); }
                if (ranks[i] == best) winners.push_back(i);
            }
            if (winners.empty()) throw std::logic_error("Pot without an eligible player");
            // Odd chips go clockwise from the first seat after the dealer.
            std::sort(winners.begin(), winners.end(), [this](std::size_t a, std::size_t b) {
                return (a + players_.size() - dealerIndex_ - 1) % players_.size() <
                       (b + players_.size() - dealerIndex_ - 1) % players_.size();
            });
            for (std::size_t i = 0; i < winners.size(); ++i)
                payouts[winners[i]] += amount / static_cast<int>(winners.size()) +
                    (static_cast<int>(i) < amount % static_cast<int>(winners.size()) ? 1 : 0);
            previous = level;
        }
    }
    std::ostringstream result;
    result << "Hand finished. ";
    if (active.size() == 1) result << "Winner: " << players_[active.front()].getName() << ". ";
    else if (!active.empty()) {
        HandRank best{};
        for (auto i : active) best = std::max(best, ranks[i]);
        result << "Best hand: ";
        for (auto i : active) if (ranks[i] == best) result << players_[i].getName() << ' ';
        result << ". ";
    }
    for (std::size_t i = 0; i < players_.size(); ++i) {
        if (payouts[i] > 0) {
            players_[i].award(payouts[i]);
            result << players_[i].getName() << " +" << payouts[i] << "; ";
        }
    }
    if (levels.empty()) result << "No bets; pot is empty. ";
    if (active.size() > 1) {
        for (auto i : active) {
            result << players_[i].getName() << ": ";
            for (const auto& card : players_[i].showCards()) result << card.power() << card.suit() << ' ';
            result << '(' << handsToString(static_cast<Hands>(ranks[i][0])) << "); ";
        }
    }
    result_ = result.str();
    payouts_ = std::move(payouts);
    pot_ = currentBet_ = 0;
    playersToAct_.clear();
    settled_ = true;
    broadcastViews();
}

HandResult GameEngine::handResult() const {
    if (!settled_) throw std::logic_error("Hand not settled");
    HandResult result{handNumber_, players_[dealerIndex_].getId(), result_, board_, actionHistory_, {}};
    for (std::size_t i = 0; i < players_.size(); ++i) {
        const auto& player = players_[i];
        result.players.push_back({player.getId(), player.getCash(), player.getHandBet(),
                                  payouts_[i], player.showCards()});
    }
    return result;
}

void GameEngine::resetStacks(int cash, bool resetButton) {
    if (cash <= 0) throw std::invalid_argument("Stack must be positive");
    for (auto& p : players_) p.resetCash(cash);
    if (resetButton) buttonAssigned_ = false;
}
