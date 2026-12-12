#!/usr/bin/env python3
"""Запуск парных серий и сбор материалов для курсовой."""
import argparse
from collections import Counter
from datetime import datetime
import json
from pathlib import Path
import subprocess
from statistics import mean

ROOT = Path(__file__).resolve().parents[1]
INITIAL = "initial"
PROFILES = {
    "scratch": "Начальных правил нет. Сформулируй собственную стратегию после первого разбора.",
    "wording": (
        "Выбирай руки для входа с учётом позиции. При отсутствии рейза расширяй выбор на поздней позиции. "
        "Ставь и повышай ради оплаты от более слабых рук или оправданного давления. "
        "Сопоставляй сумму колла с банком и пользуйся бесплатным чеком. "
        "Меняй правила по итогам разбора, оценивая решения по информации, известной в тот момент."
    ),
    "tight": (
        "Играй осторожно. Добровольно входи в банк преимущественно с сильными стартовыми руками. "
        "Сбрасывай пограничные руки против рейза, редко блефуй и ставь на вэлью с сильной комбинацией."
    ),
    "pressure": (
        "Играй инициативно. В поздней позиции открывай более широкий диапазон, если до тебя не было рейза. "
        "Используй небольшие ставки и рейзы при подходящей позиции и размере банка. "
        "Сбрасывай слабые руки против существенного сопротивления."
    ),
}
# case, label, focal model, focal memory, focal strategy, opponent strategy, comparison
CASES = (
    ("control", "Без памяти", "a", "none", INITIAL, INITIAL, None),
    ("memory", "Полная память", "a", "full", INITIAL, INITIAL, "control"),
    ("limited", "Только стратегия", "a", "strategy-only", INITIAL, INITIAL, "memory"),
    ("scratch", "Формирование стратегии с нуля", "a", "full", "scratch", INITIAL, "memory"),
    ("wording", "Другая формулировка", "a", "full", "wording", INITIAL, "memory"),
    ("second-model", "Вторая модель", "b", "full", INITIAL, INITIAL, "memory"),
    ("tight-opponent", "Осторожный соперник", "a", "full", INITIAL, "tight", "memory"),
    ("pressure-opponent", "Инициативный соперник", "a", "full", INITIAL, "pressure", "tight-opponent"),
)


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model_a", type=Path, help=".env базовой модели")
    parser.add_argument("model_b", type=Path, help=".env второй модели или конфигурации")
    parser.add_argument("--hands", type=int, default=10, help="раздач в условии, по умолчанию 10")
    parser.add_argument("--repeats", type=int, default=4, help="парных повторов, по умолчанию 4")
    parser.add_argument("--seed", type=int, default=2026, help="seed первого повтора, далее seed + номер")
    parser.add_argument("--binary", type=Path, default=ROOT / "build/poker")
    parser.add_argument("--output", type=Path, help="новый каталог серии")
    parser.add_argument("--dry-run", action="store_true", help="показать план без запросов и записи файлов")
    args = parser.parse_args()
    if args.hands < 1 or args.repeats < 1:
        parser.error("--hands и --repeats должны быть положительными")
    if not 0 <= args.seed <= args.seed + args.repeats - 1 <= 2**32 - 1:
        parser.error("seed каждого повтора должен попадать в диапазон 0..4294967295")
    return args


def jsonl(path):
    with path.open(encoding="utf-8") as source:
        return [json.loads(line) for line in source if line.strip()]


def hand_metrics(hands, player_id, small_blind, big_blind):
    actions = Counter()
    net = []
    bet_sizes = []
    entered = raised = reviews = payouts = 0
    strategies = set()
    for hand in hands:
        player = next(item for item in hand["players"] if item["id"] == player_id)
        net.append(player["netChips"])
        strategies.add(player["strategy"])
        reviews += player["reviewAccepted"]
        payouts += player["payout"] > 0
        turn = [action for action in hand["actions"] if action["playerId"] == player_id]
        actions.update(action["action"] for action in turn)
        preflop = {action["action"] for action in turn if action["boardCards"] == 0}
        entered += bool(preflop & {"Call", "Bet", "Raise", "Shove"})
        seats = [item["id"] for item in hand["players"]]
        dealer = seats.index(hand["dealerId"])
        small = dealer if len(seats) == 2 else (dealer + 1) % len(seats)
        contributions = Counter({seats[small]: small_blind, seats[(small + 1) % len(seats)]: big_blind})
        current_bet = big_blind
        raised_this_hand = False
        for action in hand["actions"]:
            if action["boardCards"] != 0:
                break
            actor = action["playerId"]
            contributions[actor] += action["chips"]
            if actor == player_id and action["action"] in {"Raise", "Shove"} and contributions[actor] > current_bet:
                raised_this_hand = True
            current_bet = max(current_bet, contributions[actor])
        raised += raised_this_hand
        bet_sizes.extend(a["chips"] / big_blind for a in turn if a["action"] in {"Bet", "Raise"})

    def bb100(values):
        return 100 * sum(values) / (big_blind * len(values)) if values else None

    middle = len(net) // 2
    return {
        "bb100": bb100(net), "early": bb100(net[:middle]), "late": bb100(net[middle:]),
        "vpip": 100 * entered / len(hands), "pfr": 100 * raised / len(hands),
        "folds": 100 * actions["Fold"] / len(hands),
        "payouts": 100 * payouts / len(hands),
        "avg_bet": mean(bet_sizes) if bet_sizes else None,
        "reviewed": reviews, "versions": len(strategies),
    }


