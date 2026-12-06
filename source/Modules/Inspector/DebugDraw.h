#pragma once

// Minimal stand-ins for the DirectXTK classes AC4Tweaker's debug renderer used (VertexPositionColor, SimpleMath
// vectors, CommonStates, BasicEffect with vertex colors and PrimitiveBatch), so the module doesn't need DirectXTK.
// Same names and semantics as DirectXTK, the shaders are compiled into the module (Shaders\*.hlsl).

#include <d3d11.h>
#include <DirectXMath.h>
#include <DirectXColors.h>
#include <wrl/client.h>
#include <cstdint>
#include <vector>

namespace DebugDraw
{
	struct Vector3 : public DirectX::XMFLOAT3
	{
		Vector3() : XMFLOAT3(0.0f, 0.0f, 0.0f) {}
		Vector3(float x, float y, float z) : XMFLOAT3(x, y, z) {}

		Vector3 operator+(const Vector3& other) const
		{
			return Vector3(x + other.x, y + other.y, z + other.z);
		}

		Vector3 operator*(float scale) const
		{
			return Vector3(x * scale, y * scale, z * scale);
		}
	};

	struct Vector4 : public DirectX::XMFLOAT4
	{
		Vector4() : XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f) {}
		Vector4(float x, float y, float z, float w) : XMFLOAT4(x, y, z, w) {}

		operator DirectX::XMVECTOR() const
		{
			return DirectX::XMLoadFloat4(this);
		}
	};

	// Row major like the game's transforms, row vectors (v * M)
	struct Matrix : public DirectX::XMFLOAT4X4
	{
		Matrix() : XMFLOAT4X4(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f) {}

		static const Matrix Identity;
	};

	struct VertexPositionColor
	{
		DirectX::XMFLOAT3 position;
		DirectX::XMFLOAT4 color;

		VertexPositionColor() = default;

		VertexPositionColor(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT4& color) : position(position), color(color) {}

		VertexPositionColor(const DirectX::XMFLOAT3& position, DirectX::FXMVECTOR color) : position(position)
		{
			DirectX::XMStoreFloat4(&this->color, color);
		}

		static const D3D11_INPUT_ELEMENT_DESC InputElements[2];
		static constexpr UINT InputElementCount = 2;
	};

	// Same states as DirectXTK's CommonStates
	class CommonStates
	{
	public:
		explicit CommonStates(ID3D11Device* device);

		ID3D11BlendState* Opaque() const { return m_Opaque.Get(); }
		// Premultiplied alpha
		ID3D11BlendState* AlphaBlend() const { return m_AlphaBlend.Get(); }
		ID3D11DepthStencilState* DepthNone() const { return m_DepthNone.Get(); }
		ID3D11DepthStencilState* DepthDefault() const { return m_DepthDefault.Get(); }
		ID3D11RasterizerState* CullNone() const { return m_CullNone.Get(); }
		ID3D11RasterizerState* CullClockwise() const { return m_CullClockwise.Get(); }
		ID3D11RasterizerState* CullCounterClockwise() const { return m_CullCounterClockwise.Get(); }
		ID3D11RasterizerState* Wireframe() const { return m_Wireframe.Get(); }

		bool IsValid() const;

	private:
		Microsoft::WRL::ComPtr<ID3D11BlendState> m_Opaque;
		Microsoft::WRL::ComPtr<ID3D11BlendState> m_AlphaBlend;
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_DepthNone;
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_DepthDefault;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_CullNone;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_CullClockwise;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_CullCounterClockwise;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_Wireframe;
	};

	// DirectXTK's BasicEffect with vertex colors enabled and no lighting, texturing or fog
	class BasicEffect
	{
	public:
		explicit BasicEffect(ID3D11Device* device);

		void SetWorld(const Matrix& world) { m_World = world; }
		void SetView(const Matrix& view) { m_View = view; }
		void SetProjection(const Matrix& projection) { m_Projection = projection; }

		void Apply(ID3D11DeviceContext* context);
		void GetVertexShaderBytecode(void const** shaderByteCode, size_t* byteCodeLength) const;

		bool IsValid() const { return m_VertexShader && m_PixelShader && m_ConstantBuffer; }

	private:
		Matrix m_World;
		Matrix m_View;
		Matrix m_Projection;
		Microsoft::WRL::ComPtr<ID3D11VertexShader> m_VertexShader;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> m_PixelShader;
		Microsoft::WRL::ComPtr<ID3D11Buffer> m_ConstantBuffer;
	};

	// Like DirectXTK's PrimitiveBatch<VertexPositionColor>: lines are batched until End, indexed draws are uploaded
	// and drawn right away with the effect and states currently bound
	class PrimitiveBatch
	{
	public:
		explicit PrimitiveBatch(ID3D11DeviceContext* context);

		void Begin();
		void End();

		void DrawLine(const VertexPositionColor& v1, const VertexPositionColor& v2);
		void DrawIndexed(D3D_PRIMITIVE_TOPOLOGY topology, const uint16_t* indices, size_t indexCount, const VertexPositionColor* vertices, size_t vertexCount);

	private:
		bool EnsureVertexCapacity(size_t count);
		bool EnsureIndexCapacity(size_t count);
		void FlushLines();

		ID3D11DeviceContext* m_Context = nullptr;
		Microsoft::WRL::ComPtr<ID3D11Device> m_Device;
		Microsoft::WRL::ComPtr<ID3D11Buffer> m_VertexBuffer;
		Microsoft::WRL::ComPtr<ID3D11Buffer> m_IndexBuffer;
		size_t m_VertexCapacity = 0;
		size_t m_IndexCapacity = 0;
		std::vector<VertexPositionColor> m_Lines;
	};
}
