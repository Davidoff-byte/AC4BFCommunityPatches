// Alpha tested materials cut their holes with a texture's alpha, which the worker needs to trace them. The game's
// textures are immutable BC textures, so one copy of each stays valid. The small mips go through the geometry ring like
// the buffers (BC formats can't be shared with the worker's D3D12 device, and thousands of shared handles are costly):
// the first draw using a view queues it, OnPresent copies the mips into a staging texture on the immediate context and
// sends them once the GPU finished the copy, never waiting for it.
//
// Streaming replaces textures with new resources and addresses get reused, so a view's id only lives as long as the
// view: a small COM object in the view's private data is released when the view is destroyed, which releases the id.

#include "AlphaTextures.h"

#include "Bridge.h"
#include "PointerMap.h"

#include <CommunityPatches/Module.h>
#include <Windows.h>
#include <d3d11.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <vector>

namespace
{
	// By texels, not by the longest side: limiting that shrank a net's 512 x 4096 texture to 64 x 512, thin strands
	// turned into blocks. 512 x 4096 and 1024 x 2048 stay whole, about 1.4 MB as BC1 with their mips.
	constexpr uint64_t MaxTexels = 1ull << 21;
	// Mips below this aren't sent: 4 is one BC block
	constexpr uint32_t MinDimension = 4;
	constexpr uint32_t MaxCopiesPerFrame = 8;

	// {6f2b8a14-3c57-4d0e-9a61-2e7d5b90c3f1}
	const GUID SentinelGuid = { 0x6f2b8a14, 0x3c57, 0x4d0e, { 0x9a, 0x61, 0x2e, 0x7d, 0x5b, 0x90, 0xc3, 0xf1 } };

	PointerMap<uint32_t, 14> Ids;
	// Keeps two threads from creating an id for the same view
	std::mutex IdMutex;

	struct Copy
	{
		// Holds a reference: the view can't be destroyed before its data was sent, and the release record comes after it
		ID3D11ShaderResourceView* View;
		uint32_t Id;
		ID3D11Texture2D* Staging;
		uint32_t Width;
		uint32_t Height;
		uint32_t Mips;
		uint32_t Format;
	};

	std::mutex QueueMutex;
	std::deque<Copy> Waiting;
	// Only touched by the presenting thread
	std::vector<Copy> Copying;

	class Sentinel : public IUnknown
	{
	public:
		Sentinel(const void* view, uint32_t id) : m_View(view), m_Id(id) {}

		HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
		{
			if (iid == __uuidof(IUnknown))
			{
				*object = static_cast<IUnknown*>(this);
				AddRef();

				return S_OK;
			}

			*object = nullptr;

			return E_NOINTERFACE;
		}

		ULONG STDMETHODCALLTYPE AddRef() override
		{
			return (ULONG)InterlockedIncrement(&m_References);
		}

		ULONG STDMETHODCALLTYPE Release() override
		{
			ULONG references = (ULONG)InterlockedDecrement(&m_References);

			if (references == 0)
			{
				uint32_t id = 0;
				Ids.Remove(m_View, id);

				if (m_Id)
				{
					Bridge::ReleaseTexture(m_Id);
				}

				delete this;
			}

			return references;
		}

	private:
		volatile LONG m_References = 1;
		const void* m_View;
		uint32_t m_Id;
	};

	// False if the view isn't a plain 2D texture in a format the worker reads
	bool Describe(ID3D11ShaderResourceView* view, Copy& copy)
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
		view->GetDesc(&viewDesc);

		if (viewDesc.ViewDimension != D3D11_SRV_DIMENSION_TEXTURE2D || !rt::TextureRowBytes(viewDesc.Format, 4))
		{
			return false;
		}

		ID3D11Resource* resource = nullptr;
		view->GetResource(&resource);
		D3D11_TEXTURE2D_DESC desc = {};
		static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
		resource->Release();

		copy.Format = viewDesc.Format;

