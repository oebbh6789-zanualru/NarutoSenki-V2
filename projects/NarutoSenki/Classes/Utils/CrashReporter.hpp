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

// Periksa plist dan tekstur pasangannya langsung dari resource APK (dipanggil saat laporan dibuat)
inline std::string describePlist(const std::string &plist)
{
	using namespace cocos2d;
	CCFileUtils *fu = CCFileUtils::sharedFileUtils();

	if (!fu->isFileExist(plist))
		return " - File plist TIDAK ADA di APK: " + plist + "\n";

	unsigned long size = 0;
	unsigned char *data = fu->getFileData(plist.c_str(), "rb", &size);
	if (!data || size == 0)
	{
		delete[] data;
		return " - Plist tidak bisa dibaca (kosong atau rusak).\n";
	}
	std::string xml((const char *)data, size);
	delete[] data;

	std::string out;
	if (xml.compare(0, 6, "bplist") == 0)
		return " - Plist berformat biner; engine ini mengharapkan plist XML (hasil TexturePacker).\n";

	std::string tex;
	size_t k = xml.find("<key>textureFileName</key>");
	if (k != std::string::npos)
	{
		size_t a = xml.find("<string>", k);
		size_t b = (a == std::string::npos) ? a : xml.find("</string>", a);
		if (a != std::string::npos && b != std::string::npos)
			tex = xml.substr(a + 8, b - a - 8);
	}

	int frames = 0;
	for (size_t pos = 0; (pos = xml.find("<key>frame</key>", pos)) != std::string::npos; pos += 16)
		++frames;
	if (frames > 0)
		out += " - Plist berisi " + std::to_string(frames) + " frame.\n";
	else
		out += " - Plist tidak berisi frame yang terbaca (format bukan plist TexturePacker atau rusak).\n";

	if (tex.empty())
		return out + " - Nama tekstur tidak ditemukan di metadata plist.\n";

	size_t sl = plist.rfind('/');
	std::string texPath = (sl == std::string::npos ? "" : plist.substr(0, sl + 1)) + tex;
	out += " - Tekstur yang diminta plist: " + tex;
	if (!fu->isFileExist(texPath))
		return out + " -> TIDAK ADA di folder plist (cek nama dan ekstensinya).\n";
	out += " -> ada.\n";

	if (tex.size() > 5 && tex.compare(tex.size() - 5, 5, ".astc") == 0)
	{
		unsigned long tsize = 0;
		unsigned char *t = fu->getFileData(texPath.c_str(), "rb", &tsize);
		if (!t || tsize < 16)
		{
			delete[] t;
			return out + " - File ASTC kosong atau terlalu kecil.\n";
		}
		if (t[0] == 0x13 && t[1] == 0xAB && t[2] == 0xA1 && t[3] == 0x5C)
		{
			int w = t[7] | (t[8] << 8) | (t[9] << 16);
			int h = t[10] | (t[11] << 8) | (t[12] << 16);
			out += " - ASTC valid: blok " + std::to_string((int)t[4]) + "x" + std::to_string((int)t[5]) +
				   ", ukuran " + std::to_string(w) + "x" + std::to_string(h) + ".\n";
		}
		else if (t[0] == 0xAB && t[1] == 'K' && t[2] == 'T' && t[3] == 'X')
		{
			out += " - File ini berformat KTX, bukan ASTC mentah. Engine tidak bisa membacanya; "
				   "ekspor ulang sebagai .astc (bukan .ktx).\n";
		}
		else
		{
			out += " - Header file .astc TIDAK valid (bukan ASTC mentah). Konversi ulang filenya.\n";
		}
		delete[] t;
	}
	return out;
}

