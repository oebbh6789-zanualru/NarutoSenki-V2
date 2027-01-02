#pragma once

// CrashReporter: mencatat "kegiatan terakhir" game dan menampilkannya sebagai
// pop up saat game dibuka lagi setelah crash / dimatikan sistem (mis. kehabisan RAM).
// Isi laporan: jenis crash, thread yang crash, kegiatan terakhir, penyebab dari log
// sistem (pesan abort, assert, dll), dan jejak fungsi.
// Hanya aktif di Android; platform lain memakai fungsi kosong.
//
// Letak file: projects/NarutoSenki/Classes/Utils/CrashReporter.hpp

#include <string>
#include <vector>
#include <set>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include "platform/CCCommon.h"
#include "platform/CCFileUtils.h"

#if defined(__ANDROID__)
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#include <unwind.h>
#include <dlfcn.h>
#include <cxxabi.h>
#include <sys/prctl.h>
#endif

namespace CrashReporter
{
// Masalah yang benar-benar terdeteksi, ikut ditulis ke laporan crash
inline char g_found[900] = {0};

inline void addFound(const std::string &text)
{
	size_t len = strlen(g_found);
	if (!strstr(g_found, text.c_str()) && len + 2 < sizeof(g_found))
		snprintf(g_found + len, sizeof(g_found) - len, "%s\n", text.c_str());
}

inline void clearFound() { g_found[0] = 0; }

#if defined(__ANDROID__)

inline char g_crashPath[512] = {0};
inline char g_runPath[512] = {0};
inline char g_last[320] = {0};
inline char g_trace[2800] = {0};
inline bool g_active = false;
inline bool g_reportWritten = false; // true jika laporan lengkap sudah ditulis (mis. oleh onTerminate)

inline int residentMB()
{
	FILE *f = fopen("/proc/self/statm", "r");
	if (!f)
		return -1;
	long long size = 0, res = 0;
	int n = fscanf(f, "%lld %lld", &size, &res);
	fclose(f);
	if (n != 2)
		return -1;
	return (int)((res * (long long)sysconf(_SC_PAGESIZE)) / (1024 * 1024));
}

inline void wr(int fd, const char *s)
{
	ssize_t r = write(fd, s, strlen(s));
	(void)r;
}

inline std::string readFile(const char *path)
{
	std::string out;
	if (!path[0])
		return out;
	FILE *f = fopen(path, "r");
	if (!f)
		return out;
	char buf[256];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		out.append(buf, n);
	fclose(f);
	return out;
}

// Catat kegiatan terakhir (dipanggil sebelum memuat plist, suara, pindah layar, dll)
inline void breadcrumb(const char *text)
{
	if (!text)
		return;
	snprintf(g_last, sizeof(g_last), "%s (RAM game: %d MB)", text, residentMB());
	if (!g_active || !g_runPath[0])
		return;
	// Simpan ke file supaya terbaca walau proses dimatikan sistem (mis. kehabisan RAM)
	int fd = open(g_runPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0)
	{
		wr(fd, g_last);
		close(fd);
	}
}

// ---- jejak fungsi (stack trace) ----

struct BtState
{
	int count;
	int max;
	int len;
};

inline _Unwind_Reason_Code unwindCallback(struct _Unwind_Context *ctx, void *arg)
{
	BtState *st = (BtState *)arg;
	uintptr_t pc = _Unwind_GetIP(ctx);
	if (pc == 0 || st->count >= st->max)
		return _URC_END_OF_STACK;

	const char *lib = "?";
	const char *sym = "";
	uintptr_t off = pc;
	Dl_info info;
	if (dladdr((void *)pc, &info))
	{
		if (info.dli_fname)
		{
			const char *sl = strrchr(info.dli_fname, '/');
			lib = sl ? sl + 1 : info.dli_fname;
		}
		if (info.dli_fbase)
			off = pc - (uintptr_t)info.dli_fbase;
		if (info.dli_sname)
			sym = info.dli_sname;
	}

	// Lewati frame milik CrashReporter sendiri supaya jejak langsung menunjuk kode game
	if (strstr(sym, "CrashReporter"))
		return _URC_NO_REASON;

	int room = (int)sizeof(g_trace) - st->len;
	int n = snprintf(g_trace + st->len, room, "#%d %s+0x%lx %s\n", st->count, lib, (unsigned long)off, sym);
	if (n < 0 || n >= room)
		return _URC_END_OF_STACK;
	st->len += n;
	st->count++;
	return _URC_NO_REASON;
}

inline void captureTrace()
{
	g_trace[0] = 0;
	BtState st = {0, 22, 0};
	_Unwind_Backtrace(unwindCallback, &st);
}

// Tulis laporan ke crash.log. penyebab boleh nullptr.
inline void writeReport(const char *jenis, const char *penyebab)
{
	char tname[32] = {0};
	prctl(PR_GET_NAME, (unsigned long)tname, 0, 0, 0);
	captureTrace();

	int fd = open(g_crashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	wr(fd, "Jenis: ");
	wr(fd, jenis);
	wr(fd, "\n");
	if (penyebab)
	{
		wr(fd, "Penyebab: ");
		wr(fd, penyebab);
		wr(fd, "\n");
	}
	if (g_found[0])
	{
		wr(fd, "Ditemukan:\n");
		wr(fd, g_found);
	}
	wr(fd, "Thread: ");
	wr(fd, tname);
	wr(fd, "\nTerakhir: ");
	wr(fd, g_last);
	wr(fd, "\nJejak fungsi:\n");
	wr(fd, g_trace);
	close(fd);
}

inline void onSignal(int sig, siginfo_t *, void *)
{
	if (!g_reportWritten)
	{
		const char *name = sig == SIGSEGV   ? "SIGSEGV"
						   : sig == SIGABRT ? "SIGABRT"
						   : sig == SIGFPE  ? "SIGFPE"
						   : sig == SIGBUS  ? "SIGBUS"
											: "SIGILL";
		writeReport(name, nullptr);
	}
	unlink(g_runPath);
	// Teruskan ke penanganan bawaan Android
	signal(sig, SIG_DFL);
	raise(sig);
}

// Dipanggil saat ada C++ exception yang tidak tertangkap (penyebab umum SIGABRT)
inline void onTerminate()
{
	static char what[400];
	bool isException = false;
	try
	{
		std::exception_ptr p = std::current_exception();
		if (p)
			std::rethrow_exception(p);
	}
	catch (const std::exception &e)
	{
		snprintf(what, sizeof(what), "%s", e.what());
		isException = true;
	}
	catch (...)
	{
		snprintf(what, sizeof(what), "%s", "exception non-standar");
		isException = true;
	}

	if (isException)
	{
		writeReport("C++ exception tidak tertangkap", what);
		g_reportWritten = true;
	}
	abort();
}

// Ambil baris penting dari log sistem (pesan abort, assert, error engine) sesi sebelumnya
inline std::string readSystemLogReason()
{
	std::string out;
	FILE *p = popen("logcat -d -t 1000 -v brief 2>/dev/null", "r");
	if (!p)
		return out;

	static const char *keys[] = {"Abort message", "Fatal signal", "DETECTED ERROR", "FORTIFY",
								 "scudo", "uncaught exception", "Assertion", "Check failed",
								 "terminating", "Assert failed", "std::bad_alloc", "out_of_range"};
	std::vector<std::string> hits;
	char line[512];
	while (fgets(line, sizeof(line), p))
	{
		bool hit = false;
		for (const char *k : keys)
		{
			if (strstr(line, k))
			{
				hit = true;
				break;
			}
		}
		if (!hit && strstr(line, "cocos2d") &&
			(strstr(line, "ERROR") || strstr(line, "WARNING") || strstr(line, "Couldn't") ||
			 strstr(line, "not found") || strstr(line, "Can not") || strstr(line, "failed")))
		{
			hit = true;
		}
		if (hit)
		{
			std::string l(line);
			while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
				l.pop_back();
			if (l.size() > 200)
				l.resize(200);
			hits.push_back(l);
			if (hits.size() > 40)
				hits.erase(hits.begin());
		}
	}
	pclose(p);

	size_t start = hits.size() > 8 ? hits.size() - 8 : 0;
	for (size_t i = start; i < hits.size(); ++i)
		out += " - " + hits[i] + "\n";
	return out;
}

// Ubah nama fungsi C++ yang terkode (_ZN...) menjadi terbaca
inline std::string demangleTrace(const std::string &in)
{
	std::string out;
	size_t pos = 0;
	while (pos < in.size())
	{
		size_t e = in.find('\n', pos);
		if (e == std::string::npos)
			e = in.size();
		std::string line = in.substr(pos, e - pos);
		size_t sp = line.rfind(' ');
		if (!line.empty() && line[0] == '#' && sp != std::string::npos && line.compare(sp + 1, 2, "_Z") == 0)
		{
			int st = 0;
			char *d = abi::__cxa_demangle(line.c_str() + sp + 1, nullptr, nullptr, &st);
			if (st == 0 && d)
				line = line.substr(0, sp + 1) + d;
			free(d);
		}
		out += line + "\n";
		pos = e + 1;
	}
	return out;
}

// Kosong = tidak ada masalah. Selain itu: fakta dan nama file.
inline std::string checkPlist(const std::string &plist)
{
	using namespace cocos2d;
	CCFileUtils *fu = CCFileUtils::sharedFileUtils();
	std::string full = fu->fullPathForFilename(plist.c_str());
	if (!fu->isFileExist(full))
		return "Plist tidak ditemukan: " + plist;

	unsigned long size = 0;
	unsigned char *data = fu->getFileData(full.c_str(), "rb", &size);
	if (!data || size == 0)
	{
		delete[] data;
		return "Plist kosong: " + plist;
	}
	std::string xml((const char *)data, size);
	delete[] data;

	if (xml.compare(0, 6, "bplist") == 0)
		return "Plist format biner: " + plist;
	if (xml.find("<key>frames</key>") == std::string::npos || xml.find("</plist>") == std::string::npos)
		return "Plist rusak atau tanpa frame: " + plist;

	std::string tex;
	size_t k = xml.find("<key>textureFileName</key>");
	if (k != std::string::npos)
	{
		size_t a = xml.find("<string>", k);
		size_t b = (a == std::string::npos) ? a : xml.find("</string>", a);
		if (a != std::string::npos && b != std::string::npos)
			tex = xml.substr(a + 8, b - a - 8);
	}
	size_t sl = plist.rfind('/');
	std::string dir = sl == std::string::npos ? "" : plist.substr(0, sl + 1);
	if (tex.empty())
	{
		std::string file = plist.substr(dir.size());
		tex = file.substr(0, file.rfind('.')) + ".png";
	}
	std::string texPath = dir + tex;
	std::string texFull = fu->fullPathForFilename(texPath.c_str());
	if (!fu->isFileExist(texFull))
		return "Tekstur tidak ditemukan: " + texPath + " (diminta " + plist + ")";

	if (tex.size() > 5 && tex.compare(tex.size() - 5, 5, ".astc") == 0)
	{
		unsigned long tsize = 0;
		unsigned char *t = fu->getFileData(texFull.c_str(), "rb", &tsize);
		bool valid = t && tsize >= 16 && t[0] == 0x13 && t[1] == 0xAB && t[2] == 0xA1 && t[3] == 0x5C;
		delete[] t;
		if (!valid)
			return "Header ASTC tidak valid: " + texPath;
	}
	return "";
}

// Panggil paling awal di AppDelegate::applicationDidFinishLaunching
inline void install()
{
	std::set_terminate(onTerminate);

	std::string dir = cocos2d::CCFileUtils::sharedFileUtils()->getWritablePath();
	snprintf(g_crashPath, sizeof(g_crashPath), "%scrash.log", dir.c_str());
	snprintf(g_runPath, sizeof(g_runPath), "%srunning.tmp", dir.c_str());

	// Stack cadangan supaya stack overflow tetap bisa dicatat
	static char altStack[64 * 1024];
	stack_t ss;
	ss.ss_sp = altStack;
	ss.ss_size = sizeof(altStack);
	ss.ss_flags = 0;
	sigaltstack(&ss, nullptr);

	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = onSignal;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	const int sigs[] = {SIGSEGV, SIGABRT, SIGFPE, SIGBUS, SIGILL};
	for (int s : sigs)
		sigaction(s, &sa, nullptr);
}

// Isi baris "kunci: nilai" dari laporan, "tidak ditemukan" kalau tidak ada
inline std::string field(const std::string &text, const char *key)
{
	std::string k = std::string(key) + ": ";
	size_t a = text.find(k);
	if (a == std::string::npos)
		return "tidak ditemukan";
	a += k.size();
	size_t b = text.find('\n', a);
	std::string v = text.substr(a, b == std::string::npos ? b : b - a);
	return v.empty() ? "tidak ditemukan" : v;
}

// Maksimal 6 baris jejak teratas milik kode game
inline std::string gameFrames(const std::string &crash)
{
	std::string out;
	int count = 0;
	size_t pos = crash.find("Jejak fungsi:\n");
	while (pos != std::string::npos && pos < crash.size() && count < 6)
	{
		size_t e = crash.find('\n', pos);
		if (e == std::string::npos)
			e = crash.size();
		std::string line = crash.substr(pos, e - pos);
		if (line.find("libcocos2dcpp.so") != std::string::npos)
		{
			std::string d = demangleTrace(line);
			if (d.size() > 160)
				d = d.substr(0, 160) + "\n";
			out += d;
			++count;
		}
		pos = e + 1;
	}
	return out.empty() ? "tidak ditemukan\n" : out;
}

// Tampilkan laporan sesi sebelumnya (kalau ada), lalu hapus catatannya
inline void showPendingReport()
{
	std::string crash = readFile(g_crashPath);
	std::string run = readFile(g_runPath);
	std::string msg;

	if (!crash.empty())
	{
		std::string head = crash.substr(0, crash.find("Jejak fungsi:"));

		msg = "Jenis: " + field(head, "Jenis") + "\n";
		if (head.find("Penyebab: ") != std::string::npos)
			msg += "Pesan error: " + field(head, "Penyebab") + "\n";
		msg += "Thread: " + field(head, "Thread") + "\n";
		msg += "Terakhir: " + field(head, "Terakhir") + "\n";

		// Masalah yang terdeteksi sebelum crash
		size_t f = head.find("Ditemukan:\n");
		size_t t = head.find("Thread: ");
		if (f != std::string::npos && t != std::string::npos && t > f)
			msg += head.substr(f, t - f);

		// Periksa ulang plist yang sedang dimuat saat crash
		size_t p = head.find("memuat plist ");
		if (p != std::string::npos)
		{
			p += 13;
			size_t e = head.find(" (RAM", p);
			if (e != std::string::npos)
			{
				std::string bad = checkPlist(head.substr(p, e - p));
				if (!bad.empty() && head.find(bad) == std::string::npos)
					msg += bad + "\n";
			}
		}

		msg += "Lokasi di kode game:\n" + gameFrames(crash);

		std::string why = readSystemLogReason();
		msg += "Log sistem:\n" + (why.empty() ? std::string("tidak ditemukan\n") : why);
	}
	else if (!run.empty())
	{
		msg = "Jenis: game berhenti tanpa sinyal crash\nTerakhir: " + run + "\n";
	}

	if (g_crashPath[0])
		unlink(g_crashPath);
	if (g_runPath[0])
		unlink(g_runPath);

	if (msg.size() > 3200)
	{
		msg.resize(3200);
		msg += "\n...";
	}
	if (!msg.empty())
		cocos2d::CCMessageBox(msg.c_str(), "Laporan error");
}

// Game kembali aktif: mulai mencatat
inline void markForeground()
{
	g_active = true;
	breadcrumb("game aktif");
}

// Game ke background atau keluar normal: hapus penanda supaya tidak dianggap crash
inline void markBackground()
{
	g_active = false;
	if (g_runPath[0])
		unlink(g_runPath);
}

#else

inline void breadcrumb(const char *) {}
inline void install() {}
inline void showPendingReport() {}
inline std::string checkPlist(const std::string &) { return ""; }
inline void markForeground() {}
inline void markBackground() {}

#endif

// Catatan kegiatan terakhir (dipakai CharacterBase.cpp)
inline void note(const std::string &text)
{
	breadcrumb(text.c_str());
}

// Peringatan tanpa menutup game: tampil sebagai pop up dan game tetap berjalan.
// Tiap pesan hanya tampil sekali, dan maksimal 3 pop up per sesi supaya tidak menumpuk.
inline void warn(const std::string &msg)
{
	static std::set<std::string> shown;
	static int count = 0;
	addFound(msg);
	if (count >= 3)
		return;
	if (!shown.insert(msg).second)
		return;
	++count;
	cocos2d::CCMessageBox(msg.c_str(), "Peringatan");
}

} // namespace CrashReporter
