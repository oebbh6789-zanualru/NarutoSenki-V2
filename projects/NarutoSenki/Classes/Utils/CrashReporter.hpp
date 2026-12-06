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
		const char *name = sig == SIGSEGV   ? "SIGSEGV (memori tidak valid, biasanya objek kosong atau frame hilang)"
						   : sig == SIGABRT ? "SIGABRT (assert atau abort)"
						   : sig == SIGFPE  ? "SIGFPE (pembagian dengan nol)"
						   : sig == SIGBUS  ? "SIGBUS (akses memori salah)"
											: "SIGILL (instruksi tidak valid)";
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

// Panggil paling awal di AppDelegate::applicationDidFinishLaunching
inline void install()
{
	std::set_terminate(onTerminate);

	std::string dir = cocos2d::CCFileUtils::sharedFileUtils()->getWritablePath();
	snprintf(g_crashPath, sizeof(g_crashPath), "%scrash.log", dir.c_str());
	snprintf(g_runPath, sizeof(g_runPath), "%srunning.tmp", dir.c_str());

	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = onSignal;
	sa.sa_flags = SA_SIGINFO;
	sigemptyset(&sa.sa_mask);
	const int sigs[] = {SIGSEGV, SIGABRT, SIGFPE, SIGBUS, SIGILL};
	for (int s : sigs)
		sigaction(s, &sa, nullptr);
}

// Tampilkan laporan sesi sebelumnya (kalau ada), lalu hapus catatannya
inline void showPendingReport()
{
	std::string crash = readFile(g_crashPath);
	std::string run = readFile(g_runPath);
	std::string msg;

	if (!crash.empty())
	{
		// Pisahkan bagian ringkas dan jejak fungsi, sisipkan log sistem di antaranya
		std::string head = crash, trace;
		size_t k = crash.find("Jejak fungsi:");
		if (k != std::string::npos)
		{
			head = crash.substr(0, k);
			trace = demangleTrace(crash.substr(k));
		}
		msg = "Game crash pada sesi sebelumnya.\n" + head;
		std::string why = readSystemLogReason();
		if (!why.empty())
			msg += "Log sistem:\n" + why;
		msg += trace;
	}
	else if (!run.empty())
	{
		msg = "Game berhenti tidak normal (kemungkinan kehabisan RAM).\nTerakhir: " + run;
	}

	if (g_crashPath[0])
		unlink(g_crashPath);
	if (g_runPath[0])
		unlink(g_runPath);

	if (msg.size() > 2500)
	{
		msg.resize(2500);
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
inline void markForeground() {}
inline void markBackground() {}

#endif
} // namespace CrashReporter
