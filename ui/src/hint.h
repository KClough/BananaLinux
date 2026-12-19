#pragma once
// banana-ui: Ask, the game panel's questions about the game being played ("where do I go next?", "how do I beat this
// boss?"), answered by a language model on the internet with the player's own account: banana/hints.conf on the card
// names the service, the key and the model. Nothing is sent anywhere until that file has a key (or a server's address).
//
// Two kinds of server: Anthropic's Messages API (Claude: the screenshot, and a web search the model may make to read a
// guide for a game it doesn't know well), and anything that speaks OpenAI's chat completions (OpenAI, OpenRouter, and
// Ollama or llama.cpp on a computer at home, with no key at all). The request runs on a thread of its own; the panel
// looks at the answer as it draws.
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace banana
{
	namespace hint
	{
		struct Config
		{
			std::string provider = "anthropic";	// anthropic | openai
			std::string key, model, url;		// url: the server's base ("" = the provider's own)
			std::string effort = "low";		// anthropic: output_config.effort ("" = not sent)
			bool search = true;				// anthropic: the web search tool
			bool shot = true;				// the game's screen with each question
			bool fallbacks = true;			// anthropic: a declined answer retried by the server on another model
			std::string why;				// readConfig: why it can't be used ("" when it can)
			bool usable() const { return why.empty(); }
			bool anthropic() const { return provider != "openai"; }
			std::string endpoint() const;	// the URL the question is posted to
		};
		// banana/hints.conf: "key = value" lines, # comments; a missing file is "not set up"
		Config readConfig(const std::string& path);

		// the system prompt: short answers for a small screen, the smallest hint first, no markdown
		extern const char* const SYSTEM;

		// the pieces, outside the thread (tests)
		std::string jsonQuote(const std::string& s);
		std::string base64(const std::string& bytes);
		// a member of the top-level object, as its JSON text exactly as the server wrote it ("" when it isn't there):
		// an answer's content goes back to the server unchanged with the next question
		std::string rawMember(const std::string& json, const std::string& key);
		// one message of the conversation, as each kind of server wants it
		struct Msg { std::string role, anthropic, openai; };
		Msg userMsg(const std::string& text, const std::string& png);
		std::string requestBody(const Config& c, const std::vector<Msg>& msgs);
		struct Reply
		{
			bool ok = false;
			std::string text;		// the answer, for the panel (markdown's ** and #'s taken out)
			std::string content;	// anthropic: the answer's content array as sent (the conversation's next turn)
			std::string stop;		// stop_reason / finish_reason
			std::string error;		// why there is no answer, for the panel
			std::vector<std::string> sources;	// the web pages the answer cites (their sites)
		};
		Reply parseReply(const Config& c, long http, const std::string& body);

		// a question as it is sent: the first one of a conversation names the game, its system and its file
		Msg questionMsg(const std::string& question, const std::string& png, bool first, const std::string& game,
			const std::string& system, const std::string& rom);
		// the request, here and now (the Conversation's thread, and banana-ask for the emulators with menus of their
		// own): msgs the conversation so far, the question last; a reply that pauses (a long web search) is sent back
		// until it ends
		struct Answer
		{
			bool ok = false;
			std::string text, error, stop;
			std::vector<std::string> sources;
			Msg reply;	// the answer as the conversation's next message
		};
		Answer askNow(const Config& c, const std::vector<Msg>& msgs);

		// a move list's line, as the model is asked to write one ("Hadoken: 236+[P]", "Jump: [A]"): the move's name,
		// then its input in parts: a direction (numpad digits: 2 down, 6 forward, 3 down-forward... as the character
		// faces right), a button (its name as the game has it, drawn in a box), or a bit of text ("+", "(hold)", "x3").
		// Anything else is an ordinary line of the answer
		struct MovePart { char kind; std::string text; };	// 'd' a direction (text: its digit), 'b' a button, 't' text
		struct MoveLine { std::string name; std::vector<MovePart> input; };
		bool parseMove(const std::string& line, MoveLine& out);
		// an ordinary line of an answer with inputs inside its words ("Kuuha Dan might use 2146 instead of 214", "about
		// 214+[B] or [D] while jumping"): its parts, in order. moves: the answer has move rows (only then is a run of
		// digits an input; elsewhere a number is a number). Empty when nothing in it is an input
		std::vector<MovePart> inlineMoves(const std::string& line, bool moves);

		// answers the player keeps for a game ("pinned"), to read again later without asking, with no Wi-Fi too: one
		// file each in <data>/ask/<system>/<the game's file without its extension>/, the title on the first line, then
		// a blank line and the answer. BananaDS's in-game menu reads and writes the same files
		struct Pin { std::string id, title, text; long long when = 0; };	// id: the file's name; when: its time
		std::string pinDir(const std::string& data, const std::string& system, const std::string& rom);
		std::vector<Pin> loadPins(const std::string& dir);	// the newest first
		bool savePin(const std::string& dir, const std::string& title, const std::string& text, std::string* id = nullptr);
		bool removePin(const std::string& dir, const std::string& id);

		// what the panel shows of the question in flight
		struct Status
		{
			int state = 0;			// 0 nothing asked, 1 asking, 2 answered, 3 failed
			int gen = 0;			// changes with every state or answer
			std::string question, text, error;
			std::vector<std::string> sources;
			double started = 0;		// (ms, the panel's clock: the seconds shown while it waits)
			int turns = 0;			// questions answered in this conversation
		};

		// the questions about one game: each follows on from the last (the server has the whole conversation) until
		// reset (a new question from the start page)
		class Conversation
		{
		public:
			Conversation();
			void reset(const std::string& game, const std::string& system, const std::string& rom);
			// a question, on a thread: png the game's screen as a PNG file's bytes ("" none); the first question
			// names the game
			void ask(const Config& c, const std::string& question, const std::string& png, double nowMs);
			Status status() const;
			bool busy() const;
			// the most questions one conversation takes (each sends the whole conversation again: a long one costs
			// more with every question)
			static constexpr int MAX_TURNS = 8;
		private:
			struct Shared;
			std::shared_ptr<Shared> sh;
			std::string game, system, rom;
		};
	}
}
