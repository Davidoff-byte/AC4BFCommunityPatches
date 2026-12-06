// Screenshot key: saves the back buffer as a PNG to Screenshots\AC4BFSP_<date>.png in the game folder. Ported from
// AC4Tweaker's Renderer::Screenshot, which used DirectXTK's SaveWICTextureToFile (PNG, 24 bpp without alpha, sRGB).
//
// The back buffer is copied to a staging texture (resolved first if it is multisampled), read back and written with
// WIC, which converts the DXGI format to 24 bpp BGR.

#include "Renderer.h"
#include <AC4/Time.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cstdio>

#pragma comment(lib, "windowscodecs.lib")

namespace
{
	using Microsoft::WRL::ComPtr;

	// WIC pixel format of the back buffer formats the game can use, GUID_NULL if unsupported
	WICPixelFormatGUID GetWICFormat(DXGI_FORMAT format)
	{
		switch (format)
		{
			case DXGI_FORMAT_R8G8B8A8_UNORM:
			case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
				return GUID_WICPixelFormat32bppRGBA;

			case DXGI_FORMAT_B8G8R8A8_UNORM:
			case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
				return GUID_WICPixelFormat32bppBGRA;

			case DXGI_FORMAT_B8G8R8X8_UNORM:
			case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
				return GUID_WICPixelFormat32bppBGR;

			case DXGI_FORMAT_R10G10B10A2_UNORM:
				return GUID_WICPixelFormat32bppRGBA1010102;

			case DXGI_FORMAT_R16G16B16A16_FLOAT:
				return GUID_WICPixelFormat64bppRGBAHalf;

			default:
				return GUID_NULL;
		}
	}

	bool CaptureTexture(ID3D11DeviceContext* context, ID3D11Texture2D* source, ComPtr<ID3D11Texture2D>& staging, D3D11_TEXTURE2D_DESC& desc)
	{
		ComPtr<ID3D11Device> device;
		context->GetDevice(&device);

		source->GetDesc(&desc);

		ComPtr<ID3D11Texture2D> copySource = source;

		if (desc.SampleDesc.Count > 1)
		{
			D3D11_TEXTURE2D_DESC resolvedDesc = desc;
			resolvedDesc.SampleDesc.Count = 1;
			resolvedDesc.SampleDesc.Quality = 0;
			resolvedDesc.BindFlags = 0;
			resolvedDesc.MiscFlags = 0;

			ComPtr<ID3D11Texture2D> resolved;

			if (FAILED(device->CreateTexture2D(&resolvedDesc, nullptr, &resolved)))
			{
				return false;
			}

			context->ResolveSubresource(resolved.Get(), 0, source, 0, desc.Format);
			copySource = resolved;
		}

		D3D11_TEXTURE2D_DESC stagingDesc = desc;
		stagingDesc.SampleDesc.Count = 1;
		stagingDesc.SampleDesc.Quality = 0;
		stagingDesc.MipLevels = 1;
		stagingDesc.ArraySize = 1;
		stagingDesc.Usage = D3D11_USAGE_STAGING;
		stagingDesc.BindFlags = 0;
		stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		stagingDesc.MiscFlags = 0;

		if (FAILED(device->CreateTexture2D(&stagingDesc, nullptr, &staging)))
		{
			return false;
		}

		context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, copySource.Get(), 0, nullptr);

