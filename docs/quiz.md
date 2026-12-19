# The quiz after a game: a design

Status: agreed with the user on 2026-12-17, and built the same day.

When a game ends, fern offers to take you back through the decisions that
cost you equity. Each comes up again as it stood, and you stay on it until
you find a choice that loses less than a threshold, or give up. The aim is
to stop making errors larger than that threshold, not to find the best
play every time.

## What was asked for

Settled with the user:

- It works at the terminal and in the browser, through prompt commands that
  both share.
- It is offered when a game ends, and can be declined.
- It covers checker plays, double or no double, and take or drop.
- One threshold, with a setting of its own, decides both what is an error
  and what passes. It is on by default, at `doubtful` (0.02).
- A question shows what you chose in the game and what it lost.
- A miss tells what the new choice loses, and not what is best. You try
  again until you pass or give up.
- Then it shows your play, the passing play and, if different, the best.
- Errors come in the order they were played.
- The depth they are judged at is a setting, 0-ply by default.
- Errors are kept until the next game, in memory only.

## How it looks

The plays and numbers are made up.

    fern wins a single game and 1 point.
    The score (after 1 game) is: fern 1, you 0 (money session, ...).
    You made 2 errors of 0.020 or more, losing 0.205 in all. Type `quiz'
    to go over them, or `new game' to play on.
    (No game) quiz
    <board>
    Error 1 of 2: you moved 13/9 8/7, which loses 0.124.
    (quiz 1/2) 13/8
    13/8 loses 0.051. Try again, or `give up'.
    (quiz 1/2) 24/23 13/9
    Passed. In the game: 13/9 8/7, loses 0.124.
            Now:         24/23 13/9, loses 0.006.
            Best:        24/20 13/12.
    <board>
    Error 2 of 2: you rolled without doubling, which loses 0.081.
    (quiz 2/2) double
    Passed. In the game: no double, loses 0.081.
            Now:         double, the best.
    The quiz is over: 2 of 2 passed, 1 at the first try.
    (No game)

## Commands and settings

| Command | What it does |
|---|---|
| `quiz` | Starts the quiz on the last game, from its first error |
| a play, `move`, `roll`, `double`, `take`, `drop` | Answers the question; `roll` means no double |
| `give up` | Shows the answer and goes on to the next error |
| `end quiz` | Leaves the quiz; `quiz` starts it again from the top |
| `new game` | Declines or leaves the quiz, and forgets the errors |
| `set quiz off\|blunder\|bad\|doubtful\|<loss>` | The threshold, with the tutor's levels and range |
| `set quiz ply <n>` | The depth errors are judged at, 0 to 4 (default 0) |
| `show quiz` | Both settings, and why there is no quiz if there is none |

An illegal play is refused as in a game, and is not a try. `hint` is
refused during a question, since it would give the answer.

## Rules

**The next game waits.** Today a new game starts as soon as one ends. When
there are errors to offer, it does not: fern stays at `(No game)`, after the
offer and after the quiz, until `new game`. With no errors nothing is
said and the next game starts at once, as now.

**What is recorded.** Every decision a human makes at the table: the
position, the roll or the double, and the choice. A play with only one
legal choice is not a decision. Resignations are left out, as the tutor
leaves them out. What fern plays for you after `end game` is not yours.
With two humans, both sides' errors are asked, by name. Abandoning a game
forgets its decisions.

**What is an error.** A choice is an error if its loss, rounded to the
thousandth, is at least the threshold, which is the tutor's rule. A
retry passes if it is not an error. Losses are for the cube at 1, as in
`hint`. With no net, or one of other rules, there is no quiz.

**When they are judged.** In the background, as the game goes: each
decision is handed to a thread of its own as soon as it is made, and the
game goes on without waiting. At the end of the game fern waits only for
what is not yet judged, often just the last decision or two. One judge
covers the whole quiz, so a new net, bearoff database or `set quiz ply`
during a game has its earlier decisions judged again. A new threshold does
not, since the losses are kept. The results do not depend on timing.

**Depth.** At 0-ply the losses are those the tutor and `hint` give. At
n-ply a play is worth `-En` of the position it leads to, and the cube is
decided by `search_cube` (`src/search.h`). Only the plays a filter keeps
are searched, as `score` does it, and always the one you chose, then or
in the quiz. The time a decision takes at each depth, and the wait left at
the end of a game, have to be measured, and the README should give them.

**The tutor** is unchanged. With both on, it tells you of an error as you
make it and the quiz asks about it later.

**Scripts.** The default of 0.02 is for a person: an interactive terminal
or the browser. In a script the quiz is off until `set quiz`, since an
offer would hold back the next game and break scripts that play several.

**A change during the quiz.** A new threshold, depth, net or database leaves
the quiz, as the losses it asks about no longer stand; `quiz` starts it
again. Commands that would change the position are refused during a question.

**A long wait** at the end of a game says so after a second, and Ctrl-C ends
it. In the browser the page says so over the board, with a button that ends
it, since Ctrl-C there ends `gui`. The next game still waits, and `quiz`
waits for the rest.

## Building it

- `src/table.c` gains the quiz, and `src/judge.c` the list of decisions and
  the judging.
  The tutor's sums (`tutor_move`, `tutor_double`, `tutor_take`) are split
  from its messages, so that both use one definition of a loss.
- The list grows as needed and is cleared by each new game. Each entry
  holds the `GameState` before the choice, the dice and the choice.
- One worker thread takes decisions from the list in order. It has its own
  `Search`, and works on copies, never on the table's game. Before the net
  or the database is changed, trained or freed, and at exit or a new game,
  the worker is stopped and waited for. `make tsan` covers it.
- The values of the plays searched are kept with the decision, so that most
  answers in the quiz are judged at once.
- A question is drawn as a game's board, with its dice and cube. Its JSON
  says it is a quiz, so that the page does not put it in the URL: a
  reload would otherwise start a game from it.
- In the browser the question and each verdict go over the board, as the
  tutor's line does. Answers are typed, as in a game.
- Added on 2026-12-19, at the user's asking: in the browser the quiz's
  lines have colours by kind, apart from the tutor's yellow, and the
  questions are listed beside the board, a row each with the position as
  a small board, what was played and, once answered, the best, as the
  README tells.
- `test/smoke.sh` covers the offer, a miss, a pass, `give up`, `end quiz`,
  each kind of decision, two humans, the settings' error messages, and
  a script that sees no offer. README and `HELP` describe the commands.

## Not in this design

- Errors saved to disk, or kept from one game to the next.
- Answering by clicking on the board.
- Quizzes on games played elsewhere.
