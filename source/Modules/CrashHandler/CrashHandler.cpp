// Crash handler. Ported from AC4Tweaker's CrashHandler.cpp.

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <dbghelp.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include <AC4/Scimitar/LoadingThread.h>
#include <AC4/SharedData.h>

#pragma comment(lib, "dbghelp.lib")

CP_MODULE("CrashHandler", "1.0.0", CP_CATEGORY_FIXES, "Writes a crash report with a stack trace when the game crashes")

namespace
{
	SharedData::LastLoadedFile* LastLoaded = nullptr;

	constexpr uintptr_t CrtFilterInstallAddr = 0xF2B9FE;
	constexpr uintptr_t GsFailureFilterClearAddr = 0xF26C49;
	constexpr uintptr_t ReportFaultFilterClearAddr = 0xF24071;

	using GetThreadDescriptionFunc = HRESULT(WINAPI*)(HANDLE thread, PWSTR* description);

	struct Settings
	{
		bool Enabled = true;
	} Settings;

	std::wstring ReportPath;

	char CrashMessage[8192] = {};
	int CrashBufferPos = 0;

	void CrashLog(const char* format, ...)
	{
		va_list args;
		va_start(args, format);

		int remaining = (int)sizeof(CrashMessage) - CrashBufferPos;

		if (remaining > 1)
		{
			int written = vsnprintf(CrashMessage + CrashBufferPos, remaining, format, args);

			if (written > 0)
			{
				CrashBufferPos += written < remaining ? written : remaining - 1;
			}
		}

		va_end(args);
	}

	void PrintStackTrace(CONTEXT* context)
	{
		HANDLE process = GetCurrentProcess();
		HANDLE thread = GetCurrentThread();

		SymInitialize(process, nullptr, TRUE);
		SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);

		STACKFRAME64 frame = {};
		frame.AddrPC.Offset = context->Eip;
		frame.AddrFrame.Offset = context->Ebp;
		frame.AddrStack.Offset = context->Esp;
		frame.AddrPC.Mode = AddrModeFlat;
		frame.AddrFrame.Mode = AddrModeFlat;
		frame.AddrStack.Mode = AddrModeFlat;

