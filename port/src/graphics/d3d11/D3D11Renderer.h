/*
 * Direct3D 11 renderer for Arx Libertatis, used by the Xbox (UWP) port.
 * Licensed under the GNU General Public License version 3 or later, like Arx Libertatis.
 */
#ifndef ARX_GRAPHICS_D3D11_D3D11RENDERER_H
#define ARX_GRAPHICS_D3D11_D3D11RENDERER_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <d3dcompiler.h>
// Other files need these, and they only work while the names below are still defined
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <commctrl.h>
#include <shlwapi.h>
// The Windows headers define these, Arx uses them as ordinary names, and every file is compiled as one unit
#undef interface
#undef DrawText
#undef PlaySound
#undef CreateWindow

#include <map>
#include <set>
#include <vector>

#include <glm/mat4x4.hpp>

#include "graphics/Renderer.h"
#include "graphics/Vertex.h"
#include "graphics/VertexBuffer.h"
#include "graphics/texture/Texture.h"
#include "graphics/texture/TextureStage.h"
#include "math/Rectangle.h"

class D3D11Renderer;

template <class T>
using ComPtr = Microsoft::WRL::ComPtr<T>;

class D3D11Texture final : public Texture {
	
public:
	
	explicit D3D11Texture(D3D11Renderer * renderer) : m_renderer(renderer) { }
	~D3D11Texture() override;
	
	void upload() override;
	void destroy() override;
	
	bool isNPOT() const { return m_isNPOT; }
	ID3D11ShaderResourceView * view() const { return m_view.Get(); }
	void orphan() { m_view.Reset(), m_texture.Reset(), m_renderer = nullptr; }
	
protected:
	
	bool create() override;
	
private:
	
	D3D11Renderer * m_renderer;
	ComPtr<ID3D11Texture2D> m_texture;
	ComPtr<ID3D11ShaderResourceView> m_view;
	bool m_isNPOT = false;
	
};

class D3D11TextureStage final : public TextureStage {
	
public:
	
	explicit D3D11TextureStage(unsigned stage)
		: TextureStage(stage)
		, colorOp(stage == 0 ? OpModulate : OpDisable)
		, alphaOp(stage == 0 ? OpSelectArg1 : OpDisable)
	{ }
	
	Texture * getTexture() const override { return texture; }
	void setTexture(Texture * newTexture) override { texture = static_cast<D3D11Texture *>(newTexture); }
	void resetTexture() override { texture = nullptr; }
	void setColorOp(TextureOp op) override { colorOp = op; }
	void setAlphaOp(TextureOp op) override { alphaOp = op; }
	void setMipMapLODBias(float value) override { bias = value; }
	
	bool isActive() const {
		return texture && texture->view() && (colorOp != OpDisable || alphaOp != OpDisable);
	}
	
	D3D11Texture * texture = nullptr;
	TextureOp colorOp;
	TextureOp alphaOp;
	float bias = 0.f;
	
};

class D3D11Renderer final : public Renderer {
	
public:
	
	enum VertexType { VertexTL, VertexSMY, VertexSMY3, VertexTypeCount };
	
	D3D11Renderer();
	~D3D11Renderer() override;
	
	/*!
	 * Set where to draw. Must be called before afterResize().
	 * \param window an HWND, or the IUnknown of a CoreWindow if isCoreWindow is set
	 */
	void setOutput(void * window, bool isCoreWindow, const Vec2i & size);
	
	//! Show the current frame. Keeps the frame contents so that snapshots work at any time.
	void present(int vsync);
	
	void initialize() override;
	void beforeResize(bool wasOrIsFullscreen) override;
	void afterResize() override;
	
	void SetViewMatrix(const glm::mat4x4 & matView) override;
	void SetProjectionMatrix(const glm::mat4x4 & matProj) override;
	
	void ReleaseAllTextures() override;
	void RestoreAllTextures() override;
	void reloadColorKeyTextures() override;
	
	Texture * createTexture() override;
	
	void SetViewport(const Rect & viewport) override;
	void SetScissor(const Rect & rect) override;
	
	void Clear(BufferFlags bufferFlags, Color clearColor = Color(), float clearDepth = 1.f,
	           size_t nrects = 0, Rect * rect = 0) override;
	
	void SetFogColor(Color color) override;
	void SetFogParams(float fogStart, float fogEnd) override;
	
	void SetAntialiasing(bool enable) override { ARX_UNUSED(enable); }
	void SetFillMode(FillMode mode) override { m_fillMode = mode; }
	
	float getMaxSupportedAnisotropy() const override { return 16.f; }
	void setMaxAnisotropy(float value) override;
	
