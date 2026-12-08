// g++.exe shim: forwards argv to the VS 2022 bundled clang++ (MSVC target).
// Invoked as "g++", clang runs in GCC-compatible C++ driver mode, matching the
// g++-style flags the host tests pass. The real clang++ keeps its own path so
// its relative resource lookup (../lib/clang/...) stays intact.
#include <windows.h>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "kernel32.lib")

int main(int argc, char* argv[]) {
	const char *exe =
		"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Tools\\Llvm\\bin\\clang++.exe";

	// CreateProcessA consumes the first token of lpCommandLine as argv[0], so
	// the real clang++ path must lead the line; argv[0] also selects clang's
	// C++ driver mode. Force x64 after it: the VS clang defaults to i686.
	std::string cmdline = std::string("\"") + exe + "\" --target=x86_64-pc-windows-msvc";
	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		// Local-only substitution, documented in docs/archive/audit/BASELINE.md: the
		// VS-bundled clang ships no x64 ASan runtime, so sanitizer flags are
		// dropped here. CI (ubuntu g++ -fsanitize) stays the sanitizer
		// authority; locally the golden-digest logic tests still run.
		if (a.rfind("-fsanitize", 0) == 0)
			continue;
		// The installed MSVC STL (14.44) headers use C++14 features
		// unconditionally, so they do not parse under -std=c++11. Bump to
		// C++14 for the local logic run; CI (ubuntu g++, c++11) stays
		// authoritative for language-level conformance.
		if (a == "-std=c++11" || a == "-std=gnu++11")
			a = "-std=c++14";
		if (strpbrk(argv[i], " \t\"")) {
			std::string esc;
			bool backslash = false;
			for (char c : a) {
				if (c == '\\' || c == '"') {
					if (backslash && c == '"')
						esc += '\\';
					esc += c;
					backslash = (c == '\\');
				} else {
					esc += c;
					backslash = false;
				}
			}
			a = "\"" + esc + "\"";
		}
		cmdline += " ";
		cmdline += a;
	}
	// clang/MSVC-only warning noise that g++ on CI never emits; keeping these
	// local runs green preserves -Werror for real regressions. APPENDED AFTER
	// argv: clang applies the last flag for a given warning group, so a leading
	// -Wno-unused-function was overridden by the suite's -Werror (hd_rumble and
	// pad_ticks compiled slices with helpers the suite never calls).
	cmdline += " -Wno-unused-function -D_CRT_SECURE_NO_WARNINGS";

	STARTUPINFOA si = {};
	PROCESS_INFORMATION pi = {};
	si.cb = sizeof(si);
	std::vector<char> buf(cmdline.begin(), cmdline.end());
	buf.push_back('\0');
	if (!CreateProcessA(exe, buf.data(), nullptr, nullptr, TRUE, 0,
			    nullptr, nullptr, &si, &pi))
		return 127;
	WaitForSingleObject(pi.hProcess, INFINITE);
	DWORD code = 0;
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	return (int)code;
}
