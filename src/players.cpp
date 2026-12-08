#include "players.h"

namespace {

void printCards(const std::vector<Card>& cards) {
    if (cards.empty()) {
        std::cout << "--";
        return;
    }

    for (const Card& card : cards) {
        std::cout
            << "\033[1;30;47m["
            << card.power()
            << card.suit()
            << " ]\033[0m ";
    }
}

} // namespace

void TerminalConnection::updateView(
    const PlayerGameView& view
) {
    // Очистить терминал и переместить курсор наверх.
    std::cout << "\033[2J\033[H";

    std::cout
        << "\033[1;42m========================================\n"
        << "                POKER AI                \n"
        << "========================================\033[0m\n\n";

    std::cout << " Board: ";
    printCards(view.board);
    std::cout << "\n\n";

    std::cout
        << "----------------------------------------\n"
        << " Blinds:       " << view.smallBlind << "/" << view.bigBlind << '\n'
        << " Pot:          " << view.pot << '\n'
        << " Current bet:  " << view.currentBet << '\n'
        << " To call:      " << view.amountToCall << '\n'
        << " Your cash:    " << view.cash << '\n'
        << "----------------------------------------\n";

    std::cout << "\n Players:\n\n";

    for (const PublicPlayerView& player : view.players) {
        std::string status;

        if (player.folded) {
            status = "Folded";
        } else if (!player.inHand) {
            status = "Out";
        } else {
            status = "Playing";
        }

        // Стрелка показывает текущего пользователя.
        std::cout
            << (player.id == view.selfId ? " > " : "   ")
            << std::left
            << std::setw(14) << player.name
            << " cash: "
            << std::setw(8) << player.cash
            << status
            << " bet: " << player.roundBet
            << (player.id == view.dealerId ? " [D]" : "")
            << (player.id == view.smallBlindId ? " [SB]" : "")
            << (player.id == view.bigBlindId ? " [BB]" : "")
            << '\n';
    }

    std::cout
        << "\n----------------------------------------\n\n"
        << " Your cards: ";
    printCards(view.ownCards); 
    std::cout << "\n " << (view.board.size() + view.ownCards.size() >= 5
                ? handsToString(determineHand(view.board, view.ownCards))
                : "");


    if (!view.result.empty()) std::cout << "\n\n" << view.result << "\nNext hand is started from the terminal.\n";

    std::cout
        << "\n\n\033[1;42m========================================\n"
        << "                                        \n"
        << "========================================\033[0m\n\n";
}

std::string actionToString(ActionType action) {
    switch (action) {
        case ActionType::Check:
            return "Check";

        case ActionType::Bet:
            return "Bet";

        case ActionType::Call:
            return "Call";

        case ActionType::Raise:
            return "Raise";

        case ActionType::Fold:
            return "Fold";

        case ActionType::Shove:
            return "Shove";
    }

    return "Unknown";
}

PlayerAction TerminalConnection::getAction(
    const PlayerGameView& view
) {
    // Показываем актуальное состояние игры.
    updateView(view);

    std::cout << "Available actions:\n";

    // Выводим только действительно доступные действия.
    for (std::size_t i = 0; i < view.availableActions.size(); ++i) {
        std::cout
            << i + 1
            << " - "
            << actionToString(view.availableActions[i])
            << '\n';
    }

    std::size_t choice;

    // Просим вводить номер, пока пользователь не введёт допустимый.
    while (true) {
        std::cout << "Choose action: ";
        if (!(std::cin >> choice) && std::cin.eof()) throw std::runtime_error("Terminal input closed");

        if (
            std::cin.good() &&
            choice >= 1 &&
            choice <= view.availableActions.size()
        ) {
            break;
        }

        std::cout << "Invalid action\n";

        // Убираем ошибку ввода, например если ввели букву.
        std::cin.clear();
        std::cin.ignore(
            std::numeric_limits<std::streamsize>::max(),
            '\n'
        );
    }

    // В интерфейсе нумерация начинается с 1,
    // а индекс вектора начинается с 0.
    ActionType selectedAction =
        view.availableActions[choice - 1];

    int amount = 0;

    // Для ставки и рейза пользователь должен указать сумму.
    if (
        selectedAction == ActionType::Bet ||
        selectedAction == ActionType::Raise
    ) {
        while (true) {
            std::cout << "Additional chips (min " << view.minimumBet << ", max " << view.cash << "): ";
            if (!(std::cin >> amount) && std::cin.eof())
                throw std::runtime_error("Terminal input closed");
            if (std::cin.good() && amount >= view.minimumBet && amount <= view.cash) break;
            std::cout << "Invalid bet amount!\n";
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        }
    }

    return PlayerAction{
        selectedAction,
        amount
    };
}