	AlphaCutoutAntialising getMaxSupportedAlphaCutoutAntialiasing() const override { return NoAlphaCutoutAA; }
	
	std::unique_ptr<VertexBuffer<TexturedVertex>> createVertexBufferTL(size_t capacity, BufferUsage usage) override;
	std::unique_ptr<VertexBuffer<SMY_VERTEX>> createVertexBuffer(size_t capacity, BufferUsage usage) override;
	std::unique_ptr<VertexBuffer<SMY_VERTEX3>> createVertexBuffer3(size_t capacity, BufferUsage usage) override;
	
	void drawIndexed(Primitive primitive, const TexturedVertex * vertices, size_t nvertices,
	                 unsigned short * indices, size_t nindices) override;
	
	bool getSnapshot(Image & image) override;
	bool getSnapshot(Image & image, size_t width, size_t height) override;
	
	void draw(VertexType type, ID3D11Buffer * buffer, UINT stride, Primitive primitive,
	          size_t count, size_t offset);
	void drawIndexed(VertexType type, ID3D11Buffer * buffer, UINT stride, Primitive primitive,
	                 size_t offset, const unsigned short * indices, size_t nindices);
	
	ID3D11Device * device() const { return m_device.Get(); }
	ID3D11DeviceContext * context() const { return m_context.Get(); }
	
	void forget(D3D11Texture * texture);
	
private:
	
	void createTargets();
	void createPipeline();
	bool prepare(VertexType type, UINT stride, ID3D11Buffer * buffer, Primitive primitive);
	void drawFullscreenClear(const Rect & rect, bool color, bool depth, Color clearColor, float clearDepth);
	
	D3D11TextureStage * stage(size_t i) { return static_cast<D3D11TextureStage *>(m_TextureStages[i].get()); }
	
	ID3D11SamplerState * getSampler(const D3D11TextureStage & stage);
	ID3D11BlendState * getBlend(BlendingFactor src, BlendingFactor dst);
	ID3D11RasterizerState * getRasterizer(bool cull, unsigned depthOffset, bool scissor);
	ID3D11DepthStencilState * getDepth(bool test, bool write);
	
	//! Upload transient data to a ring buffer, returns the byte offset
	UINT stream(ComPtr<ID3D11Buffer> & buffer, UINT & size, UINT & pos, UINT bind,
	            const void * data, UINT bytes, UINT align);
	
	void * m_window = nullptr;
	bool m_isCoreWindow = false;
	Vec2i m_size = Vec2i(0);
	Vec2i m_targetSize = Vec2i(0);
	
	ComPtr<ID3D11Device> m_device;
	ComPtr<ID3D11DeviceContext> m_context;
	ComPtr<IDXGISwapChain1> m_swapchain;
	ComPtr<ID3D11Texture2D> m_color;
	ComPtr<ID3D11RenderTargetView> m_colorView;
	ComPtr<ID3D11Texture2D> m_depth;
	ComPtr<ID3D11DepthStencilView> m_depthView;
	
	ComPtr<ID3D11VertexShader> m_vs[VertexTypeCount];
	ComPtr<ID3D11InputLayout> m_layout[VertexTypeCount];
	ComPtr<ID3D11PixelShader> m_ps[4];
	ComPtr<ID3D11Buffer> m_vsConstants;
	ComPtr<ID3D11Buffer> m_psConstants;
	
	std::map<u64, ComPtr<ID3D11SamplerState>> m_samplers;
	std::map<u32, ComPtr<ID3D11BlendState>> m_blends;
	std::map<u32, ComPtr<ID3D11RasterizerState>> m_rasterizers;
	ComPtr<ID3D11DepthStencilState> m_depthStates[4];
	
	ComPtr<ID3D11Buffer> m_streamVertices, m_streamIndices;
	UINT m_streamVerticesSize = 0, m_streamVerticesPos = 0;
	UINT m_streamIndicesSize = 0, m_streamIndicesPos = 0;
	std::vector<unsigned short> m_fan;
	
	glm::mat4x4 m_view, m_projection;
	glm::mat4x4 m_boundMatrix;
	bool m_matrixValid = false;
	
	struct PixelConstants {
		float fogColor[4];
		float fogParams[4]; // start, end, enabled, alpha reference
		float ops[3][4];    // color mode, color scale, alpha mode, alpha scale
	};
	PixelConstants m_pixel = { };
	PixelConstants m_boundPixel = { };
	bool m_pixelValid = false;
	
	Rect m_viewport;
	Rect m_scissor;
	FillMode m_fillMode = FillSolid;
	float m_anisotropy = 1.f;
	
	std::set<D3D11Texture *> m_textures;
	
};

#endif // ARX_GRAPHICS_D3D11_D3D11RENDERER_H