// Penjelasan dalam bahasa biasa, berdasarkan jenis crash dan resource yang sedang diproses
inline std::string explain(const std::string &jenis, const std::string &last)
{
	std::string out = "Penjelasan:\n";

	if (jenis.find("SIGSEGV") != std::string::npos)
		out += " - Game mengakses data yang tidak ada. Biasanya frame, tekstur, atau objek yang dicari ternyata kosong.\n";
	else if (jenis.find("SIGABRT") != std::string::npos)
		out += " - Game dihentikan oleh pemeriksaan internal. Penyebab umum: data rusak, memori rusak, atau error yang tidak ditangani.\n";
	else if (jenis.find("exception") != std::string::npos)
		out += " - Ada error program yang tidak ditangani (lihat baris Penyebab).\n";

	auto after = [&](const char *prefix) -> std::string {
		size_t a = last.find(prefix);
		if (a == std::string::npos)
			return "";
		a += strlen(prefix);
		size_t b = last.find(" (RAM", a);
		return last.substr(a, b == std::string::npos ? std::string::npos : b - a);
	};

	std::string plist = after("memuat plist ");
	std::string audio = after("menyiapkan audio ");
	std::string finder = after("mencari plist tambahan ");
	std::string unload = after("melepas plist ");

	if (!plist.empty())
	{
		out += " - Terjadi saat memuat plist: " + plist + "\n";
		out += "   Penyebab umum: tekstur yang disebut plist tidak ada atau gagal dimuat "
			   "(mis. ASTC tidak didukung GPU), nama frame sama di dua plist, atau plist rusak.\n";
		out += describePlist(plist);
	}
	else if (!audio.empty())
	{
		out += " - Terjadi saat menyiapkan suara karakter: " + audio + "\n";
		out += "   Penyebab umum: file suara (.ogg) di folder Audio rusak atau tidak ada, atau gagal disalin.\n";
	}
	else if (!finder.empty())
	{
		out += " - Terjadi saat mencari plist tambahan di folder karakter: " + finder + "\n";
		out += "   Periksa isi folder karakter itu: ada file .plist dengan nama aneh atau rusak.\n";
	}
	else if (!unload.empty())
	{
		out += " - Terjadi saat melepas plist: " + unload + "\n";
		out += "   Biasanya plist atau tekstur itu sudah dilepas lebih dulu oleh bagian lain.\n";
	}
	else if (last.find("membuat scene match") != std::string::npos)
	{
		out += " - Terjadi saat membuat pertandingan. Biasanya animasi atau frame karakter yang diminta "
			   "tidak ada di plist yang termuat (cek nama frame di semua plist karakter).\n";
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

// Tampilkan laporan sesi sebelumnya (kalau ada), lalu hapus catatannya
inline void showPendingReport()
{
	std::string crash = readFile(g_crashPath);
	std::string run = readFile(g_runPath);
	std::string msg;

	if (!crash.empty())
	{
		// Bagian ringkas saja (tanpa jejak fungsi dari library)
		std::string head = crash;
		size_t k = crash.find("Jejak fungsi:");
		if (k != std::string::npos)
			head = crash.substr(0, k);

		std::string jenis, last;
		size_t a = head.find("Jenis: ");
		if (a != std::string::npos)
			jenis = head.substr(a, head.find('\n', a) - a);
		a = head.find("Terakhir: ");
		if (a != std::string::npos)
			last = head.substr(a + 10, head.find('\n', a) - a - 10);

		msg = "Game crash pada sesi sebelumnya.\n" + head;
		std::string why = readSystemLogReason();
		if (!why.empty())
			msg += "Log sistem:\n" + why;
		msg += explain(jenis, last);
	}
	else if (!run.empty())
	{
		msg = "Game berhenti tidak normal (kemungkinan kehabisan RAM).\nTerakhir: " + run + "\n" +
			  explain("", run);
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
	if (count >= 3)
		return;
	if (!shown.insert(msg).second)
		return;
	++count;
	std::string full = msg + "\n\n(Game tetap berjalan.)";
	cocos2d::CCMessageBox(full.c_str(), "Peringatan");
}

} // namespace CrashReporter