		return true;
	}

	HRESULT SavePNG(ID3D11DeviceContext* context, ID3D11Texture2D* source, const wchar_t* fileName)
	{
		ComPtr<ID3D11Texture2D> staging;
		D3D11_TEXTURE2D_DESC desc = {};

		if (!CaptureTexture(context, source, staging, desc))
		{
			return E_FAIL;
		}

		WICPixelFormatGUID sourceFormat = GetWICFormat(desc.Format);

		if (sourceFormat == GUID_NULL)
		{
			cp::LogWarning("Screenshot: unsupported back buffer format %d", (int)desc.Format);

			return E_NOTIMPL;
		}

		ComPtr<IWICImagingFactory> factory;
		HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));

		if (FAILED(hr))
		{
			return hr;
		}

		D3D11_MAPPED_SUBRESOURCE mapped;
		hr = context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);

		if (FAILED(hr))
		{
			return hr;
		}

		ComPtr<IWICBitmap> bitmap;
		hr = factory->CreateBitmapFromMemory(desc.Width, desc.Height, sourceFormat, mapped.RowPitch, mapped.RowPitch * desc.Height, static_cast<BYTE*>(mapped.pData), &bitmap);
		context->Unmap(staging.Get(), 0);

		if (FAILED(hr))
		{
			return hr;
		}

		ComPtr<IWICFormatConverter> converter;
		hr = factory->CreateFormatConverter(&converter);

		if (SUCCEEDED(hr))
		{
			hr = converter->Initialize(bitmap.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut);
		}

		ComPtr<IWICStream> stream;

		if (SUCCEEDED(hr))
		{
			hr = factory->CreateStream(&stream);
		}

		if (SUCCEEDED(hr))
		{
			hr = stream->InitializeFromFilename(fileName, GENERIC_WRITE);
		}

		ComPtr<IWICBitmapEncoder> encoder;

		if (SUCCEEDED(hr))
		{
			hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
		}

		if (SUCCEEDED(hr))
		{
			hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
		}

		ComPtr<IWICBitmapFrameEncode> frame;

		if (SUCCEEDED(hr))
		{
			hr = encoder->CreateNewFrame(&frame, nullptr);
		}

		if (SUCCEEDED(hr))
		{
			hr = frame->Initialize(nullptr);
		}

		if (SUCCEEDED(hr))
		{
			hr = frame->SetSize(desc.Width, desc.Height);
		}

		if (SUCCEEDED(hr))
		{
			// Same as DirectXTK with forceSRGB, the PNG is tagged as sRGB
			ComPtr<IWICMetadataQueryWriter> metadata;

			if (SUCCEEDED(frame->GetMetadataQueryWriter(&metadata)))
			{
				PROPVARIANT value;
				PropVariantInit(&value);
				value.vt = VT_UI1;
				value.bVal = 0;
				metadata->SetMetadataByName(L"/sRGB/RenderingIntent", &value);
			}

			WICPixelFormatGUID targetFormat = GUID_WICPixelFormat24bppBGR;
			hr = frame->SetPixelFormat(&targetFormat);
		}

		if (SUCCEEDED(hr))
		{
			hr = frame->WriteSource(converter.Get(), nullptr);
		}

		if (SUCCEEDED(hr))
		{
			hr = frame->Commit();
		}

		if (SUCCEEDED(hr))
		{
			hr = encoder->Commit();
		}

		return hr;
	}
}

namespace Renderer
{
	void Screenshot(IDXGISwapChain* pSwapChain)
	{
		ComPtr<ID3D11Texture2D> backBuffer;

		HRESULT hr = pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<LPVOID*>(backBuffer.GetAddressOf()));

		if (FAILED(hr))
		{
			return;
		}

		ComPtr<ID3D11Device> device;
		backBuffer->GetDevice(&device);

		ComPtr<ID3D11DeviceContext> context;
		device->GetImmediateContext(&context);

		if (CreateDirectoryW(L"Screenshots", NULL) || GetLastError() == ERROR_ALREADY_EXISTS)
		{
			wchar_t buffer[256];
			swprintf_s(buffer, 256, L"Screenshots\\AC4BFSP_%s.png", Time::GetDate());

			// WIC needs COM on this thread, the render thread may not have it initialized
			HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

			hr = SavePNG(context.Get(), backBuffer.Get(), buffer);

			if (SUCCEEDED(coInit))
			{
				CoUninitialize();
			}

			if (SUCCEEDED(hr))
			{
				cp::Log("Screenshot saved to %ls", buffer);
			}
			else
			{
				cp::LogWarning("Couldn't save screenshot %ls (%08X)", buffer, (unsigned)hr);
			}
		}
	}
}
