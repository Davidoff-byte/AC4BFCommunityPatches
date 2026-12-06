// Minimal DirectXTK replacements for the debug renderer, see DebugDraw.h

#include "DebugDraw.h"
#include <cstring>

// Compiled from Shaders\DebugDrawVS.hlsl and Shaders\DebugDrawPS.hlsl at build time
#include "DebugDrawVS.h"
#include "DebugDrawPS.h"

namespace DebugDraw
{
	const Matrix Matrix::Identity = Matrix();

	const D3D11_INPUT_ELEMENT_DESC VertexPositionColor::InputElements[2] =
	{
		{ "SV_Position", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};

	namespace
	{
		Microsoft::WRL::ComPtr<ID3D11BlendState> CreateBlendState(ID3D11Device* device, D3D11_BLEND srcBlend, D3D11_BLEND destBlend)
		{
			D3D11_BLEND_DESC desc = {};
			desc.RenderTarget[0].BlendEnable = (srcBlend != D3D11_BLEND_ONE) || (destBlend != D3D11_BLEND_ZERO);
			desc.RenderTarget[0].SrcBlend = srcBlend;
			desc.RenderTarget[0].SrcBlendAlpha = srcBlend;
			desc.RenderTarget[0].DestBlend = destBlend;
			desc.RenderTarget[0].DestBlendAlpha = destBlend;
			desc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			desc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			desc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

			Microsoft::WRL::ComPtr<ID3D11BlendState> state;
			device->CreateBlendState(&desc, state.GetAddressOf());

			return state;
		}

		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> CreateDepthStencilState(ID3D11Device* device, bool enable, bool writeEnable)
		{
			D3D11_DEPTH_STENCIL_DESC desc = {};
			desc.DepthEnable = enable ? TRUE : FALSE;
			desc.DepthWriteMask = writeEnable ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
			desc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			desc.StencilEnable = FALSE;
			desc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
			desc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
			desc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
			desc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
			desc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
			desc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
			desc.BackFace = desc.FrontFace;

			Microsoft::WRL::ComPtr<ID3D11DepthStencilState> state;
			device->CreateDepthStencilState(&desc, state.GetAddressOf());

			return state;
		}

		Microsoft::WRL::ComPtr<ID3D11RasterizerState> CreateRasterizerState(ID3D11Device* device, D3D11_CULL_MODE cullMode, D3D11_FILL_MODE fillMode)
		{
			D3D11_RASTERIZER_DESC desc = {};
			desc.CullMode = cullMode;
			desc.FillMode = fillMode;
			desc.DepthClipEnable = TRUE;
			desc.MultisampleEnable = TRUE;

			Microsoft::WRL::ComPtr<ID3D11RasterizerState> state;
			device->CreateRasterizerState(&desc, state.GetAddressOf());

			return state;
		}

		struct EffectConstants
		{
			DirectX::XMFLOAT4X4 WorldViewProj;
		};
	}

	CommonStates::CommonStates(ID3D11Device* device)
	{
		m_Opaque = CreateBlendState(device, D3D11_BLEND_ONE, D3D11_BLEND_ZERO);
		m_AlphaBlend = CreateBlendState(device, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA);
		m_DepthNone = CreateDepthStencilState(device, false, false);
		m_DepthDefault = CreateDepthStencilState(device, true, true);
		m_CullNone = CreateRasterizerState(device, D3D11_CULL_NONE, D3D11_FILL_SOLID);
		m_CullClockwise = CreateRasterizerState(device, D3D11_CULL_FRONT, D3D11_FILL_SOLID);
		m_CullCounterClockwise = CreateRasterizerState(device, D3D11_CULL_BACK, D3D11_FILL_SOLID);
		m_Wireframe = CreateRasterizerState(device, D3D11_CULL_BACK, D3D11_FILL_WIREFRAME);
	}

	bool CommonStates::IsValid() const
	{
		return m_Opaque && m_AlphaBlend && m_DepthNone && m_DepthDefault && m_CullNone && m_CullClockwise && m_CullCounterClockwise && m_Wireframe;
	}

	BasicEffect::BasicEffect(ID3D11Device* device)
	{
		device->CreateVertexShader(g_DebugDrawVS, sizeof(g_DebugDrawVS), nullptr, m_VertexShader.GetAddressOf());
		device->CreatePixelShader(g_DebugDrawPS, sizeof(g_DebugDrawPS), nullptr, m_PixelShader.GetAddressOf());

		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = sizeof(EffectConstants);
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		device->CreateBuffer(&desc, nullptr, m_ConstantBuffer.GetAddressOf());
	}

	void BasicEffect::Apply(ID3D11DeviceContext* context)
	{
		DirectX::XMMATRIX world = DirectX::XMLoadFloat4x4(&m_World);
		DirectX::XMMATRIX view = DirectX::XMLoadFloat4x4(&m_View);
		DirectX::XMMATRIX projection = DirectX::XMLoadFloat4x4(&m_Projection);

		D3D11_MAPPED_SUBRESOURCE mapped;

		if (SUCCEEDED(context->Map(m_ConstantBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		{
			EffectConstants* constants = static_cast<EffectConstants*>(mapped.pData);
			DirectX::XMStoreFloat4x4(&constants->WorldViewProj, DirectX::XMMatrixMultiply(DirectX::XMMatrixMultiply(world, view), projection));
			context->Unmap(m_ConstantBuffer.Get(), 0);
		}

		context->VSSetShader(m_VertexShader.Get(), nullptr, 0);
		context->PSSetShader(m_PixelShader.Get(), nullptr, 0);
		context->GSSetShader(nullptr, nullptr, 0);
		context->VSSetConstantBuffers(0, 1, m_ConstantBuffer.GetAddressOf());
	}

	void BasicEffect::GetVertexShaderBytecode(void const** shaderByteCode, size_t* byteCodeLength) const
	{
		*shaderByteCode = g_DebugDrawVS;
		*byteCodeLength = sizeof(g_DebugDrawVS);
	}

	PrimitiveBatch::PrimitiveBatch(ID3D11DeviceContext* context) : m_Context(context)
	{
		context->GetDevice(m_Device.GetAddressOf());
	}

	bool PrimitiveBatch::EnsureVertexCapacity(size_t count)
	{
		if (count <= m_VertexCapacity && m_VertexBuffer)
		{
			return true;
		}

		size_t capacity = m_VertexCapacity ? m_VertexCapacity : 4096;

		while (capacity < count)
		{
			capacity *= 2;
		}

		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = (UINT)(capacity * sizeof(VertexPositionColor));
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		m_VertexBuffer.Reset();

		if (FAILED(m_Device->CreateBuffer(&desc, nullptr, m_VertexBuffer.GetAddressOf())))
		{
			m_VertexCapacity = 0;
			return false;
		}

		m_VertexCapacity = capacity;

		return true;
	}

	bool PrimitiveBatch::EnsureIndexCapacity(size_t count)
	{
		if (count <= m_IndexCapacity && m_IndexBuffer)
		{
			return true;
		}

		size_t capacity = m_IndexCapacity ? m_IndexCapacity : 8192;

		while (capacity < count)
		{
			capacity *= 2;
		}

		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = (UINT)(capacity * sizeof(uint16_t));
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

		m_IndexBuffer.Reset();

		if (FAILED(m_Device->CreateBuffer(&desc, nullptr, m_IndexBuffer.GetAddressOf())))
		{
			m_IndexCapacity = 0;
			return false;
		}

		m_IndexCapacity = capacity;

		return true;
	}

	void PrimitiveBatch::Begin()
	{
		m_Lines.clear();
	}

	void PrimitiveBatch::End()
	{
		FlushLines();
	}

	void PrimitiveBatch::DrawLine(const VertexPositionColor& v1, const VertexPositionColor& v2)
	{
		m_Lines.push_back(v1);
		m_Lines.push_back(v2);
	}

	void PrimitiveBatch::FlushLines()
	{
		if (m_Lines.empty() || !EnsureVertexCapacity(m_Lines.size()))
		{
			m_Lines.clear();
			return;
		}

		D3D11_MAPPED_SUBRESOURCE mapped;

		if (SUCCEEDED(m_Context->Map(m_VertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		{
			memcpy(mapped.pData, m_Lines.data(), m_Lines.size() * sizeof(VertexPositionColor));
			m_Context->Unmap(m_VertexBuffer.Get(), 0);

			UINT stride = sizeof(VertexPositionColor);
			UINT offset = 0;
			m_Context->IASetVertexBuffers(0, 1, m_VertexBuffer.GetAddressOf(), &stride, &offset);
			m_Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
			m_Context->Draw((UINT)m_Lines.size(), 0);
		}

		m_Lines.clear();
	}

	void PrimitiveBatch::DrawIndexed(D3D_PRIMITIVE_TOPOLOGY topology, const uint16_t* indices, size_t indexCount, const VertexPositionColor* vertices, size_t vertexCount)
	{
		if (!indices || !vertices || indexCount == 0 || vertexCount == 0)
		{
			return;
		}

		// Lines drawn so far keep their order with the indexed geometry
		FlushLines();

		if (!EnsureVertexCapacity(vertexCount) || !EnsureIndexCapacity(indexCount))
		{
			return;
		}

		D3D11_MAPPED_SUBRESOURCE mapped;

		if (FAILED(m_Context->Map(m_VertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		{
			return;
		}

		memcpy(mapped.pData, vertices, vertexCount * sizeof(VertexPositionColor));
		m_Context->Unmap(m_VertexBuffer.Get(), 0);

		if (FAILED(m_Context->Map(m_IndexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
		{
			return;
		}

		memcpy(mapped.pData, indices, indexCount * sizeof(uint16_t));
		m_Context->Unmap(m_IndexBuffer.Get(), 0);

		UINT stride = sizeof(VertexPositionColor);
		UINT offset = 0;
		m_Context->IASetVertexBuffers(0, 1, m_VertexBuffer.GetAddressOf(), &stride, &offset);
		m_Context->IASetIndexBuffer(m_IndexBuffer.Get(), DXGI_FORMAT_R16_UINT, 0);
		m_Context->IASetPrimitiveTopology(topology);
		m_Context->DrawIndexed((UINT)indexCount, 0, 0);
	}
}
