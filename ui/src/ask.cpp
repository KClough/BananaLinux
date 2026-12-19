// banana-ask: Ask (hint.h) for the emulators that draw a menu of their own over both screens (BananaDS's in-game menu),
// where banana-ui has no panel: the same banana/hints.conf, the same requests and answers, one question per run. The
// conversation is kept in a folder between runs, so a question can follow on from the last.
//
//   banana-ask check
//       "ok <provider> <model> screenshot=on|off" and exit 0 when hints.conf can be used; "off <why>" and exit 1
//   banana-ask ask [--dir <folder>] [--new] [--png <file>] [--game <name>] [--system <name>] [--rom <file>] <question>
//       the answer on stdout (and "Sites: a, b" last when a web search was cited), exit 0; why there is none on stdout,
//       exit 2 (1: hints.conf can't be used). --new starts a new conversation; so does a question past the most one
//       takes. --png: the game's screen, sent when hints.conf's screenshot is on
//
// BANANA_HINTS names another hints.conf (the tests); the folder is /run/banana/ask when --dir isn't given.
#include "hint.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace banana;

static std::string readFile(const std::string& p)
{
	std::ifstream f(p, std::ios::binary);
	if (!f) return "";
	std::ostringstream o;
	o << f.rdbuf();
	return o.str();
}

static bool writeFile(const std::string& p, const std::string& s)
{
	const std::string tmp = p + ".tmp";
	{
		std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
		if (!f) return false;
		f << s;
		if (!f) return false;
	}
	return rename(tmp.c_str(), p.c_str()) == 0;
}

// the conversation's messages: <n>.role, <n>.a (Anthropic's form), <n>.o (OpenAI's), n from 0
static std::vector<hint::Msg> loadConversation(const std::string& dir)
{
	std::vector<hint::Msg> m;
	for (int i = 0;; i++)
	{
		const std::string b = dir + "/" + std::to_string(i);
		std::string role = readFile(b + ".role");
		if (role.empty()) break;
		m.push_back({ role, readFile(b + ".a"), readFile(b + ".o") });
	}
	return m;
}

static void clearConversation(const std::string& dir)
{
	if (DIR* d = opendir(dir.c_str()))
	{
		while (dirent* e = readdir(d))
			if (e->d_name[0] >= '0' && e->d_name[0] <= '9') unlink((dir + "/" + e->d_name).c_str());
		closedir(d);
	}
}

static bool saveMsg(const std::string& dir, size_t i, const hint::Msg& m)
{
	const std::string b = dir + "/" + std::to_string(i);
	// (the role last: a message whose role is there is whole)
	return writeFile(b + ".a", m.anthropic) && writeFile(b + ".o", m.openai) && writeFile(b + ".role", m.role);
}

static int usage()
{
	fprintf(stderr, "usage: banana-ask check\n"
		"       banana-ask ask [--dir <folder>] [--new] [--png <file>] [--game <name>] [--system <name>] [--rom <file>] <question>\n");
	return 64;
}

int main(int argc, char** argv)
{
	const char* hp = getenv("BANANA_HINTS");
	const hint::Config c = hint::readConfig(hp && *hp ? hp : "/data/banana/hints.conf");
	if (argc < 2) return usage();
	const std::string cmd = argv[1];
	if (cmd == "check")
	{
		if (!c.usable()) { printf("off %s\n", c.why.c_str()); return 1; }
		printf("ok %s %s screenshot=%s\n", c.provider.c_str(), c.model.c_str(), c.shot ? "on" : "off");
		return 0;
	}
	if (cmd != "ask") return usage();
	std::string dir = "/run/banana/ask", png, game, system, rom, question;
	bool fresh = false;
	for (int i = 2; i < argc; i++)
	{
		const std::string a = argv[i];
		auto val = [&](std::string& out) { if (i + 1 < argc) out = argv[++i]; };
		if (a == "--dir") val(dir);
		else if (a == "--new") fresh = true;
		else if (a == "--png") val(png);
		else if (a == "--game") val(game);
		else if (a == "--system") val(system);
		else if (a == "--rom") val(rom);
		else if (question.empty()) question = a;
		else question += " " + a;
	}
	if (question.empty()) return usage();
	if (!c.usable()) { printf("Ask isn't set up: %s (banana/hints.conf).\n", c.why.c_str()); return 1; }
	mkdir(dir.c_str(), 0700);
	std::vector<hint::Msg> msgs = fresh ? std::vector<hint::Msg>() : loadConversation(dir);
	// (a conversation is MAX_TURNS questions at most: each one sends it all again)
	if (fresh || msgs.size() >= 2 * (size_t)hint::Conversation::MAX_TURNS) { clearConversation(dir); msgs.clear(); }
	const std::string pic = c.shot && !png.empty() ? readFile(png) : "";
	// (Anthropic takes 5 MB a picture; base64 adds a third)
	const bool picOk = !pic.empty() && pic.size() <= 3500 * 1024;
	fprintf(stderr, "ask: \"%.30s\" to %s (%s)\n", question.c_str(), c.model.c_str(),
		picOk ? (std::to_string(pic.size() / 1024) + " KB screenshot").c_str() : "no screenshot");
	msgs.push_back(hint::questionMsg(question, picOk ? pic : "", msgs.empty(), game, system, rom));
	hint::Answer a = hint::askNow(c, msgs);
	if (!a.ok)
	{
		fprintf(stderr, "ask: no answer: %s\n", a.error.c_str());
		printf("%s\n", a.error.c_str());
		return 2;
	}
	// (the question and its answer join the conversation only once answered: a failed one is asked again as it was)
	const size_t n = msgs.size() - 1;
	if (!saveMsg(dir, n, msgs.back()) || !saveMsg(dir, n + 1, a.reply))
		fprintf(stderr, "ask: the conversation couldn't be kept in %s\n", dir.c_str());
	fprintf(stderr, "ask: answered (%zu characters, %zu sources, stop %s)\n", a.text.size(), a.sources.size(), a.stop.c_str());
	printf("%s\n", a.text.c_str());
	if (!a.sources.empty())
	{
		std::string s;
		for (auto& x : a.sources) s += (s.empty() ? "" : ", ") + x;
		printf("Sites: %s\n", s.c_str());
	}
	return 0;
}