		alignas(SYMBOL_INFO) char symbolBuffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME];
		SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(symbolBuffer);
		symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
		symbol->MaxNameLen = MAX_SYM_NAME;

		IMAGEHLP_LINE64 line = {};
		line.SizeOfStruct = sizeof(IMAGEHLP_LINE64);

		CrashLog("\n--- Stack Trace ---\n");

		for (int i = 0; i < 32; i++)
		{
			if (!StackWalk64(IMAGE_FILE_MACHINE_I386, process, thread, &frame, context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
			{
				break;
			}

			if (frame.AddrPC.Offset == 0)
			{
				break;
			}

			DWORD64 symbolDisplacement = 0;

			if (SymFromAddr(process, frame.AddrPC.Offset, &symbolDisplacement, symbol))
			{
				DWORD lineDisplacement = 0;

				if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisplacement, &line))
				{
					CrashLog("  [%d] %s (%s:%lu)\n", i, symbol->Name, line.FileName, line.LineNumber);
				}
				else
				{
					CrashLog("  [%d] %s + 0x%llx\n", i, symbol->Name, symbolDisplacement);
				}
			}
			else
			{
				// No symbols for the game or its DLLs, log module + RVA so the address can be found in IDA
				HMODULE module = nullptr;
				char moduleName[MAX_PATH] = "?";

				if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(DWORD_PTR)frame.AddrPC.Offset, &module) && module)
				{
					char modulePath[MAX_PATH] = {};

					GetModuleFileNameA(module, modulePath, MAX_PATH);

					const char* fileName = strrchr(modulePath, '\\');

					strcpy_s(moduleName, fileName ? fileName + 1 : modulePath);
				}

				CrashLog("  [%d] 0x%llx %s+0x%llx\n", i, frame.AddrPC.Offset, moduleName, module ? frame.AddrPC.Offset - (DWORD64)(DWORD_PTR)module : 0);
			}
		}

		SymCleanup(process);
	}

	void PrintThreadInfo()
	{
		DWORD threadId = GetCurrentThreadId();
		CrashLog("Thread ID       : %lu\n", threadId);

		LoadingThread* loading = LoadingThread::GetInstance();

		if (loading && threadId == (DWORD)loading->threadID)
		{
			CrashLog("Thread          : LoadingThread\n");

			// Recorded by the DebugTools module, stays zero without it
			if (LastLoaded && LastLoaded->ID)
			{
				CrashLog("Last loaded file: 0x%016llX %s\n", LastLoaded->ID, LastLoaded->Name);
			}

			return;
		}

		GetThreadDescriptionFunc getThreadDescription = reinterpret_cast<GetThreadDescriptionFunc>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
		PWSTR name = nullptr;

		if (getThreadDescription && SUCCEEDED(getThreadDescription(GetCurrentThread(), &name)) && name && name[0])
		{
			CrashLog("Thread          : %ls\n", name);
		}
		else
		{
			CrashLog("Thread          : (unnamed)\n");
		}

		if (name)
		{
			LocalFree(name);
		}
	}

	void PrintExceptionInfo(EXCEPTION_POINTERS* exception)
	{
		DWORD code = exception->ExceptionRecord->ExceptionCode;

		const char* name = "UNKNOWN";

		switch (code)
		{
		case EXCEPTION_ACCESS_VIOLATION:
			name = "ACCESS_VIOLATION";
			break;

		case EXCEPTION_STACK_OVERFLOW:
			name = "STACK_OVERFLOW";
			break;

		case EXCEPTION_ILLEGAL_INSTRUCTION:
			name = "ILLEGAL_INSTRUCTION";
			break;

		case EXCEPTION_INT_DIVIDE_BY_ZERO:
			name = "INT_DIVIDE_BY_ZERO";
			break;

		case EXCEPTION_FLT_DIVIDE_BY_ZERO:
			name = "FLT_DIVIDE_BY_ZERO";
			break;

		case EXCEPTION_BREAKPOINT:
			name = "BREAKPOINT";
			break;
		}

		CrashLog("=== CRASH DETECTED ===\n");
		CrashLog("Exception       : 0x%08lX (%s)\n", code, name);
		CrashLog("Address         : 0x%p\n", exception->ExceptionRecord->ExceptionAddress);

		PrintThreadInfo();

		if (code == EXCEPTION_ACCESS_VIOLATION)
		{
			const char* operation = exception->ExceptionRecord->ExceptionInformation[0] == 1 ? "WRITE" : "READ";
			CrashLog("Access          : %s at 0x%p\n", operation, (void*)exception->ExceptionRecord->ExceptionInformation[1]);
		}

		PrintStackTrace(exception->ContextRecord);
	}

	void WriteReport()
	{
		HANDLE file = CreateFileW(ReportPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

		if (file != INVALID_HANDLE_VALUE)
		{
			DWORD written = 0;
			WriteFile(file, CrashMessage, (DWORD)CrashBufferPos, &written, nullptr);
			CloseHandle(file);
		}

		char* line = CrashMessage;

		while (line && *line)
		{
			char* end = strchr(line, '\n');

			if (end)
			{
				*end = '\0';
			}

			cp::LogError("%s", line);

			if (!end)
			{
				break;
			}

			*end = '\n';
			line = end + 1;
		}
	}

	LONG WINAPI CrashFilter(EXCEPTION_POINTERS* exception)
	{
		if (exception->ExceptionRecord->ExceptionCode == EXCEPTION_BREAKPOINT)
		{
			if (*reinterpret_cast<uint8_t*>(exception->ContextRecord->Eip) == 0xCC)
			{
				exception->ContextRecord->Eip++;
			}

			return EXCEPTION_CONTINUE_EXECUTION;
		}

		CrashBufferPos = 0;

		PrintExceptionInfo(exception);

		CrashLog("\nProcess paused (PID: %lu). Attach debugger now:\n", GetCurrentProcessId());
		CrashLog("  In Visual Studio: Debug -> Attach to Process -> %lu\n", GetCurrentProcessId());
		CrashLog("  In WinDbg:        windbg -p %lu\n", GetCurrentProcessId());

		WriteReport();

		if (IsDebuggerPresent())
		{
			__debugbreak();
			return EXCEPTION_CONTINUE_EXECUTION;
		}

		MessageBoxA(nullptr, CrashMessage, "Fatal Error", MB_OK | MB_ICONERROR);

		TerminateProcess(GetCurrentProcess(), exception->ExceptionRecord->ExceptionCode);

		return EXCEPTION_CONTINUE_SEARCH;
	}
}

bool ModuleLoad()
{
	Settings.Enabled = cp::Config::GetBool("CrashHandler", "Enabled", true);

	if (!Settings.Enabled)
	{
		cp::Log("Crash handler disabled");
		return true;
	}

	ReportPath = (cp::GetDirectory() / L"CrashReport.log").wstring();
	LastLoaded = SharedData::GetLastLoadedFile();

	bool installed = cp::Patch::Bytes(CrtFilterInstallAddr,
		{ 0x68, 0xBC, 0xB9, 0xF2, 0x00, 0xFF, 0x15, 0x30, 0xA1, 0xE3, 0x01 },
		{ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });

	installed &= cp::Patch::Bytes(GsFailureFilterClearAddr,
		{ 0x6A, 0x00, 0xFF, 0x15, 0x30, 0xA1, 0xE3, 0x01 },
		{ 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });

	installed &= cp::Patch::Bytes(ReportFaultFilterClearAddr,
		{ 0x6A, 0x00, 0x8B, 0xF8, 0xFF, 0x15, 0x30, 0xA1, 0xE3, 0x01 },
		{ 0x8B, 0xF8, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90 });

	if (!installed)
	{
		cp::LogWarning("The game's CRT can still replace the crash handler");
	}

	SetUnhandledExceptionFilter(CrashFilter);

	return true;
}
