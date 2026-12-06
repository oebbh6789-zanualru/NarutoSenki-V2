#pragma once

// CrashReporter: mencatat "kegiatan terakhir" game dan menampilkannya sebagai
// pop up saat game dibuka lagi setelah crash / dimatikan sistem (mis. kehabisan RAM).
// Hanya aktif di Android; platform lain memakai fungsi kosong.
//
// Letak file: projects/NarutoSenki/Classes/Utils/CrashReporter.hpp

#include <string>
#include <cstring>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include "platform/CCCommon.h"
#include "platform/CCFileUtils.h"

#if defined(__ANDROID__)
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace CrashReporter
{
#if defined(__ANDROID__)

inline char g_crashPath[512] = {0};
inline char g_runPath[512] = {0};
inline char g_last[320] = {0};
inline bool g_active = false;
inline bool g_reasonWritten = false; // true jika penyebab sudah ditulis oleh onTerminate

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

inline void onSignal(int sig, siginfo_t *, void *)
{
	if (g_reasonWritten)
	{
		// onTerminate sudah menulis penyebab lengkap; jangan ditimpa
		signal(sig, SIG_DFL);
		raise(sig);
		return;
	}
	int fd = open(g_crashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0)
	{
		const char *name = sig == SIGSEGV   ? "SIGSEGV (memori tidak valid, biasanya objek kosong atau frame hilang)"
						   : sig == SIGABRT ? "SIGABRT (assert atau abort)"
						   : sig == SIGFPE  ? "SIGFPE (pembagian dengan nol)"
						   : sig == SIGBUS  ? "SIGBUS (akses memori salah)"
											: "SIGILL (instruksi tidak valid)";
		wr(fd, "Jenis: ");
		wr(fd, name);
		wr(fd, "\nTerakhir: ");
		wr(fd, g_last);
		wr(fd, "\n");
		close(fd);
	}
	unlink(g_runPath);
	// Teruskan ke penanganan bawaan Android
	signal(sig, SIG_DFL);
	raise(sig);
}

// Dipanggil saat ada C++ exception yang tidak tertangkap (penyebab paling umum SIGABRT)
inline void onTerminate()
{
	static char what[400];
	snprintf(what, sizeof(what), "%s", "abort tanpa exception (lihat logcat)");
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
		int fd = open(g_crashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0)
		{
			wr(fd, "Jenis: C++ exception tidak tertangkap\nPenyebab: ");
			wr(fd, what);
			wr(fd, "\nTerakhir: ");
			wr(fd, g_last);
			wr(fd, "\n");
			close(fd);
			g_reasonWritten = true;
		}
	}
	abort();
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
		msg = "Game crash pada sesi sebelumnya.\n" + crash;
	else if (!run.empty())
		msg = "Game berhenti tidak normal (kemungkinan kehabisan RAM).\nTerakhir: " + run;

	if (g_crashPath[0])
		unlink(g_crashPath);
	if (g_runPath[0])
		unlink(g_runPath);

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
