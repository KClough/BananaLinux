// banana-ui: Ask (hint.h): banana/hints.conf, the requests to the model's server and its answers, on a thread
#include "hint.h"
#include "json.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <thread>
#include <ctime>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace banana
{
	namespace hint
	{
		const char* const SYSTEM =
			"You help someone who is playing a video game on a small handheld with two screens. They ask for quick "
			"help while they play: where to go next, how to beat a boss, how to solve a puzzle, where to find an item, "
			"or what a character's moves and controls are. The game, its system and its file name are in their first "
			"message. A screenshot of the game's screen as it is now may come with a question: use it to work out where "
			"they are and what they are looking at.\n"
			"Your answer is read on a 4-inch screen in a plain font. Write plain text: no markdown, no headings, no "
			"tables, no bold. Keep it short: the smallest hint that gets them moving again, in two to five short "
			"sentences, or a short list with a '-' at the start of each line. Don't give away story events or later "
			"parts of the game they didn't ask about. When they ask for more detail, give the full answer.\n"
			"When you list moves or controls, put each one on a line of its own as 'Name: input'. Write directions as "
			"numpad digits, for the character facing right: 2 down, 6 forward, 4 back, 8 up, 3 down-forward, 1 down-back, "
			"9 up-forward, 7 up-back (236 is a quarter circle forward). Write each button in square brackets with the "
			"game's own name for it, a shorthand for a group of buttons too ([P] for any punch), and use square brackets "
			"for nothing else. For example 'Hadoken: 236+[P]', "
			"'Charge shot: 4 (hold), 6+[P]', 'Jump: [A]'.\n"
			"Name buttons as the game's own system labels them. If you are not sure about this particular game, say so "
			"plainly instead of guessing; when you can search the web, look the game up in a guide or wiki before you "
			"answer a question about an obscure game.";

		std::string Config::endpoint() const
		{
			std::string u = url;
			while (!u.empty() && u.back() == '/') u.pop_back();
			if (anthropic()) return (u.empty() ? std::string("https://api.anthropic.com") : u) + "/v1/messages";
			return (u.empty() ? std::string("https://api.openai.com/v1") : u) + "/chat/completions";
		}

		namespace
		{
			std::string trim(const std::string& t)
			{
				size_t a = 0, b = t.size();
				while (a < b && isspace((unsigned char)t[a])) a++;
				while (b > a && isspace((unsigned char)t[b - 1])) b--;
				return t.substr(a, b - a);
			}
			bool on(const std::string& v) { return v == "on" || v == "yes" || v == "true" || v == "1"; }
			bool startsWith(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }
			// the models that take the newest web search tool (its results filtered by the model before it reads
			// them); the others take the first one
			bool newSearch(const std::string& m)
			{
				for (const char* p : { "claude-opus-5", "claude-opus-4-6", "claude-opus-4-7", "claude-opus-4-8", "claude-sonnet-5",
					"claude-sonnet-4-6", "claude-fable", "claude-mythos" })
					if (startsWith(m, p)) return true;
				return false;
			}
			// the models the server can retry on another when its safety checks decline a question ("fallbacks")
			bool takesFallbacks(const std::string& m)
			{
				return startsWith(m, "claude-opus-5") || startsWith(m, "claude-fable-5") || startsWith(m, "claude-sonnet-5-5");
			}
		}

		Config readConfig(const std::string& path)
		{
			Config c;
			std::ifstream f(path);
			if (!f) { c.why = "not set up"; return c; }
			std::string ln;
			bool modelSet = false;
			while (std::getline(f, ln))
			{
				// a comment: # at the line's start, or after a space (a key never has " #" in it)
				size_t h = ln.find('#');
				while (h != std::string::npos && h > 0 && !isspace((unsigned char)ln[h - 1])) h = ln.find('#', h + 1);
				if (h != std::string::npos) ln.erase(h);
				const size_t eq = ln.find('=');
				if (eq == std::string::npos) continue;
				std::string k = trim(ln.substr(0, eq)), v = trim(ln.substr(eq + 1));
				if (k == "provider") c.provider = v == "openai" ? "openai" : "anthropic";
				else if (k == "key") c.key = v;
				else if (k == "model") { c.model = v; modelSet = !v.empty(); }
				else if (k == "url") c.url = v;
				else if (k == "effort") c.effort = v == "off" ? "" : v;
				else if (k == "search") c.search = on(v);
				else if (k == "screenshot") c.shot = on(v);
				else if (k == "fallbacks") c.fallbacks = on(v);
			}
			if (!modelSet && c.anthropic()) c.model = "claude-opus-5-5";
			if (c.anthropic() && c.key.empty()) c.why = "no key";
			else if (!c.anthropic() && c.key.empty() && c.url.empty()) c.why = "no key or server address";
			else if (c.model.empty()) c.why = "no model";
			return c;
		}

		std::string jsonQuote(const std::string& s)
		{
			std::string o = "\"";
			for (unsigned char ch : s)
			{
				switch (ch)
				{
				case '"': o += "\\\""; break;
				case '\\': o += "\\\\"; break;
				case '\n': o += "\\n"; break;
				case '\r': o += "\\r"; break;
				case '\t': o += "\\t"; break;
				default:
					if (ch < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", ch); o += b; }
					else o += (char)ch;
				}
			}
			return o + "\"";
		}

		std::string base64(const std::string& in)
		{
			static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
			std::string o;
			o.reserve((in.size() + 2) / 3 * 4);
			size_t i = 0;
			for (; i + 2 < in.size(); i += 3)
			{
				const unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8 | (unsigned char)in[i + 2];
				o += T[v >> 18]; o += T[v >> 12 & 63]; o += T[v >> 6 & 63]; o += T[v & 63];
			}
			if (i + 1 == in.size())
			{
				const unsigned v = (unsigned char)in[i] << 16;
				o += T[v >> 18]; o += T[v >> 12 & 63]; o += "==";
			}
			else if (i + 2 == in.size())
			{
				const unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8;
				o += T[v >> 18]; o += T[v >> 12 & 63]; o += T[v >> 6 & 63]; o += '=';
			}
			return o;
		}

		namespace
		{
			void ws(const std::string& j, size_t& i) { while (i < j.size() && isspace((unsigned char)j[i])) i++; }
			// past one value (a string, a number, an object, an array...): false when the text ends first
			bool skipValue(const std::string& j, size_t& i)
			{
				ws(j, i);
				if (i >= j.size()) return false;
				if (j[i] == '"')
				{
					for (i++; i < j.size(); i++)
					{
						if (j[i] == '\\') i++;
						else if (j[i] == '"') { i++; return true; }
					}
					return false;
				}
				if (j[i] == '{' || j[i] == '[')
				{
					int depth = 0;
					for (; i < j.size(); i++)
					{
						const char c = j[i];
						if (c == '"') { if (!skipValue(j, i)) return false; i--; continue; }
						if (c == '{' || c == '[') depth++;
						else if (c == '}' || c == ']') { if (--depth == 0) { i++; return true; } }
					}
					return false;
				}
				while (i < j.size() && j[i] != ',' && j[i] != '}' && j[i] != ']' && !isspace((unsigned char)j[i])) i++;
				return true;
			}
		}

		std::string rawMember(const std::string& j, const std::string& key)
		{
			size_t i = 0;
			ws(j, i);
			if (i >= j.size() || j[i] != '{') return "";
			i++;
			for (;;)
			{
				ws(j, i);
				if (i >= j.size() || j[i] == '}') return "";
				const size_t k0 = i;
				if (!skipValue(j, i)) return "";
				const std::string k = j.substr(k0 + 1, i - k0 - 2);
				ws(j, i);
				if (i >= j.size() || j[i] != ':') return "";
				i++;
				ws(j, i);
				const size_t v0 = i;
				if (!skipValue(j, i)) return "";
				if (k == key) return j.substr(v0, i - v0);
				ws(j, i);
				if (i < j.size() && j[i] == ',') i++;
			}
		}

		Msg userMsg(const std::string& text, const std::string& png)
		{
			Msg m;
			m.role = "user";
			if (png.empty())
			{
				m.anthropic = jsonQuote(text);
				m.openai = jsonQuote(text);
				return m;
			}
			const std::string b64 = base64(png);
			// (the picture before the words, as Anthropic's documents put it)
			m.anthropic = "[{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":\"image/png\",\"data\":\"" + b64 +
				"\"}},{\"type\":\"text\",\"text\":" + jsonQuote(text) + "}]";
			m.openai = "[{\"type\":\"text\",\"text\":" + jsonQuote(text) + "},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64," +
				b64 + "\"}}]";
			return m;
		}

		std::string requestBody(const Config& c, const std::vector<Msg>& msgs)
		{
			std::string b = "{\"model\":" + jsonQuote(c.model);
			if (c.anthropic())
			{
				// (thinking: the model's own choice, not sent; effort low keeps a hint quick, the screen short)
				b += ",\"max_tokens\":16000,\"system\":" + jsonQuote(SYSTEM);
				if (!c.effort.empty()) b += ",\"output_config\":{\"effort\":" + jsonQuote(c.effort) + "}";
				if (c.search)
					b += std::string(",\"tools\":[{\"type\":\"") + (newSearch(c.model) ? "web_search_20260209" : "web_search_20250305") +
						"\",\"name\":\"web_search\",\"max_uses\":3}]";
				if (c.fallbacks && takesFallbacks(c.model)) b += ",\"fallbacks\":\"default\"";
				b += ",\"messages\":[";
				for (size_t i = 0; i < msgs.size(); i++)
					b += (i ? "," : "") + std::string("{\"role\":") + jsonQuote(msgs[i].role) + ",\"content\":" + msgs[i].anthropic + "}";
			}
			else
			{
				// (no token limit: OpenAI's newer models refuse max_tokens, other servers don't know max_completion_tokens)
				b += ",\"messages\":[{\"role\":\"system\",\"content\":" + jsonQuote(SYSTEM) + "}";
				for (auto& m : msgs)
					b += ",{\"role\":" + jsonQuote(m.role) + ",\"content\":" + m.openai + "}";
			}
			return b + "]}";
		}

		namespace
		{
			// the model's markdown, for a plain screen: **bold** and __bold__ marks, "# " headings, "* " bullets as "- "
			std::string plain(const std::string& t)
			{
				std::string o;
				std::istringstream in(t);
				std::string ln;
				bool first = true;
				while (std::getline(in, ln))
				{
					size_t a = 0;
					while (a < ln.size() && ln[a] == '#') a++;
					if (a > 0 && a < ln.size() && ln[a] == ' ') ln.erase(0, a + 1);
					if (ln.size() > 1 && ln[0] == '*' && ln[1] == ' ') ln[0] = '-';
					std::string r;
					for (size_t i = 0; i < ln.size(); i++)
					{
						if (i + 1 < ln.size() && ((ln[i] == '*' && ln[i + 1] == '*') || (ln[i] == '_' && ln[i + 1] == '_'))) { i++; continue; }
						r += ln[i];
					}
					if (!first) o += '\n';
					o += r;
					first = false;
				}
				while (!o.empty() && (o.back() == '\n' || o.back() == ' ')) o.pop_back();
				return o;
			}
			std::string site(const std::string& url)
			{
				size_t a = url.find("://");
				a = a == std::string::npos ? 0 : a + 3;
				size_t b = url.find('/', a);
				std::string h = url.substr(a, b == std::string::npos ? std::string::npos : b - a);
				if (startsWith(h, "www.")) h.erase(0, 4);
				return h;
			}
			std::string serverError(const JVal* root, long http, const std::string& body)
			{
				std::string msg;
				if (root)
					if (const JVal* e = root->get("error"))
						msg = e->isObj() ? e->str("message") : e->isStr() ? e->s : "";
				if (http == 401 || http == 403) return "The server refused the key in banana/hints.conf" + (msg.empty() ? "." : ": " + msg);
				if (http == 404) return "The server doesn't know that model or address" + (msg.empty() ? "." : ": " + msg);
				if (http == 429) return "Too many questions, or the account is out of credit" + (msg.empty() ? "." : ": " + msg);
				if (http >= 500) return "The server is busy or down (" + std::to_string(http) + "): try again in a moment.";
				if (!msg.empty()) return msg;
				if (http == 0) return "No answer from the server: check Wi-Fi.";
				return "The server's answer couldn't be read (" + std::to_string(http) + ", " + std::to_string(body.size()) + " bytes).";
			}
		}

		Reply parseReply(const Config& c, long http, const std::string& body)
		{
			Reply r;
			std::string why;
			JPtr root = parseJson(body, &why);
			if (http != 200 || !root || !root->isObj() || root->get("error"))
			{
				r.error = serverError(root.get(), http, body);
				return r;
			}
			if (c.anthropic())
			{
				r.stop = root->str("stop_reason");
				const JVal* content = root->get("content");
				std::string text;
				if (content && content->isArr())
					for (auto& b : content->arr)
					{
						if (!b->isObj() || b->str("type") != "text") continue;
						text += b->str("text");
						if (const JVal* cites = b->get("citations"))
							if (cites->isArr())
								for (auto& ct : cites->arr)
								{
									std::string s = ct->isObj() ? site(ct->str("url")) : "";
									if (!s.empty() && std::find(r.sources.begin(), r.sources.end(), s) == r.sources.end()) r.sources.push_back(s);
								}
					}
				r.content = rawMember(body, "content");
				r.text = plain(text);
				if (r.stop == "refusal") { r.error = "The model declined to answer that one."; return r; }
				if (r.text.empty() && r.stop != "pause_turn") { r.error = "The answer came back empty."; return r; }
				if (r.stop == "max_tokens") r.text += "\n(The answer was cut off.)";
				r.ok = true;
				return r;
			}
			const JVal* ch = root->get("choices");
			if (!ch || !ch->isArr() || ch->arr.empty() || !ch->arr[0]->isObj()) { r.error = serverError(root.get(), http, body); return r; }
			r.stop = ch->arr[0]->str("finish_reason");
			const JVal* m = ch->arr[0]->get("message");
			r.text = plain(m && m->isObj() ? m->str("content") : "");
			if (r.text.empty()) { r.error = "The answer came back empty."; return r; }
			if (r.stop == "length") r.text += "\n(The answer was cut off.)";
			r.ok = true;
			return r;
		}

		// ---- the request, on its own thread --------------------------------------------------------------------
		namespace
		{
			// libcurl, dlopen()ed as the rest of banana-ui does (settings_curl.h), with the header list too
			struct CurlLib
			{
				void* (*init)(void) = nullptr;
				int (*setopt)(void*, int, ...) = nullptr;
				int (*perform)(void*) = nullptr;
				int (*getinfo)(void*, int, ...) = nullptr;
				void (*cleanup)(void*) = nullptr;
				void* (*slistAppend)(void*, const char*) = nullptr;
				void (*slistFree)(void*) = nullptr;
				bool load()
				{
					void* l = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
					if (!l) return false;
					init = (void* (*)(void))dlsym(l, "curl_easy_init");
					setopt = (int (*)(void*, int, ...))dlsym(l, "curl_easy_setopt");
					perform = (int (*)(void*))dlsym(l, "curl_easy_perform");
					getinfo = (int (*)(void*, int, ...))dlsym(l, "curl_easy_getinfo");
					cleanup = (void (*)(void*))dlsym(l, "curl_easy_cleanup");
					slistAppend = (void* (*)(void*, const char*))dlsym(l, "curl_slist_append");
					slistFree = (void (*)(void*))dlsym(l, "curl_slist_free_all");
					return init && setopt && perform && getinfo && cleanup && slistAppend && slistFree;
				}
			};
			size_t onData(char* p, size_t sz, size_t n, void* u) { ((std::string*)u)->append(p, sz * n); return sz * n; }

			// the POST: the HTTP status (0: no connection, -1: no libcurl), the answer's body in out
			long post(const Config& c, const std::string& body, std::string& out)
			{
				static CurlLib cu;
				static bool loaded = cu.load();
				if (!loaded) { out = "libcurl isn't there"; return -1; }
				void* h = cu.init();
				if (!h) return -1;
				enum { WRITEDATA = 10001, URL = 10002, POSTFIELDS = 10015, USERAGENT = 10018, HTTPHEADER = 10023, POSTFIELDSIZE = 60,
					WRITEFUNCTION = 20011, TIMEOUT = 13, CONNECTTIMEOUT = 78, NOSIGNAL = 99, RESPONSE_CODE = 0x200002 };
				void* hd = nullptr;
				hd = cu.slistAppend(hd, "Content-Type: application/json");
				if (c.anthropic())
				{
					hd = cu.slistAppend(hd, ("x-api-key: " + c.key).c_str());
					hd = cu.slistAppend(hd, "anthropic-version: 2026-10-21");
					if (c.fallbacks && takesFallbacks(c.model)) hd = cu.slistAppend(hd, "anthropic-beta: server-side-fallback-2026-07-01");
				}
				else if (!c.key.empty()) hd = cu.slistAppend(hd, ("Authorization: Bearer " + c.key).c_str());
				const std::string url = c.endpoint();
				cu.setopt(h, URL, url.c_str());
				cu.setopt(h, HTTPHEADER, hd);
				cu.setopt(h, POSTFIELDS, body.data());
				cu.setopt(h, POSTFIELDSIZE, (long)body.size());
				cu.setopt(h, USERAGENT, "BananaOS Ask");
				cu.setopt(h, NOSIGNAL, 1L);
				cu.setopt(h, CONNECTTIMEOUT, 15L);
				cu.setopt(h, TIMEOUT, 180L);	// (a web search or two, then the answer: half a minute is usual)
				cu.setopt(h, WRITEFUNCTION, onData);
				cu.setopt(h, WRITEDATA, &out);
				long code = 0;
				if (cu.perform(h) == 0) cu.getinfo(h, RESPONSE_CODE, &code);
				cu.cleanup(h);
				cu.slistFree(hd);
				return code;
			}
			// one content array's members, to join two of them ("[a,b]" + "[c]" -> "[a,b,c]")
			std::string inner(const std::string& arr)
			{
				size_t a = arr.find('['), b = arr.rfind(']');
				return a == std::string::npos || b == std::string::npos || b <= a ? "" : trim(arr.substr(a + 1, b - a - 1));
			}
		}

		struct Conversation::Shared
		{
			mutable std::mutex mu;
			std::vector<Msg> msgs;		// the questions and answers so far (the next request sends them all)
			Status st;
		};

		Conversation::Conversation() : sh(std::make_shared<Shared>()) {}

		void Conversation::reset(const std::string& g, const std::string& s, const std::string& r)
		{
			game = g; system = s; rom = r;
			// (a request still running finishes into the old one, which nobody looks at any more)
			auto fresh = std::make_shared<Shared>();
			{
				std::lock_guard<std::mutex> l(sh->mu);
				fresh->st.gen = sh->st.gen + 1;
			}
			sh = fresh;
		}

		bool Conversation::busy() const { std::lock_guard<std::mutex> l(sh->mu); return sh->st.state == 1; }

		Status Conversation::status() const { std::lock_guard<std::mutex> l(sh->mu); return sh->st; }

		Msg questionMsg(const std::string& question, const std::string& png, bool first, const std::string& game,
			const std::string& system, const std::string& rom)
		{
			std::string text = question;
			if (first)
			{
				std::string file = rom.substr(rom.find_last_of('/') + 1);
				text = "Game: " + game + "\nSystem: " + system + (file.empty() ? "" : "\nFile: " + file) + "\n\n" + question;
			}
			if (!png.empty()) text += "\n(The screenshot is the game's screen right now.)";
			return userMsg(text, png);
		}

		Answer askNow(const Config& c, const std::vector<Msg>& msgs)
		{
			Answer a;
			std::string content;
			Reply r;
			// a long web search ends a reply early (pause_turn): the conversation so far goes back and the server
			// carries on where it was; a few times at most
			for (int round = 0; round < 4; round++)
			{
				std::vector<Msg> send = msgs;
				if (!content.empty()) send.push_back({ "assistant", "[" + content + "]", "" });
				std::string body;
				long http = post(c, requestBody(c, send), body);
				r = parseReply(c, http, body);
				if (!r.ok && r.error.empty()) r.error = "The answer couldn't be read.";
				if (!r.error.empty()) break;
				const std::string more = inner(r.content);
				content += (content.empty() || more.empty() ? "" : ",") + more;
				if (!r.text.empty()) a.text += (a.text.empty() ? "" : "\n") + r.text;
				for (auto& x : r.sources) if (std::find(a.sources.begin(), a.sources.end(), x) == a.sources.end()) a.sources.push_back(x);
				if (r.stop != "pause_turn") break;
			}
			a.stop = r.stop;
			if (!r.error.empty()) { a.error = r.error; return a; }
			a.ok = true;
			a.reply = { "assistant", c.anthropic() ? "[" + content + "]" : "", jsonQuote(a.text) };
			return a;
		}

		void Conversation::ask(const Config& c, const std::string& question, const std::string& png, double nowMs)
		{
			std::vector<Msg> msgs;
			{
				std::lock_guard<std::mutex> l(sh->mu);
				if (sh->st.state == 1) return;
				msgs = sh->msgs;
				msgs.push_back(questionMsg(question, png, msgs.empty(), game, system, rom));
				sh->st.state = 1;
				sh->st.question = question;
				sh->st.text.clear(); sh->st.error.clear(); sh->st.sources.clear();
				sh->st.started = nowMs;
				sh->st.gen++;
			}
			std::shared_ptr<Shared> s = sh;
			std::thread([s, c, msgs]() mutable
			{
				Answer a = askNow(c, msgs);
				std::lock_guard<std::mutex> l(s->mu);
				if (!a.ok)
				{
					s->st.state = 3;
					s->st.error = a.error;
					fprintf(stderr, "ask: no answer: %s\n", a.error.c_str());
				}
				else
				{
					// (the question and its answer join the conversation only once answered: a failed one is asked again
					// as it was)
					s->msgs = msgs;
					s->msgs.push_back(a.reply);
					s->st.state = 2;
					s->st.text = a.text;
					s->st.sources = a.sources;
					s->st.turns++;
					fprintf(stderr, "ask: answered (%zu characters, %zu sources, stop %s)\n", a.text.size(), a.sources.size(), a.stop.c_str());
				}
				s->st.gen++;
			}).detach();
		}

		// ---- a move list's lines ---------------------------------------------------------------------------------
		bool parseMove(const std::string& line, MoveLine& out)
		{
			out = MoveLine();
			std::string l = line;
			while (!l.empty() && (l[0] == ' ' || l[0] == '\t')) l.erase(0, 1);
			if (l.compare(0, 2, "- ") == 0 || l.compare(0, 2, "* ") == 0) l.erase(0, 2);
			else if (l.compare(0, 4, "\xe2\x80\xa2 ") == 0) l.erase(0, 4);	// (a bullet, U+2022)
			const size_t colon = l.find(": ");
			if (colon == std::string::npos || colon == 0 || colon > 60) return false;
			const std::string name = l.substr(0, colon), in = l.substr(colon + 2);
			if (name.find('[') != std::string::npos || in.empty() || in.size() > 80) return false;
			int buttons = 0, dirs = 0, words = 0;
			std::string text;
			auto flush = [&]()
			{
				if (text.empty()) return;
				out.input.push_back({ 't', text });
				for (size_t i = 0; i < text.size(); i++)
					if (isalpha((unsigned char)text[i]) && (i == 0 || !isalpha((unsigned char)text[i - 1]))) words++;
				text.clear();
			};
			for (size_t i = 0; i < in.size();)
			{
				const char c = in[i];
				if (c == '[')
				{
					const size_t e = in.find(']', i);
					if (e == std::string::npos || e == i + 1 || e - i > 17) { out = MoveLine(); return false; }
					flush();
					out.input.push_back({ 'b', in.substr(i + 1, e - i - 1) });
					buttons++;
					i = e + 1;
				}
				else if (c >= '0' && c <= '9')
				{
					size_t e = i;
					while (e < in.size() && isdigit((unsigned char)in[e])) e++;
					const std::string run = in.substr(i, e - i);
					// a number that isn't a motion: right after a letter ("x3"), a full circle ("360"), or one with a 0
					const bool after = i > 0 && isalpha((unsigned char)in[i - 1]);
					if (after || run == "360" || run == "720" || run.find('0') != std::string::npos) text += run;
					else
					{
						flush();
						for (char d : run) { out.input.push_back({ 'd', std::string(1, d) }); dirs++; }
					}
					i = e;
				}
				else if (c == '+')
				{
					// a button written without its brackets beside a plus ("236+P", "A+B"): a short name in capitals, as a
					// model writes its own shorthand for a group of buttons ("P" for either punch) once it has said so
					size_t tb = text.size();
					while (tb > 0 && isupper((unsigned char)text[tb - 1])) tb--;
					if (text.size() - tb >= 1 && text.size() - tb <= 3 && (tb == 0 || strchr(" ,(/", text[tb - 1])))
					{
						const std::string w = text.substr(tb);
						text.erase(tb);
						flush();
						out.input.push_back({ 'b', w });
						buttons++;
					}
					text += '+';
					size_t e = ++i;
					while (e < in.size() && isupper((unsigned char)in[e])) e++;
					if (e > i && e - i <= 3 && (e == in.size() || strchr(" ,+)/", in[e])))
					{
						flush();
						out.input.push_back({ 'b', in.substr(i, e - i) });
						buttons++;
						i = e;
					}
				}
				else { text += c; i++; }
			}
			flush();
			// a move has a button, or is a motion alone ("Dash: 66"); a sentence with a number in it is not one
			const bool ok = buttons > 0 ? words <= 6 : dirs >= 2 && words <= 2;
			if (!ok) out = MoveLine();
			else out.name = name;
			return ok;
		}

		std::vector<MovePart> inlineMoves(const std::string& in, bool moves)
		{
			std::vector<MovePart> out;
			std::string text;
			int inputs = 0;
			auto flush = [&]() { if (!text.empty()) { out.push_back({ 't', text }); text.clear(); } };
			for (size_t i = 0; i < in.size();)
			{
				const char c = in[i];
				// a button in brackets ("[B]")
				if (c == '[')
				{
					const size_t e = in.find(']', i);
					if (e != std::string::npos && e > i + 1 && e - i <= 17 && in.find('[', i + 1) > e)
					{
						flush();
						out.push_back({ 'b', in.substr(i + 1, e - i - 1) });
						inputs++;
						i = e + 1;
						continue;
					}
				}
				// a motion: three digits or more (1-9), or two right before a plus or a button ("46+[A]"); not one in a
				// word ("3rd", "x3"), nor one with a 0 ("360", a count)
				if (moves && c >= '1' && c <= '9' && (i == 0 || !isalnum((unsigned char)in[i - 1])))
				{
					size_t e = i;
					while (e < in.size() && isdigit((unsigned char)in[e])) e++;
					const std::string run = in.substr(i, e - i);
					const bool input = e < in.size() && (in[e] == '+' || in[e] == '[');
					if ((e == in.size() || !isalpha((unsigned char)in[e])) && run.find('0') == std::string::npos &&
						(run.size() >= 3 || (run.size() == 2 && input)))
					{
						flush();
						for (char d : run) out.push_back({ 'd', std::string(1, d) });
						inputs++;
						i = e;
						continue;
					}
					text += run;
					i = e;
					continue;
				}
				// right after an input, a plus and a short name in capitals: a button without its brackets ("214+P")
				if (c == '+' && text.empty() && !out.empty() && out.back().kind != 't')
				{
					size_t e = i + 1;
					while (e < in.size() && isupper((unsigned char)in[e])) e++;
					if (e > i + 1 && e - i - 1 <= 3 && (e == in.size() || strchr(" ,+)/.", in[e])))
					{
						out.push_back({ 't', "+" });
						out.push_back({ 'b', in.substr(i + 1, e - i - 1) });
						i = e;
						continue;
					}
				}
				text += c;
				i++;
			}
			flush();
			if (!inputs) out.clear();
			return out;
		}

		// ---- pinned answers ----------------------------------------------------------------------------------------
		std::string pinDir(const std::string& data, const std::string& system, const std::string& rom)
		{
			auto safe = [](std::string v)
			{
				for (char& c : v) if (c == '/' || c == '\\' || (unsigned char)c < 32) c = '_';
				while (!v.empty() && (v[0] == '.' || v[0] == ' ')) v.erase(0, 1);
				return v.empty() ? std::string("game") : v;
			};
			std::string f = rom.substr(rom.find_last_of('/') + 1);
			const size_t dot = f.find_last_of('.');
			if (dot != std::string::npos && dot > 0) f.erase(dot);
			return data + "/ask/" + safe(system) + "/" + safe(f);
		}

		std::vector<Pin> loadPins(const std::string& dir)
		{
			std::vector<Pin> out;
			DIR* d = opendir(dir.c_str());
			if (!d) return out;
			while (dirent* e = readdir(d))
			{
				std::string n = e->d_name;
				if (n.size() < 5 || n[0] == '.' || n.compare(n.size() - 4, 4, ".txt") != 0) continue;
				std::ifstream f(dir + "/" + n, std::ios::binary);
				std::stringstream ss; ss << f.rdbuf();
				std::string t = ss.str(), title;
				const size_t nl = t.find('\n');
				title = t.substr(0, nl);
				t = nl == std::string::npos ? "" : t.substr(nl + 1);
				while (!t.empty() && t[0] == '\n') t.erase(0, 1);
				struct stat st;
				Pin p{ n, trim(title), t, stat((dir + "/" + n).c_str(), &st) == 0 ? (long long)st.st_mtime : 0 };
				if (!p.text.empty()) out.push_back(p);
			}
			closedir(d);
			std::sort(out.begin(), out.end(), [](const Pin& a, const Pin& b) { return a.id > b.id; });
			return out;
		}

		bool savePin(const std::string& dir, const std::string& title, const std::string& text, std::string* id)
		{
			// (the folders one by one: <data>/ask, its system, the game)
			for (size_t at = dir.find('/', 1); ; at = dir.find('/', at + 1))
			{
				mkdir(dir.substr(0, at).c_str(), 0755);
				if (at == std::string::npos) break;
			}
			char stamp[32];
			const time_t t = time(nullptr);
			struct tm lt;
			localtime_r(&t, &lt);
			strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &lt);
			// (a counter after the time: two in the same second sort in the order they were pinned)
			std::string name;
			struct stat st;
			for (int n = 1; n < 100; n++)
			{
				char c[8]; snprintf(c, sizeof c, "-%02d", n);
				name = std::string(stamp) + c + ".txt";
				if (stat((dir + "/" + name).c_str(), &st) != 0) break;
			}
			std::string one = title;
			for (char& c : one) if (c == '\n' || c == '\r') c = ' ';
			const std::string path = dir + "/" + name, tmp = path + ".tmp";
			{
				std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
				f << trim(one) << "\n\n" << text << "\n";
				if (!f) return false;
			}
			if (rename(tmp.c_str(), path.c_str()) != 0) return false;
			if (id) *id = name;
			return true;
		}

		bool removePin(const std::string& dir, const std::string& id)
		{
			if (id.empty() || id.find('/') != std::string::npos) return false;
			return unlink((dir + "/" + id).c_str()) == 0;
		}
	}
}
