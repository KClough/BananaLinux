# Ask

Ask is a page of the game panel (the other screen while a RetroArch or BananaFront game plays on one): questions about
the game, as "where do I go next?", "how do I beat this boss?" or "what are this character's moves?", answered by a
language model in a few short sentences, with a picture of the game's screen so the model can see where the player is.
It is meant for the moment a player is stuck, without a phone, a browser or a guide full of ads.

BananaOS comes with no account and no key: Ask is there only when `banana/hints.conf` on the card names one. Nothing
is sent anywhere before that.

## Setting it up

`banana/hints.conf.example` is on every card (`data-layout` copies it from `/etc/banana`, as it does the README).
Copy it as `banana/hints.conf` (over file sharing, or with the card in a computer) and put a key in:

```
provider = anthropic
key = sk-ant-...
```

The game panel has an **Ask** tile from the next game on. The file's lines:

| key | values | meaning |
|---|---|---|
| `provider` | `anthropic` (no line), `openai` | Anthropic's Messages API, or any server that speaks OpenAI's chat completions: OpenAI, OpenRouter, Ollama or llama.cpp on a computer at home |
| `key` | | the account's API key; a server at home may need none (then `url` is enough) |
| `model` | | `claude-opus-5-5` when there is no line and the provider is Anthropic; `claude-haiku-5-5` is cheaper and quicker. For `openai`, the server's name for the model (one that reads pictures, for the screenshot) |
| `url` | | the server's base, when it isn't the provider's own: `http://<address>:11434/v1` for Ollama |
| `screenshot` | `on` (no line), `off` | the game's screen with every question; the start page has a switch for the game being played |
| `search` | `on` (no line), `off` | Anthropic: the model may search the web (a guide, a wiki) before it answers; it costs a little more and takes longer |
| `effort` | `low` (no line), `medium`, `high`, `off` | Anthropic: how long the model thinks; `off` sends none (a model that doesn't take it) |
| `fallbacks` | `on` (no line), `off` | Anthropic: a question the model declines is answered by another model, on the server |

The account is the player's: what each question costs is between them and their provider. A key is not a claude.ai
subscription; it comes from the provider's own console.

## Using it

- **Ask** (the tile between Fast and Quit: Quit keeps its place at the row's end), or the **back button** beside F
  while the game plays (it is no RetroPad button: the game never has it). Back opens and closes Ask, unless it is the
  Game Boy Advance companion's button (Settings > Other systems > Buttons > Game Boy Advance > Back).
- The start page: five questions asked the most, **Type a question...** (the panel's keyboard, by touch), the
  **Screenshot** switch, **The last answer**, **Pinned** (this game's pinned answers) and **Back to the game panel**.
- The answer: a drag on its text moves it as far as the finger goes (as the reader's does), and **Prev** and **Next**
  move it a screen; **More** (the full answer, spoilers and all), **Reply** (a question that follows on: the model has
  the whole conversation), **Pin** (keep it for this game), **New** (the start page: a new conversation) and **Done**
  (the tiles). A question still on its way when Done is tapped is answered all the same: **The last answer** on the
  start page shows it, and an answer that comes in lights a dimmed panel.
- The game keeps running on the other screen all the while: its buttons stay the game's.
- **Move lists**: a move or a control the model lists is a row of its own, its name at the left and its input at the
  right: directions as arrows, the game's buttons in boxes with the game's own names for them ("Ice Ball", then
  down, down-forward, forward, a plus and a box with FP).
- **Pinned answers**: an answer pinned is kept on the card for this game, named after the conversation's first
  question (a follow-up's after that and its own), and read again from **Pinned** with no question asked: no Wi-Fi
  needed, nothing sent. **Unpin** takes it away. A character's move list learned once stays a tap away.

**DS games (BananaDS)**: the in-game menu (F) has a **Y Ask** pill beside Hotkeys and Select, and Y opens it. The
same questions and the Screenshot switch, a keyboard for the d-pad or touch (Y deletes, X is a space, L is Shift,
START asks), and the answer, dragged by a finger or a screen at a time (up and down, or a tap on its upper or lower
half) with **More** (X), **Pin** (Y) and **Reply** (A); **Pinned answers** on the start page, the same pins the game
panel keeps, each with **Unpin** (Y). The game stays paused while the menu waits; the picture is both of the DS's
screens, top over bottom, at the DS's own 256x384.

A conversation is 8 questions at most; the next one starts a new one (every question sends the whole conversation
again, so a long one costs more with each).

## How it works (ui/src/hint.{h,cpp}, the pages in ui/src/settings_gamepanel.cpp `gameAsk*` / `ask*`)

- **The screenshot**: the panel writes `SCREENSHOT` down the emulator's command pipe (RetroArch and BananaFront both
  take it) and watches `/data/screenshots` for the picture that wasn't there before; once its size is the same at two
  looks 100 ms apart it is read, deleted (it was taken for the question, not by the player) and sent with the question
  as a PNG. No picture in 5 s: the question goes without. A PSP game's (PPSSPP, #291) goes without at once: PPSSPP has
  no such command. A picture over 3.5 MB goes without (Anthropic takes 5 MB, and
  base64 adds a third).
- **The request** runs on a thread of its own (`hint::Conversation`), with libcurl `dlopen()`ed as the rest of
  banana-ui does. Anthropic: `POST /v1/messages`, `anthropic-version: 2026-10-21`, the model's thinking left to the
  model, `output_config.effort`, the web search tool (`web_search_20260209` for the models that have it, else
  `web_search_20250305`, 3 searches at most) and `fallbacks: "default"` for the models that take it. A reply that
  stops at `pause_turn` (a long search) is sent back as it is, and the server carries on (4 rounds at most). OpenAI's
  kind: `POST <url>/chat/completions`, the system prompt as the first message, the picture as a `data:` URL.
- **The conversation**: each answer's `content` goes back with the next question exactly as the server wrote it (its
  search results and thinking blocks included, which the server checks); a question that failed is not kept, so Retry
  asks it again as it was.
- **The answer** is drawn as plain text: the model is asked for no markdown, and the `**`, `__` and `# ` it writes
  anyway are taken out. The sites a web search's answer cites are listed under it.
- **A move list**: the model is asked to write each move as `Name: input`, directions as numpad digits for the
  character facing right (`236` is a quarter circle forward; `4 (hold), 6` a charge) and each button in square
  brackets with the game's own name (`Ice Ball: 236+[FP]`, `Jump: [A]`). `hint::parseMove` reads such a line into
  directions, buttons and bits of text; a line it can't read (a sentence with a number in it, a bracket that doesn't
  close) is an ordinary one, so a model that writes moves some other way still reads, as text. A number after a letter
  (`x3`) or with a 0 in it (`360`) stays a number.
  In an answer with move rows, an input inside an ordinary sentence is drawn too (`hint::inlineMoves`: "might use 2146
  instead of 214", "about 214+[B] while jumping"): a button in brackets, three digits or more, or two before a plus or
  a bracket; the line wraps a word at a time with them in it. In other answers a number stays a number.
- **Pins** (`hint::Pin`): one text file each,
  `banana/ask/<system>/<the game's file without its extension>/<time>-<n>.txt` on the card, the title on the first
  line, a blank line, then the answer. BananaDS's menu reads and writes the same files (its system "Nintendo DS"), so
  a DS game's pins are one set whichever menu pinned them.
- **The log**: `game panel: Ask <provider>, <model>` (or why it is off) at every game, `ask: ...` for each question
  and answer, in banana-ui's log. The key is never written there.

- **banana-ask** (`ui/src/ask.cpp`): the same requests for an emulator that draws its own menu over both screens,
  one question a run. `banana-ask check` says whether hints.conf can be used; `banana-ask ask --dir <folder> [--new]
  [--png <file>] --game <name> --system <name> --rom <file> <question>` prints the answer (and `Sites: ...` last when
  a search was cited) and keeps the conversation in the folder for the next question (BananaDS: `/run/banana/ask-ds`).

## Tests

`ui/tests/hint-test.cpp` (in `ui/tests/run.sh`): hints.conf, the requests for both kinds of server, the answers read
(markdown, the cited sites, a refusal, a key refused, an answer cut off), and a conversation through libcurl against a
stand-in server on the PC (a search that pauses, a follow-up that carries the first answer, a server's error).
`run.sh` also runs the panel headless against `ui/tests/ask-server.py`: no tile without hints.conf, the start page, a
question with the screenshot (`askshot` plays the emulator's), the answer, a typed reply, More (a move list), Pin,
Done, the back button, the pinned answers listed, one opened and unpinned, with the pictures of each page in
`ui/tests/out`. `hint-test` also reads move lines (a special, a charge, a count, a full circle, sentences that aren't
moves) and saves, lists and removes pins. And `banana-ask` against the same stand-in: `check` with and without
hints.conf, a question with a picture, a follow-up that carries the conversation, and `--new`. BananaDS's side is its
`tests/menu_ask_test.c`, the menu's pages with a stand-in banana-ask.

## Not yet

The game panel is there for RetroArch, BananaFront and PPSSPP games on one screen. The other games have no second screen for
Ask today:

- **Ports** (PortMaster): `run-port` keeps the bottom panel dark and banana-ui lets go of the display while one runs.
  Ask there needs banana-ui to keep the bottom panel by a DRM lease, as it does for RetroArch (the ports' SDL is
  Banana's and already draws on display 0 only), and the port's screenshot from the top panel's plane, since a port has
  no SCREENSHOT command.
- **DS games on DraStic** (SuperDrastic's menu): BananaDS's Ask pages would carry over, with DraStic's frame for the
  picture.
- **A hotkey from anywhere** (bananad, which sees every button): the same back button, handed to whichever of the two
  above is running.