def number(value):
    return "—" if value is None else f"{value:.1f}"


def quote(text):
    return "\n".join("> " + line for line in text.splitlines()) or "> —"


def write_audit(path, runs):
    with path.open("w", encoding="utf-8") as audit:
        audit.write(
            "# Проверка стратегий и разборов\n\n"
            "Оцените выборки по фактам: соблюдал ли агент свою стратегию, правильно ли разобрал "
            "свои карты, ходы и позиции, назвал ли наблюдаемую привычку соперника и привёл ли пример. "
            "Действия и карты для сверки находятся в журнале раздач. "
            "Для блефов сначала отдельно определите критерий и разметьте намерение и исход.\n\n"
        )
        for run in runs:
            folder, player = run["directory"], run["focal"]
            audit.write(f"## {run['case']} · повтор {run['repeat']}\n\n"
                        f"[Раздачи]({folder}/hands.jsonl) · "
                        f"[Стратегия агента]({folder}/strategy-{player}.md) · "
                        f"[Полный журнал LLM]({folder}/llm-history.jsonl)\n\n")
            messages = [row for row in jsonl(path.parent / folder / "llm-history.jsonl")
                        if row["playerId"] == player]
            actions = [row for row in messages if row["phase"] == "action"]
            reviews = [row for row in messages if row["phase"] == "review"]
            for phase, entries in (("Ход", actions), ("Разбор", reviews)):
                # До трёх разнесённых по серии ходов и один разбор из её середины.
                indices = {0, len(entries) // 2, len(entries) - 1} if phase == "Ход" else {len(entries) // 2}
                if not entries:
                    continue
                for index in sorted(indices):
                    entry = entries[index]
                    state = json.loads(entry["messages"][1]["content"])
                    audit.write(f"### {phase} · раздача {entry['handNumber']}\n\n"
                                f"**Стратегия на момент запроса**\n\n{quote(state['strategy'])}\n\n"
                                f"**Ответ**\n\n{quote(entry['response']['text'])}\n\n"
                                "**Ручная оценка** — \n\n")


def write_summary(directory, args, runs):
    grouped = {case[0]: [run for run in runs if run["case"] == case[0]] for case in CASES}
    with (directory / "summary.md").open("w", encoding="utf-8") as report:
        report.write(
            "# Серия экспериментов\n\n"
            f"Парных повторов: {args.repeats}. Раздач на условие в повторе: {args.hands}. "
            "В каждом повторе фиксируются seed колоды и места. Позиция исследуемого агента "
            "меняется между повторами. Соперники играют без памяти.\n\n"
            "BB/100 — чистый выигрыш в больших блайндах на 100 раздач. "
            "VPIP — доля раздач с добровольным взносом на префлопе. "
            "PFR — доля раздач с префлоп-рейзом. Запасные ходы включают ошибки запроса и недопустимые ответы.\n\n"
            "[Лист ручной проверки стратегий, блефов и распознавания соперников](audit.md)\n\n"
            "| Условие | BB/100 | Δ BB/100 к контролю условия | VPIP, % | PFR, % | Версий стратегии в среднем |\n"
            "|---|---:|---:|---:|---:|---:|\n"
        )
        for case, label, *_rest, comparator in CASES:
            group = grouped[case]
            delta = None if comparator is None else mean(
                run["bb100"] - baseline["bb100"] for run, baseline in zip(group, grouped[comparator])
            )
            report.write(f"| {label} | {number(mean(r['bb100'] for r in group))} | {number(delta)} | "
                         f"{number(mean(r['vpip'] for r in group))} | {number(mean(r['pfr'] for r in group))} | "
                         f"{number(mean(r['versions'] for r in group))} |\n")
        report.write("\nКонтроль для памяти — серия без памяти. Для частичной памяти, второй модели, "
                     "старта с нуля, другой формулировки и осторожного соперника — полная память. "
                     "Для инициативного соперника — серия с осторожным соперником.\n\n"
                     "## Отдельные запуски\n\n"
                     "| Повтор | Seed | Условие | Модель | Место | BB/100 | Δ к контролю | Первая / вторая половина, BB/100 | "
                     "Фолды, % раздач | Выплаты, % раздач | Средний Bet/Raise, BB | Запасные ходы | Принятые разборы | "
                     "Соперник, VPIP / PFR % |\n|---:|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n")
        for run in runs:
            case = next(case for case in CASES if case[0] == run["case"])
            comparator = case[-1]
            delta = None if comparator is None else run["bb100"] - grouped[comparator][run["repeat"] - 1]["bb100"]
            model = run["model"].replace("|", "\\|")
            report.write(
                f"| {run['repeat']} | {run['seed']} | [{run['case']}]({run['directory']}/results.md) | {model} | {run['focal']} | "
                f"{number(run['bb100'])} | {number(delta)} | {number(run['early'])} / {number(run['late'])} | "
                f"{number(run['folds'])} | {number(run['payouts'])} | {number(run['avg_bet'])} | {run['fallbacks']} | {run['reviewed']} | "
                f"{number(run['opponent_vpip'])} / {number(run['opponent_pfr'])} |\n"
            )
        report.write("\nСравнивайте пары запусков, а не отдельные раздачи. Seed фиксирует карты, "
                     "но генерация модели остаётся стохастической. Профиль соперника оценивайте "
                     "по фактическим VPIP/PFR и ходам. Показатели поведения сами по себе "
                     "не доказывают следование стратегии или распознавание соперника.\n")


def main():
    args = arguments()
    seeds = range(args.seed, args.seed + args.repeats)
    if args.dry_run:
        for index, seed in enumerate(seeds):
            focal = index % 4 + 1
            print(f"Повтор {index + 1}: seed={seed}, место агента={focal}, раздач={args.hands}")
            for name, label, model, memory, strategy, opponent, baseline in CASES:
                print(f"  {name}: {label}; модель={model}, память={memory}, стратегия={strategy}, "
                      f"соперник={opponent}, контроль={baseline or '—'}")
        print(f"Всего: {len(CASES) * args.repeats} запусков, {len(CASES) * args.repeats * args.hands} раздач.")
        return

    environments = {"a": args.model_a.resolve(), "b": args.model_b.resolve()}
    if environments["a"] == environments["b"]:
        raise SystemExit("Для сравнения передайте два разных файла настроек агента")
    binary = args.binary.resolve()
    for path in (binary, *environments.values()):
        if not path.is_file():
            raise SystemExit(f"Файл не найден: {path}")

    directory = (args.output or ROOT / "output" / f"research-{datetime.now():%Y%m%d-%H%M%S-%f}").resolve()
    directory.mkdir(parents=True, exist_ok=False)
    profiles = {INITIAL: directory / "profiles" / "initial.md"}
    profiles[INITIAL].parent.mkdir()
    profiles[INITIAL].write_bytes((ROOT / "strategies/initial.md").read_bytes())
    for name, text in PROFILES.items():
        profiles[name] = profiles[INITIAL].parent / f"{name}.md"
        profiles[name].write_text(text + "\n", encoding="utf-8")

    runs = []
    for index, seed in enumerate(seeds):
        focal = index % 4 + 1
        opponent_seat = (focal + 1) % 4 + 1
        for name, _, model, memory, strategy, opponent, _ in CASES:
            folder = f"repeat-{index + 1:02d}/{name}"
            command = [str(binary), "--experiment", "--seed", str(seed),
                       "--output-dir", str(directory / folder), str(args.hands)]
            for seat in range(1, 5):
                if seat == focal:
                    config, mode, profile = environments[model], memory, strategy
                else:
                    config, mode = environments["a"], "none"
                    profile = opponent if seat == opponent_seat else INITIAL
                command.extend((str(config), "--memory", mode, "--strategy", str(profiles[profile])))
            print(f"Повтор {index + 1}/{args.repeats} · {name}", flush=True)
            result = subprocess.run(command, cwd=ROOT, stdin=subprocess.DEVNULL, check=False)
            if result.returncode:
                raise SystemExit(f"Сбой в {directory / folder}, код {result.returncode}")
            result_dir = directory / folder
            summary = json.loads((result_dir / "summary.json").read_text(encoding="utf-8"))
            hands = jsonl(result_dir / "hands.jsonl")
            blinds = (summary["smallBlind"], summary["bigBlind"])
            metrics = hand_metrics(hands, focal, *blinds)
            opponent_metrics = hand_metrics(hands, opponent_seat, *blinds)
            agent = next(agent for agent in summary["agents"] if agent["id"] == focal)
            runs.append({"directory": folder, "case": name, "repeat": index + 1, "seed": seed,
                         "focal": focal, "model": agent["model"], "fallbacks": agent["fallbackActions"], **metrics,
                         "opponent_vpip": opponent_metrics["vpip"], "opponent_pfr": opponent_metrics["pfr"]})

    write_audit(directory / "audit.md", runs)
    write_summary(directory, args, runs)
    print(f"Сводка: {directory / 'summary.md'}")


if __name__ == "__main__":
    main()
