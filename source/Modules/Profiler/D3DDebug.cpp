// D3D11 debug layer, ported from AC4Tweaker's D3DDebug.cpp. Improved by Claude.

#include "Profiler.h"

#include <d3d11.h>
#include <d3d11sdklayers.h>
#include <cstdlib>
#include <unordered_map>

namespace D3DDebug
{
	namespace
	{
		constexpr uintptr_t D3D11CreateDeviceImportAddr = 0x1E3A600;

		const HRESULT SdkComponentMissing = (HRESULT)0x887A002D;

		constexpr int MaxLogsPerMessageId = 20;
		constexpr int MaxMessagesPerFlush = 64;

		struct DebugState
		{
			SRWLOCK Lock = SRWLOCK_INIT;
			PFN_D3D11_CREATE_DEVICE RealCreateDevice = nullptr;
			ID3D11InfoQueue* InfoQueue = nullptr;
			std::unordered_map<int, int> MessageCounts;
			bool PresentFailureLogged = false;
		} State;

		const char* GetSeverityName(D3D11_MESSAGE_SEVERITY severity)
		{
			switch (severity)
			{
			case D3D11_MESSAGE_SEVERITY_CORRUPTION:
				return "CORRUPTION";
			case D3D11_MESSAGE_SEVERITY_ERROR:
				return "ERROR";
			case D3D11_MESSAGE_SEVERITY_WARNING:
				return "WARNING";
			case D3D11_MESSAGE_SEVERITY_INFO:
				return "INFO";
			default:
				return "MESSAGE";
			}
		}

		void SetupInfoQueue(ID3D11Device* device)
		{
			ID3D11InfoQueue* infoQueue = nullptr;

			if (FAILED(device->QueryInterface(__uuidof(ID3D11InfoQueue), reinterpret_cast<void**>(&infoQueue))))
			{
				cp::LogWarning("D3D debug: no ID3D11InfoQueue, the debug layer is not active");
				return;
			}

			D3D11_MESSAGE_SEVERITY deniedSeverities[] = { D3D11_MESSAGE_SEVERITY_INFO, D3D11_MESSAGE_SEVERITY_MESSAGE };
			D3D11_INFO_QUEUE_FILTER filter = {};
			filter.DenyList.NumSeverities = _countof(deniedSeverities);
			filter.DenyList.pSeverityList = deniedSeverities;

			infoQueue->AddStorageFilterEntries(&filter);
			infoQueue->SetMessageCountLimit(4096);
			infoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_CORRUPTION, FALSE);
			infoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_ERROR, FALSE);

			State.InfoQueue = infoQueue;

			cp::Log("D3D debug: debug layer active, messages are written to this log");
		}

		HRESULT WINAPI D3D11CreateDeviceHook(IDXGIAdapter* adapter, D3D_DRIVER_TYPE driverType, HMODULE software, UINT flags,
			const D3D_FEATURE_LEVEL* featureLevels, UINT featureLevelCount, UINT sdkVersion, ID3D11Device** device,
			D3D_FEATURE_LEVEL* featureLevel, ID3D11DeviceContext** immediateContext)
		{
			if (!Toggles.DebugLayer)
			{
				return State.RealCreateDevice(adapter, driverType, software, flags, featureLevels, featureLevelCount, sdkVersion, device, featureLevel, immediateContext);
			}

			HRESULT result = State.RealCreateDevice(adapter, driverType, software, flags | D3D11_CREATE_DEVICE_DEBUG, featureLevels, featureLevelCount, sdkVersion, device, featureLevel, immediateContext);

			if (result == SdkComponentMissing)
			{
				cp::LogWarning("D3D debug: the D3D11 debug layer is not installed (Windows optional feature \"Graphics Tools\"), creating the device without it");
				return State.RealCreateDevice(adapter, driverType, software, flags, featureLevels, featureLevelCount, sdkVersion, device, featureLevel, immediateContext);
			}

			if (SUCCEEDED(result) && device && *device)
			{
				AcquireSRWLockExclusive(&State.Lock);
				SetupInfoQueue(*device);
				ReleaseSRWLockExclusive(&State.Lock);
			}

			return result;
		}

		void WriteStoredMessages()
		{
			ID3D11InfoQueue* infoQueue = State.InfoQueue;
			UINT64 count = infoQueue->GetNumStoredMessagesAllowedByRetrievalFilter();
			int logged = 0;
			int skipped = 0;

			for (UINT64 i = 0; i < count; i++)
			{
				SIZE_T size = 0;

				if (FAILED(infoQueue->GetMessage(i, nullptr, &size)) || size == 0)
				{
					continue;
				}

				D3D11_MESSAGE* message = static_cast<D3D11_MESSAGE*>(malloc(size));

				if (!message)
				{
					break;
				}

				if (SUCCEEDED(infoQueue->GetMessage(i, message, &size)))
				{
					int& occurrences = State.MessageCounts[(int)message->ID];
					occurrences++;

					if (occurrences <= MaxLogsPerMessageId && logged < MaxMessagesPerFlush)
					{
						cp::LogWarning("D3D debug: [%s] #%d (thread %u): %.*s", GetSeverityName(message->Severity), (int)message->ID,
							GetCurrentThreadId(), (int)message->DescriptionByteLength, message->pDescription);
						logged++;
					}
					else
					{
						skipped++;
					}
				}

				free(message);
			}

			if (skipped > 0)
			{
				cp::Log("D3D debug: %d repeated messages not logged", skipped);
			}

			infoQueue->ClearStoredMessages();
		}

		void TryWriteStoredMessages()
		{
			__try
			{
				WriteStoredMessages();
			}
			__except (EXCEPTION_EXECUTE_HANDLER)
			{
			}
		}
	}

	void InstallHooks()
	{
		PFN_D3D11_CREATE_DEVICE current = *reinterpret_cast<PFN_D3D11_CREATE_DEVICE*>(D3D11CreateDeviceImportAddr);
		PFN_D3D11_CREATE_DEVICE hook = &D3D11CreateDeviceHook;

		if (!cp::Api->PatchBytes(cp::Self, D3D11CreateDeviceImportAddr, &current, &hook, sizeof(hook)))
		{
			cp::LogError("D3D debug: D3D11CreateDevice import patch refused, the debug layer is not enabled");
			return;
		}

		State.RealCreateDevice = current;
	}

	void FlushMessages()
	{
		if (!State.InfoQueue)
		{
			return;
		}

		if (!TryAcquireSRWLockExclusive(&State.Lock))
		{
			return;
		}

		TryWriteStoredMessages();

		ReleaseSRWLockExclusive(&State.Lock);
	}

	void CheckPresentResult(HRESULT result, ID3D11Device* device)
	{
		if (SUCCEEDED(result) || State.PresentFailureLogged)
		{
			return;
		}

		State.PresentFailureLogged = true;

		HRESULT reason = device ? device->GetDeviceRemovedReason() : S_OK;
		cp::LogError("D3D debug: Present failed with 0x%08X, device removed reason 0x%08X", (unsigned int)result, (unsigned int)reason);

		FlushMessages();
	}
}
