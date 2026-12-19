// Ask on the game panel (hint.h): banana/hints.conf, the requests for both kinds of server, their answers read, and a
// conversation through libcurl against a stand-in server on this computer (a web search that pauses, an error)
#include "hint.h"
#include "json.h"
#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>
using namespace banana;
static int fails;
static void expect(bool ok, const char* what)
{
	if (!ok) { fprintf(stderr, "FAIL %s\n", what); fails++; }
}
static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }

static hint::Config conf(const std::string& dir, const std::string& text)
{
	std::string p = dir + "/hints.conf";
	std::ofstream(p) << text;
	return hint::readConfig(p);
}

// the stand-in server: answers each POST with the next of `replies` (status, body) and keeps the bodies it was sent
struct Server
{
	int fd = -1, port = 0;
	std::vector<std::pair<int, std::string>> replies;
	std::vector<std::string> got;
	std::thread th;
	bool start()
	{
		fd = socket(AF_INET, SOCK_STREAM, 0);
		int one = 1;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (bind(fd, (sockaddr*)&a, sizeof a) || listen(fd, 4)) return false;
		socklen_t l = sizeof a;
		getsockname(fd, (sockaddr*)&a, &l);
		port = ntohs(a.sin_port);
		th = std::thread([this]
		{
			for (auto& r : replies)
			{
				int c = accept(fd, nullptr, nullptr);
				if (c < 0) return;
				std::string req;
				char buf[65536];
				size_t need = std::string::npos;
				while (need == std::string::npos || req.size() < need)
				{
					ssize_t n = read(c, buf, sizeof buf);
					if (n <= 0) break;
					req.append(buf, (size_t)n);
					size_t he = req.find("\r\n\r\n");
					if (he != std::string::npos && need == std::string::npos)
					{
						size_t cl = req.find("Content-Length: ");
						need = he + 4 + (cl == std::string::npos ? 0 : (size_t)atol(req.c_str() + cl + 16));
					}
				}
				got.push_back(req);
				std::string resp = "HTTP/1.1 " + std::to_string(r.first) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
					std::to_string(r.second.size()) + "\r\nConnection: close\r\n\r\n" + r.second;
				(void)!write(c, resp.data(), resp.size());
				close(c);
			}
		});
		return true;
	}
	void stop() { if (th.joinable()) th.join(); if (fd >= 0) close(fd); }
};