		return desc.SampleDesc.Count == 1 && desc.ArraySize == 1 && desc.Width >= MinDimension && desc.Height >= MinDimension;
	}

	// The staging texture of the mips from the first one that fits MaxTexels, and the copy into it
	bool StartCopy(ID3D11DeviceContext* context, Copy& copy)
	{
		ID3D11Resource* resource = nullptr;
		copy.View->GetResource(&resource);
		D3D11_TEXTURE2D_DESC desc = {};
		static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);

		uint32_t first = 0;

		// A BC texture's top mip has to be a multiple of 4, otherwise a larger mip than the limit is the best there is
		while (first + 1 < desc.MipLevels && (uint64_t)(desc.Width >> first) * (desc.Height >> first) > MaxTexels &&
			std::min(desc.Width >> (first + 1), desc.Height >> (first + 1)) >= MinDimension && !((desc.Width >> (first + 1)) & 3) && !((desc.Height >> (first + 1)) & 3))
		{
			first++;
		}

		copy.Width = desc.Width >> first;
		copy.Height = desc.Height >> first;
		copy.Mips = 0;

		while (first + copy.Mips < desc.MipLevels && (copy.Width >> copy.Mips) >= MinDimension && (copy.Height >> copy.Mips) >= MinDimension)
		{
			copy.Mips++;
		}

		ID3D11Device* device = nullptr;
		resource->GetDevice(&device);
		D3D11_TEXTURE2D_DESC stagingDesc = desc;
		stagingDesc.Width = copy.Width;
		stagingDesc.Height = copy.Height;
		stagingDesc.MipLevels = copy.Mips;
		stagingDesc.Usage = D3D11_USAGE_STAGING;
		stagingDesc.BindFlags = 0;
		stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		stagingDesc.MiscFlags = 0;
		HRESULT result = copy.Mips ? device->CreateTexture2D(&stagingDesc, nullptr, &copy.Staging) : E_FAIL;
		device->Release();

		if (SUCCEEDED(result))
		{
			for (uint32_t mip = 0; mip < copy.Mips; mip++)
			{
				context->CopySubresourceRegion(copy.Staging, mip, 0, 0, 0, resource, first + mip, nullptr);
			}
		}

		resource->Release();

		return SUCCEEDED(result);
	}

	enum class SendResult
	{
		Done,
		// The GPU hasn't finished, or the ring's backlog is full
		Retry,
		Failed,
	};

	SendResult TrySend(ID3D11DeviceContext* context, const Copy& copy)
	{
		// Mip 0 is copied first, but all of them have to be finished: the last one
		D3D11_MAPPED_SUBRESOURCE probe;
		HRESULT probed = context->Map(copy.Staging, copy.Mips - 1, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &probe);

		if (probed == DXGI_ERROR_WAS_STILL_DRAWING)
		{
			return SendResult::Retry;
		}

		if (FAILED(probed))
		{
			return SendResult::Failed;
		}

		context->Unmap(copy.Staging, copy.Mips - 1);
		std::vector<uint8_t> payload(sizeof(rt::TextureHeader));
		rt::TextureHeader header = { copy.Width, copy.Height, copy.Mips, copy.Format };
		memcpy(payload.data(), &header, sizeof(header));

		for (uint32_t mip = 0; mip < copy.Mips; mip++)
		{
			D3D11_MAPPED_SUBRESOURCE mapped;

			if (FAILED(context->Map(copy.Staging, mip, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped)))
			{
				return SendResult::Retry;
			}

			uint32_t rowBytes = rt::TextureRowBytes(copy.Format, copy.Width >> mip);
			uint32_t rows = rt::TextureRows(copy.Format, copy.Height >> mip);
			size_t offset = payload.size();
			payload.resize(offset + (size_t)rowBytes * rows);

			for (uint32_t row = 0; row < rows; row++)
			{
				memcpy(payload.data() + offset + (size_t)row * rowBytes, static_cast<const uint8_t*>(mapped.pData) + (size_t)row * mapped.RowPitch, rowBytes);
			}

			context->Unmap(copy.Staging, mip);
		}

		return Bridge::AddTexture(copy.Id, payload.data(), (uint32_t)payload.size()) ? SendResult::Done : SendResult::Retry;
	}
}

namespace AlphaTextures
{
	uint32_t GetId(ID3D11ShaderResourceView* view)
	{
		uint32_t id = 0;

		if (Ids.Find(view, id))
		{
			return id;
		}

		std::lock_guard lock(IdMutex);

		if (Ids.Find(view, id))
		{
			return id;
		}

		Copy copy = {};
		copy.View = view;

		if (Describe(view, copy))
		{
			id = Bridge::ReserveId();
		}

		Sentinel* sentinel = new Sentinel(view, id);
		Ids.Insert(view, id);

		// Without the sentinel an unnoticed destruction would leave the id with whatever view gets the address next
		if (FAILED(view->SetPrivateDataInterface(SentinelGuid, sentinel)))
		{
			cp::LogWarning("Ray tracing: can't track an alpha texture's lifetime");
			sentinel->Release();

			return 0;
		}

		sentinel->Release();

		if (id)
		{
			copy.Id = id;
			view->AddRef();
			std::lock_guard queueLock(QueueMutex);
			Waiting.push_back(copy);
		}

		return id;
	}

	void OnPresent()
	{
		{
			std::lock_guard lock(QueueMutex);

			if (Waiting.empty() && Copying.empty())
			{
				return;
			}
		}

		std::vector<Copy> fresh;

		{
			std::lock_guard lock(QueueMutex);

			while (!Waiting.empty() && fresh.size() < MaxCopiesPerFrame)
			{
				fresh.push_back(Waiting.front());
				Waiting.pop_front();
			}
		}

		ID3D11Device* device = nullptr;
		ID3D11ShaderResourceView* anyView = !fresh.empty() ? fresh.front().View : !Copying.empty() ? Copying.front().View : nullptr;

		if (!anyView)
		{
			return;
		}

		anyView->GetDevice(&device);
		ID3D11DeviceContext* context = nullptr;
		device->GetImmediateContext(&context);
		device->Release();

		auto drop = [](Copy& copy)
		{
			if (copy.Staging)
			{
				copy.Staging->Release();
			}

			// Can destroy the view, which releases the id after the data
			copy.View->Release();
		};

		for (Copy& copy : fresh)
		{
			if (StartCopy(context, copy))
			{
				Copying.push_back(copy);
			}
			else
			{
				cp::LogWarning("Ray tracing: copying an alpha texture failed (format %u)", copy.Format);
				drop(copy);
			}
		}

		std::erase_if(Copying, [&](Copy& copy)
		{
			SendResult result = TrySend(context, copy);

			if (result == SendResult::Retry)
			{
				return false;
			}

			drop(copy);

			return true;
		});

		context->Release();
	}
}