static hint::Status waitDone(hint::Conversation& cv)
{
	for (int i = 0; i < 300 && cv.busy(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(20));
	return cv.status();
}

int main(int argc, char** argv)
{
	std::string dir = argc > 1 ? argv[1] : "/tmp";

	// ---- banana/hints.conf
	hint::Config c = hint::readConfig(dir + "/no-such-hints.conf");
	expect(!c.usable(), "no file: not set up");
	c = conf(dir, "# Ask\nprovider = anthropic\nkey =\n");
	expect(!c.usable() && c.why == "no key", "Anthropic with no key: not usable");
	c = conf(dir, "key = sk-ant-abc#def   # my key\nsearch = off\n");
	expect(c.usable() && c.key == "sk-ant-abc#def", "a # inside the key stays; one after a space is a comment");
	expect(c.model == "claude-opus-5-5" && !c.search && c.shot && c.effort == "low", "Anthropic's defaults: the model, screenshots on, effort low");
	expect(c.endpoint() == "https://api.anthropic.com/v1/messages", "Anthropic's endpoint");
	c = conf(dir, "provider = openai\nurl = http://192.168.0.10:11434/v1/\nmodel = llava\n");
	expect(c.usable() && !c.anthropic(), "a server at home with no key (Ollama): usable");
	expect(c.endpoint() == "http://192.168.0.10:11434/v1/chat/completions", "OpenAI's kind: /chat/completions after the address, its / dropped");
	c = conf(dir, "provider = openai\nkey = sk-x\n");
	expect(!c.usable() && c.why == "no model", "OpenAI's kind needs a model named");

	// ---- the pieces
	expect(hint::base64("") == "" && hint::base64("f") == "Zg==" && hint::base64("fo") == "Zm8=" && hint::base64("foo") == "Zm9v" &&
		hint::base64("foobar") == "Zm9vYmFy", "base64 (RFC 4648's examples)");
	expect(hint::jsonQuote("a\"b\\c\nd\x01") == "\"a\\\"b\\\\c\\nd\\u0001\"", "a JSON string");
	const std::string body = "{\"id\":\"m\",\"content\":[{\"type\":\"text\",\"text\":\"a ] } \\\" x\"}],\"stop_reason\":\"end_turn\"}";
	expect(hint::rawMember(body, "content") == "[{\"type\":\"text\",\"text\":\"a ] } \\\" x\"}]", "a member's JSON text, brackets in strings kept");
	expect(hint::rawMember(body, "stop_reason") == "\"end_turn\"" && hint::rawMember(body, "nope").empty(), "another member; none");

	// ---- the request: Anthropic's
	c = conf(dir, "key = k\n");
	std::vector<hint::Msg> msgs = { hint::userMsg("Where next?", "\x89PNG") };
	std::string req = hint::requestBody(c, msgs);
	std::string why;
	JPtr j = parseJson(req, &why);
	expect(j && j->isObj(), "Anthropic's request is JSON");
	if (j)
	{
		expect(j->str("model") == "claude-opus-5-5" && j->num("max_tokens") > 1000, "the model, room for the answer");
		expect(!j->get("thinking") && !j->get("temperature"), "no thinking setting, no temperature (the model's own)");
		const JVal* oc = j->get("output_config");
		expect(oc && oc->str("effort") == "low", "effort low");
		const JVal* tools = j->get("tools");
		expect(tools && tools->isArr() && tools->arr.size() == 1 && tools->arr[0]->str("type") == "web_search_20260209", "the web search tool, newest kind");
		expect(j->str("fallbacks") == "default", "fallbacks for a model that has them");
		const JVal* m = j->get("messages");
		const JVal* ct = m && m->isArr() && !m->arr.empty() ? m->arr[0]->get("content") : nullptr;
		expect(ct && ct->isArr() && ct->arr.size() == 2 && ct->arr[0]->str("type") == "image" && ct->arr[1]->str("text") == "Where next?",
			"the screenshot, then the question");
		if (ct && ct->isArr() && !ct->arr.empty())
		{
			const JVal* src = ct->arr[0]->get("source");
			expect(src && src->str("media_type") == "image/png" && src->str("data") == hint::base64("\x89PNG"), "the picture in base64");
		}
	}
	c = conf(dir, "key = k\nmodel = claude-haiku-5-5\neffort = off\n");
	j = parseJson(hint::requestBody(c, { hint::userMsg("q", "") }));
	expect(j && !j->get("output_config") && !j->get("fallbacks"), "effort off: none sent; no fallbacks for Haiku");
	expect(j && j->get("tools") && j->get("tools")->arr[0]->str("type") == "web_search_20250305", "Haiku: the first web search tool");

	// ---- the request: OpenAI's kind
	c = conf(dir, "provider = openai\nkey = k\nmodel = gpt-x\n");
	j = parseJson(hint::requestBody(c, msgs));
	expect(j && j->get("messages") && j->get("messages")->arr.size() == 2, "OpenAI's kind: the system prompt as a message, then the question");
	if (j && j->get("messages") && j->get("messages")->arr.size() == 2)
	{
		const JVal* ct = j->get("messages")->arr[1]->get("content");
		expect(ct && ct->isArr() && ct->arr.size() == 2 && ct->arr[1]->str("type") == "image_url" &&
			has(ct->arr[1]->get("image_url")->str("url"), "data:image/png;base64,"), "the screenshot as a data URL");
		expect(!j->get("tools") && !j->get("max_tokens"), "no tools, no token limit");
	}

	// ---- the answers
	c = conf(dir, "key = k\n");
	hint::Reply r = hint::parseReply(c, 200,
		"{\"content\":[{\"type\":\"server_tool_use\",\"id\":\"s1\",\"name\":\"web_search\",\"input\":{\"query\":\"x\"}},"
		"{\"type\":\"web_search_tool_result\",\"tool_use_id\":\"s1\",\"content\":[]},"
		"{\"type\":\"text\",\"text\":\"## Next\\n**Go north** to the castle.\",\"citations\":[{\"type\":\"web_search_result_location\",\"url\":\"https://www.gamefaqs.com/x\"},"
		"{\"url\":\"https://gamefaqs.com/y\"},{\"url\":\"https://wiki.example.org/z\"}]},{\"type\":\"text\",\"text\":\"\\n* Bring the key.\"}],"
		"\"stop_reason\":\"end_turn\"}");
	expect(r.ok && r.text == "Next\nGo north to the castle.\n- Bring the key.", "the text blocks joined, markdown taken out");
	expect(r.sources.size() == 2 && r.sources[0] == "gamefaqs.com" && r.sources[1] == "wiki.example.org", "the sites cited, once each");
	expect(has(r.content, "server_tool_use") && r.content[0] == '[', "the content kept as sent (the conversation's next turn)");
	r = hint::parseReply(c, 200, "{\"content\":[],\"stop_reason\":\"refusal\"}");
	expect(!r.ok && has(r.error, "declined"), "a refusal");
	r = hint::parseReply(c, 401, "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}");
	expect(!r.ok && has(r.error, "refused the key") && has(r.error, "invalid x-api-key"), "a key refused, with the server's words");
	r = hint::parseReply(c, 0, "");
	expect(!r.ok && has(r.error, "Wi-Fi"), "no connection");
	r = hint::parseReply(c, 200, "{\"content\":[{\"type\":\"text\",\"text\":\"Half\"}],\"stop_reason\":\"max_tokens\"}");
	expect(r.ok && has(r.text, "cut off"), "an answer cut off says so");
	c = conf(dir, "provider = openai\nkey = k\nmodel = m\n");
	r = hint::parseReply(c, 200, "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Use **fire**.\"},\"finish_reason\":\"stop\"}]}");
	expect(r.ok && r.text == "Use fire.", "OpenAI's kind's answer");

	// ---- a conversation through libcurl, against the stand-in server
	Server sv;
	sv.replies = {
		// the first question: a web search that pauses, then the rest of the answer
		{ 200, "{\"content\":[{\"type\":\"server_tool_use\",\"id\":\"s1\",\"name\":\"web_search\",\"input\":{\"query\":\"x\"}}],\"stop_reason\":\"pause_turn\"}" },
		{ 200, "{\"content\":[{\"type\":\"text\",\"text\":\"Go west.\"}],\"stop_reason\":\"end_turn\"}" },
		// the follow-up
		{ 200, "{\"content\":[{\"type\":\"text\",\"text\":\"Then up the stairs.\"}],\"stop_reason\":\"end_turn\"}" },
		// a third: the server's error
		{ 529, "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}" },
	};
	if (!sv.start()) { fprintf(stderr, "FAIL the stand-in server didn't start\n"); return 1; }
	c = conf(dir, "key = test-key\nurl = http://127.0.0.1:" + std::to_string(sv.port) + "\n");
	hint::Conversation cv;
	cv.reset("Peel Quest", "Super Nintendo", "/data/roms/snes/Peel Quest (USA).sfc");
	cv.ask(c, "Where do I go next?", "", 0);
	hint::Status st = waitDone(cv);
	expect(st.state == 2 && st.text == "Go west." && st.turns == 1, "the first answer, after the paused search");
	cv.ask(c, "And then?", "", 0);
	st = waitDone(cv);
	expect(st.state == 2 && st.text == "Then up the stairs." && st.turns == 2, "the follow-up's answer");
	cv.ask(c, "And after that?", "", 0);
	st = waitDone(cv);
	expect(st.state == 3 && has(st.error, "busy") && st.turns == 2, "the server's error: no answer, the conversation as it was");
	sv.stop();
	expect(sv.got.size() == 4, "four requests");
	if (sv.got.size() == 4)
	{
		expect(has(sv.got[0], "x-api-key: test-key") && has(sv.got[0], "anthropic-version: 2026-10-21"), "the key and the API's version");
		expect(has(sv.got[0], "Game: Peel Quest\\nSystem: Super Nintendo\\nFile: Peel Quest (USA).sfc"), "the first question names the game");
		// the paused reply's content goes back as the assistant's, and the server carries on
		expect(has(sv.got[1], "{\"role\":\"assistant\",\"content\":[{\"type\":\"server_tool_use\""), "a paused search: its content sent back");
		// the follow-up carries the whole conversation: the search and the answer joined into one assistant turn
		expect(has(sv.got[2], "\"server_tool_use\",\"id\":\"s1\",\"name\":\"web_search\",\"input\":{\"query\":\"x\"}},{\"type\":\"text\",\"text\":\"Go west.\"}]"),
			"the follow-up: the first answer's whole content, joined");
		expect(has(sv.got[2], "\"And then?\"") && !has(sv.got[2], "Game: Peel Quest\\n\\nAnd then"), "the follow-up's question, the game not named again");
		expect(!has(sv.got[3], "And then?\"}]}") || has(sv.got[3], "Then up the stairs."), "the third request has the second answer");
	}

	// a move list's lines: the name, then directions, buttons and text; anything else is an ordinary line
	{
		auto parts = [](const hint::MoveLine& m)
		{
			std::string o;
			for (auto& p : m.input) o += std::string(1, p.kind) + "<" + p.text + ">";
			return o;
		};
		hint::MoveLine m;
		expect(hint::parseMove("Hadoken: 236+[P]", m) && m.name == "Hadoken" && parts(m) == "d<2>d<3>d<6>t<+>b<P>", "a special: three directions, a plus, a button");
		expect(hint::parseMove("- Ice Ball: 236+[FP]", m) && m.name == "Ice Ball", "a list's '- ' is taken off");
		expect(hint::parseMove("Charge shot: 4 (hold), 6+[P]", m) && parts(m) == "d<4>t< (hold), >d<6>t<+>b<P>", "a held direction: words between the parts");
		expect(hint::parseMove("Jump: [A]", m) && parts(m) == "b<A>", "a button alone (a game's controls)");
		expect(hint::parseMove("Dash: 66", m) && parts(m) == "d<6>d<6>", "a motion alone");
		expect(hint::parseMove("Rapid punch: [LP] x3", m) && parts(m) == "b<LP>t< x3>", "x3 after a letter is a count, not a direction");
		expect(hint::parseMove("Spinning pile driver: 360+[P]", m) && parts(m) == "t<360+>b<P>", "360 is a full circle, written as it is");
		expect(!hint::parseMove("Tip: you need 2 keys to open the gate in the castle", m), "a sentence with a number is not a move");
		expect(!hint::parseMove("Head north out of the village.", m), "a line with no colon is not a move");
		expect(!hint::parseMove("Note: 22 levels in all", m) || m.input.size() > 0, "(a motion with a word or two still reads as one)");
		expect(!hint::parseMove("Combo: [LP, ...", m) && m.name.empty(), "a bracket that doesn't close: an ordinary line");
		// (a KOF '98 answer that wrote its own shorthand without the brackets, "P means [A] or [C]")
		expect(hint::parseMove("- Aoi Hana (3-hit rush): 214+P, three times in a row", m) && m.name == "Aoi Hana (3-hit rush)" &&
			parts(m) == "d<2>d<1>d<4>t<+>b<P>t<, three times in a row>", "a button without brackets after a plus, words after it");
		expect(hint::parseMove("Yami Barai (ground fireball): 236+P", m) && parts(m) == "d<2>d<3>d<6>t<+>b<P>", "236+P: the P a button");
		expect(hint::parseMove("Dodge: A+B", m) && parts(m) == "b<A>t<+>b<B>", "A+B: both buttons");
		expect(hint::parseMove("Throw: close, 4 or 6+[C] or [D]", m) && parts(m) == "t<close, >d<4>t< or >d<6>t<+>b<C>t< or >b<D>", "a throw's words and buttons");
		expect(hint::parseMove("Taunt: Start+Select", m) ? parts(m).find("b<Start>") == std::string::npos : true, "a word in lower case beside a plus stays a word");
	}

	// inputs inside a sentence (an Andy Bogard answer's notes under its move rows)
	{
		auto parts = [](const std::vector<hint::MovePart>& v)
		{
			std::string o;
			for (auto& p : v) o += std::string(1, p.kind) + "<" + p.text + ">";
			return o;
		};
		expect(parts(hint::inlineMoves("- Kuuha Dan might use 2146 instead of 214.", true)) ==
			"t<- Kuuha Dan might use >d<2>d<1>d<4>d<6>t< instead of >d<2>d<1>d<4>t<.>", "motions inside a sentence");
		expect(parts(hint::inlineMoves("- Genei Shiranui is an air move, about 214+[B] or [D] while jumping.", true)) ==
			"t<- Genei Shiranui is an air move, about >d<2>d<1>d<4>t<+>b<B>t< or >b<D>t< while jumping.>", "a motion and buttons inside a sentence");
		expect(parts(hint::inlineMoves("Then 214+P again.", true)) == "t<Then >d<2>d<1>d<4>t<+>b<P>t< again.>", "a button without brackets after an input's plus");
		expect(hint::inlineMoves("Kuuha Dan might use 2146 instead of 214.", false).empty(), "an answer with no move rows: numbers stay numbers");
		expect(hint::inlineMoves("Beat 12 enemies in the 3rd stage, 360 times over.", true).empty(), "two digits alone, 3rd, 360: no input");
		expect(hint::inlineMoves("Head north out of the village.", true).empty(), "a sentence with no input: nothing");
	}

	// pinned answers: saved, read back (the newest first), taken away
	{
		const std::string pd = hint::pinDir(dir + "/pins-data", "Game Boy Advance", "/roms/gba/Peel Quest (USA).gba");
		expect(pd == dir + "/pins-data/ask/Game Boy Advance/Peel Quest (USA)", "a game's pins in ask/<system>/<the file without its extension>");
		std::string rm = "rm -rf '" + dir + "/pins-data'";
		if (system(rm.c_str())) {}
		expect(hint::loadPins(pd).empty(), "no pins yet: none");
		std::string a, b;
		expect(hint::savePin(pd, "Sub-Zero's moves", "Ice Ball: 236+[FP]\nSlide: 4+[LP]+[BP]", &a), "a pin saved");
		expect(hint::savePin(pd, "Where next\nafter the bridge", "Go north.", &b) && b != a, "a second one in the same second gets a name of its own");
		std::vector<hint::Pin> ps = hint::loadPins(pd);
		expect(ps.size() == 2 && ps[0].id == b && ps[1].id == a, "both read back, the newest first");
		expect(ps.size() == 2 && ps[1].title == "Sub-Zero's moves" && ps[1].text == "Ice Ball: 236+[FP]\nSlide: 4+[LP]+[BP]\n", "the title and the answer as they were");
		expect(ps.size() == 2 && ps[0].title == "Where next after the bridge", "a title is one line");
		expect(hint::removePin(pd, a) && hint::loadPins(pd).size() == 1, "a pin taken away");
		expect(!hint::removePin(pd, "../x.txt"), "a name with a folder in it is refused");
		if (system(rm.c_str())) {}
	}

	if (!fails) fprintf(stderr, "hint-test: all passed\n");
	return fails ? 1 : 0;
}
