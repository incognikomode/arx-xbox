/*
 * Direct3D 11 renderer for Arx Libertatis, used by the Xbox (UWP) port.
 * Reproduces the fixed-function behaviour of the OpenGL renderer with small shaders.
 * Only needs feature level 10.0.
 * Licensed under the GNU General Public License version 3 or later, like Arx Libertatis.
 */
#include "graphics/d3d11/D3D11Renderer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <glm/gtc/type_ptr.hpp>

#include "core/Config.h"
#include "graphics/Color.h"
#include "graphics/image/Image.h"
#include "io/log/Logger.h"

static const char g_shaderSource[] = R"(
cbuffer VSConstants : register(b0) { float4x4 transform; };

struct VSOutput {
	float4 position : SV_Position;
	float4 color : COLOR;
	float2 uv0 : TEXCOORD0;
	float2 uv1 : TEXCOORD1;
	float2 uv2 : TEXCOORD2;
	float fogDepth : TEXCOORD3;
};

#ifdef VERTEX
struct VSInput {
	#ifdef TL
	float4 position : POSITION;
	#else
	float3 position : POSITION;
	#endif
	float4 color : COLOR;
	float2 uv0 : TEXCOORD0;
	#ifdef MULTI
	float2 uv1 : TEXCOORD1;
	float2 uv2 : TEXCOORD2;
	#endif
};
VSOutput main(VSInput v) {
	VSOutput o;
	#ifdef TL
	o.position = mul(transform, v.position);
	#else
	o.position = mul(transform, float4(v.position, 1));
	#endif
	o.position.z = (o.position.z + o.position.w) * 0.5; // OpenGL to Direct3D depth range
	o.color = v.color;
	o.uv0 = v.uv0;
	#ifdef MULTI
	o.uv1 = v.uv1;
	o.uv2 = v.uv2;
	#else
	o.uv1 = v.uv0;
	o.uv2 = v.uv0;
	#endif
	o.fogDepth = o.position.w;
	return o;
}
#endif

#ifdef PIXEL
cbuffer PSConstants : register(b0) {
	float4 fogColor;
	float4 fogParams;
	float4 ops[3];
};
Texture2D tex0 : register(t0);
Texture2D tex1 : register(t1);
Texture2D tex2 : register(t2);
SamplerState samp0 : register(s0);
SamplerState samp1 : register(s1);
SamplerState samp2 : register(s2);
float4 combine(float4 previous, float4 texel, float4 op) {
	float4 o = previous;
	if(op.x > 1.5) o.rgb = previous.rgb * texel.rgb * op.y; else if(op.x > 0.5) o.rgb = texel.rgb;
	if(op.z > 1.5) o.a = previous.a * texel.a * op.w; else if(op.z > 0.5) o.a = texel.a;
	return saturate(o);
}
float4 main(VSOutput i) : SV_Target {
	float4 c = i.color;
	#if STAGES > 0
	c = combine(c, tex0.Sample(samp0, i.uv0), ops[0]);
	#endif
	#if STAGES > 1
	c = combine(c, tex1.Sample(samp1, i.uv1), ops[1]);
	#endif
	#if STAGES > 2
	c = combine(c, tex2.Sample(samp2, i.uv2), ops[2]);
	#endif
	if(fogParams.w >= 0 && c.a <= fogParams.w) discard;
	if(fogParams.z > 0) {
		c.rgb = lerp(fogColor.rgb, c.rgb, saturate((fogParams.y - i.fogDepth) / (fogParams.y - fogParams.x)));
	}
	return c;
}
#endif
)";

static bool check(HRESULT hr, const char * what) {
	if(FAILED(hr)) {
		LogError << "Direct3D 11: " << what << " failed: " << long(hr);
		return false;
	}
	return true;
}

// Textures

D3D11Texture::~D3D11Texture() {
	if(m_renderer) {
		m_renderer->forget(this);
	}
}

bool D3D11Texture::create() {
	m_storedSize = getSize();
	auto isPowerOfTwo = [](s32 v) { return (v & (v - 1)) == 0; };
	m_isNPOT = !isPowerOfTwo(getSize().x) || !isPowerOfTwo(getSize().y);
	return m_renderer != nullptr;
}

void D3D11Texture::destroy() {
	m_view.Reset();
	m_texture.Reset();
}

void D3D11Texture::upload() {
	
	if(!m_renderer || !m_renderer->device() || getSize().x <= 0 || getSize().y <= 0) {
		return;
	}
	
	const size_t count = size_t(getSize().x) * size_t(getSize().y);
	const unsigned char * in = m_image.getData();
	std::vector<unsigned char> pixels(count * 4);
	unsigned char * out = pixels.data();
	
	for(size_t i = 0; i < count; i++, out += 4) {
		switch(getFormat()) {
			case Image::Format_L8: {
				out[0] = out[1] = out[2] = in[0], out[3] = isIntensity() ? in[0] : 255, in += 1;
				break;
			}
			case Image::Format_A8:       out[0] = out[1] = out[2] = 0, out[3] = in[0], in += 1; break;
			case Image::Format_L8A8:     out[0] = out[1] = out[2] = in[0], out[3] = in[1], in += 2; break;
			case Image::Format_R8G8B8:   out[0] = in[0], out[1] = in[1], out[2] = in[2], out[3] = 255, in += 3; break;
			case Image::Format_B8G8R8:   out[0] = in[2], out[1] = in[1], out[2] = in[0], out[3] = 255, in += 3; break;
			case Image::Format_R8G8B8A8: out[0] = in[0], out[1] = in[1], out[2] = in[2], out[3] = in[3], in += 4; break;
			case Image::Format_B8G8R8A8: out[0] = in[2], out[1] = in[1], out[2] = in[0], out[3] = in[3], in += 4; break;
			default: {
				LogError << "Direct3D 11: unsupported image format " << long(getFormat());
				return;
			}
		}
	}
	
	if(!m_texture) {
		D3D11_TEXTURE2D_DESC desc = { };
		desc.Width = UINT(getSize().x);
		desc.Height = UINT(getSize().y);
		desc.MipLevels = hasMipmaps() ? 0 : 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		if(hasMipmaps()) {
			desc.BindFlags |= D3D11_BIND_RENDER_TARGET;
			desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
		}
		if(!check(m_renderer->device()->CreateTexture2D(&desc, nullptr, &m_texture), "creating a texture")
		   || !check(m_renderer->device()->CreateShaderResourceView(m_texture.Get(), nullptr, &m_view),
		             "creating a texture view")) {
			destroy();
			return;
		}
	}
	
	m_renderer->context()->UpdateSubresource(m_texture.Get(), 0, nullptr, pixels.data(), UINT(getSize().x) * 4, 0);
	if(hasMipmaps()) {
		m_renderer->context()->GenerateMips(m_view.Get());
	}
	
}

// Vertex buffers

template <class Vertex>
struct VertexTypeOf;
template <>
struct VertexTypeOf<TexturedVertex> { static constexpr auto value = D3D11Renderer::VertexTL; };
template <>
struct VertexTypeOf<SMY_VERTEX> { static constexpr auto value = D3D11Renderer::VertexSMY; };
template <>
struct VertexTypeOf<SMY_VERTEX3> { static constexpr auto value = D3D11Renderer::VertexSMY3; };

/*!
 * Vertex buffer with a copy in system memory.
 * Direct3D cannot partially update a buffer that is in use without either promising not to touch
 * vertices still in use or discarding everything, so keep all data around to re-upload if needed.
 */
template <class Vertex>
class D3D11VertexBuffer final : public VertexBuffer<Vertex> {
	
public:
	
	D3D11VertexBuffer(D3D11Renderer * renderer, size_t capacity)
		: VertexBuffer<Vertex>(capacity)
		, m_renderer(renderer)
		, m_data(capacity)
	{
		D3D11_BUFFER_DESC desc = { };
		desc.ByteWidth = UINT(capacity * sizeof(Vertex));
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		check(renderer->device()->CreateBuffer(&desc, nullptr, &m_buffer), "creating a vertex buffer");
	}
	
	void setData(const Vertex * vertices, size_t count, size_t offset, BufferFlags flags) override {
		arx_assert(offset + count <= this->capacity());
		std::copy(vertices, vertices + count, m_data.begin() + ptrdiff_t(offset));
		update(flags, offset, count);
	}
	
	Vertex * lock(BufferFlags flags, size_t offset, size_t count) override {
		m_lockFlags = flags;
		m_lockOffset = offset;
		m_lockCount = std::min(count, this->capacity() - offset);
		return m_data.data() + offset;
	}
	
	void unlock() override {
		update(m_lockFlags, m_lockOffset, m_lockCount);
	}
	
	void draw(Renderer::Primitive primitive, size_t count, size_t offset) const override {
		m_renderer->draw(VertexTypeOf<Vertex>::value, m_buffer.Get(), sizeof(Vertex), primitive, count, offset);
	}
	
	void drawIndexed(Renderer::Primitive primitive, size_t count, size_t offset,
	                 const unsigned short * indices, size_t nbindices) const override {
		ARX_UNUSED(count);
		m_renderer->drawIndexed(VertexTypeOf<Vertex>::value, m_buffer.Get(), sizeof(Vertex), primitive,
		                        offset, indices, nbindices);
	}
	
private:
	
	void update(BufferFlags flags, size_t offset, size_t count) {
		if(!m_buffer || count == 0) {
			return;
		}
		D3D11_MAP mode = D3D11_MAP_WRITE_NO_OVERWRITE;
		if(!m_initialized || !(flags & NoOverwrite)) {
			mode = D3D11_MAP_WRITE_DISCARD;
			if(!(flags & DiscardBuffer)) {
				offset = 0, count = this->capacity();
			}
			m_initialized = true;
		}
		D3D11_MAPPED_SUBRESOURCE map;
		if(check(m_renderer->context()->Map(m_buffer.Get(), 0, mode, 0, &map), "mapping a vertex buffer")) {
			std::memcpy(static_cast<Vertex *>(map.pData) + offset, m_data.data() + offset, count * sizeof(Vertex));
			m_renderer->context()->Unmap(m_buffer.Get(), 0);
		}
	}
	
	D3D11Renderer * m_renderer;
	ComPtr<ID3D11Buffer> m_buffer;
	std::vector<Vertex> m_data;
	bool m_initialized = false;
	BufferFlags m_lockFlags = 0;
	size_t m_lockOffset = 0;
	size_t m_lockCount = 0;
	
};

// Renderer

D3D11Renderer::D3D11Renderer()
	: m_view(1.f)
	, m_projection(1.f)
	, m_boundMatrix(1.f)
{ }

D3D11Renderer::~D3D11Renderer() {
	if(isInitialized()) {
		onRendererShutdown();
		m_TextureStages.clear();
	}
	for(D3D11Texture * texture : m_textures) {
		texture->orphan();
	}
}

void D3D11Renderer::setOutput(void * window, bool isCoreWindow, const Vec2i & size) {
	if(window != m_window) {
		m_swapchain.Reset();
	}
	m_window = window;
	m_isCoreWindow = isCoreWindow;
	m_size = size;
}

void D3D11Renderer::initialize() {
	
	static const D3D_FEATURE_LEVEL levels[] = {
		D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
	};
	UINT skip = 0;
	#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
	if(std::getenv("ARX_D3D_LEVEL10")) {
		skip = 2; // Limit to what ordinary apps get on the Xbox One
	}
	#endif
	D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_10_0;
	if(!check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
	                            levels + skip, UINT(std::size(levels)) - skip, D3D11_SDK_VERSION,
	                            &m_device, &level, &m_context), "creating the device")) {
		return;
	}
	
	LogInfo << "Using Direct3D 11, feature level " << (int(level) >> 12) << '.' << ((int(level) >> 8) & 15);
	
	setMaxAnisotropy(float(config.video.maxAnisotropicFiltering));
	
	createPipeline();
	
}

void D3D11Renderer::createPipeline() {
	
	auto compile = [](const char * target, const D3D_SHADER_MACRO * defines) {
		ComPtr<ID3DBlob> code, errors;
		HRESULT hr = D3DCompile(g_shaderSource, sizeof(g_shaderSource) - 1, "arx", defines, nullptr, "main",
		                        target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
		if(FAILED(hr)) {
			LogError << "Shader error: " << (errors ? static_cast<const char *>(errors->GetBufferPointer()) : "?");
			code.Reset();
		}
		return code;
	};
	
	static const D3D_SHADER_MACRO vsDefines[VertexTypeCount][3] = {
		{ { "VERTEX", "1" }, { "TL", "1" }, { nullptr, nullptr } },
		{ { "VERTEX", "1" }, { nullptr, nullptr }, { nullptr, nullptr } },
		{ { "VERTEX", "1" }, { "MULTI", "1" }, { nullptr, nullptr } },
	};
	for(size_t i = 0; i < VertexTypeCount; i++) {
		ComPtr<ID3DBlob> code = compile("vs_4_0", vsDefines[i]);
		if(!code) {
			return;
		}
		check(m_device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &m_vs[i]),
		      "creating a vertex shader");
		const UINT base = (i == VertexTL) ? 16 : 12;
		const D3D11_INPUT_ELEMENT_DESC elements[] = {
			{ "POSITION", 0, (i == VertexTL) ? DXGI_FORMAT_R32G32B32A32_FLOAT : DXGI_FORMAT_R32G32B32_FLOAT,
			  0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, base, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, base + 4, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, base + 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, base + 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		};
		check(m_device->CreateInputLayout(elements, i == VertexSMY3 ? 5 : 3, code->GetBufferPointer(),
		                                  code->GetBufferSize(), &m_layout[i]), "creating a vertex layout");
	}
	static_assert(sizeof(TexturedVertex) == 28 && sizeof(SMY_VERTEX) == 24 && sizeof(SMY_VERTEX3) == 40);
	
	static const char * const counts[] = { "0", "1", "2", "3" };
	for(size_t i = 0; i < std::size(m_ps); i++) {
		const D3D_SHADER_MACRO defines[] = { { "PIXEL", "1" }, { "STAGES", counts[i] }, { nullptr, nullptr } };
		ComPtr<ID3DBlob> code = compile("ps_4_0", defines);
		if(!code) {
			return;
		}
		check(m_device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &m_ps[i]),
		      "creating a pixel shader");
	}
	
	D3D11_BUFFER_DESC desc = { };
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	desc.ByteWidth = sizeof(glm::mat4x4);
	check(m_device->CreateBuffer(&desc, nullptr, &m_vsConstants), "creating constants");
	desc.ByteWidth = sizeof(PixelConstants);
	check(m_device->CreateBuffer(&desc, nullptr, &m_psConstants), "creating constants");
	
}

void D3D11Renderer::createTargets() {
	
	if(!m_device || !m_window || m_size.x <= 0 || m_size.y <= 0) {
		return;
	}
	
	if(m_swapchain && m_targetSize == m_size) {
		return;
	}
	
	m_context->OMSetRenderTargets(0, nullptr, nullptr);
	m_colorView.Reset(), m_color.Reset(), m_depthView.Reset(), m_depth.Reset();
	m_context->Flush();
	
	if(m_swapchain) {
		check(m_swapchain->ResizeBuffers(0, UINT(m_size.x), UINT(m_size.y), DXGI_FORMAT_UNKNOWN, 0), "resizing");
	} else {
		ComPtr<IDXGIDevice1> dxgi;
		ComPtr<IDXGIAdapter> adapter;
		ComPtr<IDXGIFactory2> factory;
		if(!check(m_device.As(&dxgi), "getting the DXGI device") || !check(dxgi->GetAdapter(&adapter), "GetAdapter")
		   || !check(adapter->GetParent(IID_PPV_ARGS(&factory)), "getting the DXGI factory")) {
			return;
		}
		dxgi->SetMaximumFrameLatency(1);
		DXGI_SWAP_CHAIN_DESC1 desc = { };
		desc.Width = UINT(m_size.x);
		desc.Height = UINT(m_size.y);
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
		desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
		HRESULT hr;
		if(m_isCoreWindow) {
			hr = factory->CreateSwapChainForCoreWindow(m_device.Get(), static_cast<IUnknown *>(m_window),
			                                           &desc, nullptr, &m_swapchain);
		} else {
			#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
			hr = factory->CreateSwapChainForHwnd(m_device.Get(), static_cast<HWND>(m_window),
			                                     &desc, nullptr, nullptr, &m_swapchain);
			factory->MakeWindowAssociation(static_cast<HWND>(m_window), DXGI_MWA_NO_ALT_ENTER);
			#else
			hr = E_NOTIMPL;
			#endif
		}
		if(!check(hr, "creating the swap chain")) {
			return;
		}
	}
	
	D3D11_TEXTURE2D_DESC desc = { };
	desc.Width = UINT(m_size.x);
	desc.Height = UINT(m_size.y);
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.BindFlags = D3D11_BIND_RENDER_TARGET;
	check(m_device->CreateTexture2D(&desc, nullptr, &m_color), "creating the color target");
	check(m_device->CreateRenderTargetView(m_color.Get(), nullptr, &m_colorView), "creating the color view");
	desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
	check(m_device->CreateTexture2D(&desc, nullptr, &m_depth), "creating the depth target");
	check(m_device->CreateDepthStencilView(m_depth.Get(), nullptr, &m_depthView), "creating the depth view");
	
	m_targetSize = m_size;
	
}

void D3D11Renderer::beforeResize(bool wasOrIsFullscreen) {
	ARX_UNUSED(wasOrIsFullscreen);
}

void D3D11Renderer::afterResize() {
	
	createTargets();
	
	if(isInitialized() || !m_colorView) {
		return;
	}
	
	m_TextureStages.clear();
	for(unsigned i = 0; i < 3; i++) {
		m_TextureStages.push_back(std::make_unique<D3D11TextureStage>(i));
	}
	
	Clear(BufferFlags(ColorBuffer) | DepthBuffer);
	
	onRendererInit();
	
}

void D3D11Renderer::present(int vsync) {
	
	if(!m_swapchain || !m_color) {
		return;
	}
	
	ComPtr<ID3D11Texture2D> back;
	if(check(m_swapchain->GetBuffer(0, IID_PPV_ARGS(&back)), "getting the back buffer")) {
		m_context->OMSetRenderTargets(0, nullptr, nullptr);
		m_context->CopyResource(back.Get(), m_color.Get());
	}
	static const bool s_logSpeed = std::getenv("ARX_LOG_SPEED") != nullptr;
	static LARGE_INTEGER s_frequency, s_start, s_last, s_origin;
	static int s_frames = 0;
	static double s_busy = 0.0, s_longest = 0.0;
	LARGE_INTEGER now;
	if(s_logSpeed) {
		QueryPerformanceFrequency(&s_frequency);
		QueryPerformanceCounter(&now);
		s_busy += double(now.QuadPart - s_last.QuadPart) / s_frequency.QuadPart;
	}
	HRESULT hr = m_swapchain->Present(vsync != 0 ? 1 : 0, 0);
	if(s_logSpeed) {
		LARGE_INTEGER end;
		QueryPerformanceCounter(&end);
		s_longest = std::max(s_longest, double(end.QuadPart - s_last.QuadPart) / s_frequency.QuadPart);
		s_last = end;
		if(!s_origin.QuadPart) {
			s_origin = end;
		}
		s_frames++;
		double seconds = double(end.QuadPart - s_start.QuadPart) / s_frequency.QuadPart;
		if(seconds >= 2.0) {
			if(s_start.QuadPart) {
				std::printf("%.0f s: %.1f frames per second, %.1f ms work per frame, longest frame %.0f ms\n",
				            double(end.QuadPart - s_origin.QuadPart) / s_frequency.QuadPart, s_frames / seconds, s_busy * 1000.0 / s_frames, s_longest * 1000.0);
				std::fflush(stdout);
			}
			s_start = end, s_frames = 0, s_busy = 0.0, s_longest = 0.0;
		}
	}
	if(hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
		LogCritical << "Direct3D 11: graphics device lost: " << long(m_device->GetDeviceRemovedReason());
	}
	
}

void D3D11Renderer::SetViewMatrix(const glm::mat4x4 & matView) {
	m_view = matView;
}

void D3D11Renderer::SetProjectionMatrix(const glm::mat4x4 & matProj) {
	m_projection = matProj;
}

void D3D11Renderer::ReleaseAllTextures() {
	for(D3D11Texture * texture : m_textures) {
		texture->destroy();
	}
}

void D3D11Renderer::RestoreAllTextures() {
	for(D3D11Texture * texture : m_textures) {
		texture->restore();
	}
}

void D3D11Renderer::reloadColorKeyTextures() {
	for(D3D11Texture * texture : m_textures) {
		if(texture->hasColorKey()) {
			texture->restore();
		}
	}
}

Texture * D3D11Renderer::createTexture() {
	D3D11Texture * texture = new D3D11Texture(this);
	m_textures.insert(texture);
	return texture;
}

void D3D11Renderer::forget(D3D11Texture * texture) {
	m_textures.erase(texture);
	for(size_t i = 0; i < m_TextureStages.size(); i++) {
		if(stage(i)->texture == texture) {
			stage(i)->texture = nullptr;
		}
	}
}

void D3D11Renderer::SetViewport(const Rect & viewport) {
	m_viewport = viewport;
}

void D3D11Renderer::SetScissor(const Rect & rect) {
	m_scissor = rect;
}

void D3D11Renderer::Clear(BufferFlags bufferFlags, Color clearColor, float clearDepth, size_t nrects, Rect * rect) {
	
	if(!m_colorView) {
		return;
	}
	
	const bool color = (bufferFlags & ColorBuffer) != 0;
	const bool depth = (bufferFlags & DepthBuffer) != 0;
	
	if(nrects) {
		for(size_t i = 0; i < nrects; i++) {
			drawFullscreenClear(rect[i], color, depth, clearColor, clearDepth);
		}
		return;
	}
	
	if(color) {
		Color4f c(clearColor);
		const float values[4] = { c.r, c.g, c.b, c.a };
		m_context->ClearRenderTargetView(m_colorView.Get(), values);
	}
	if(depth) {
		m_context->ClearDepthStencilView(m_depthView.Get(), D3D11_CLEAR_DEPTH, clearDepth, 0);
	}
	
}

void D3D11Renderer::drawFullscreenClear(const Rect & rect, bool color, bool depth, Color clearColor,
                                        float clearDepth) {
	
	if(m_TextureStages.empty()) {
		return;
	}
	
	// Feature level 10 cannot clear part of a target, so draw a rectangle instead
	const Rect oldViewport = m_viewport, oldScissor = m_scissor;
	const RenderState oldState = m_state;
	const FillMode oldFill = m_fillMode;
	D3D11Texture * oldTextures[3];
	for(size_t i = 0; i < 3; i++) {
		oldTextures[i] = stage(i)->texture;
		stage(i)->texture = nullptr;
	}
	
	m_viewport = Rect(m_targetSize.x, m_targetSize.y);
	m_scissor = rect;
	m_fillMode = FillSolid;
	RenderState state = RenderState().depthWrite(depth);
	if(!color) {
		state.setBlend(BlendZero, BlendOne);
	}
	m_state = state;
	
	const float w = float(m_targetSize.x), h = float(m_targetSize.y);
	const float z = clearDepth * 2.f - 1.f;
	const ColorRGBA c = clearColor.toRGBA();
	const TexturedVertex vertices[] = {
		TexturedVertex(Vec3f(-1.f, -1.f, z), 1.f, c, Vec2f(0.f)),
		TexturedVertex(Vec3f(w, -1.f, z), 1.f, c, Vec2f(0.f)),
		TexturedVertex(Vec3f(-1.f, h, z), 1.f, c, Vec2f(0.f)),
		TexturedVertex(Vec3f(w, h, z), 1.f, c, Vec2f(0.f)),
	};
	unsigned short indices[] = { 0, 1, 2, 2, 1, 3 };
	drawIndexed(TriangleList, vertices, std::size(vertices), indices, std::size(indices));
	
	m_viewport = oldViewport, m_scissor = oldScissor, m_state = oldState, m_fillMode = oldFill;
	for(size_t i = 0; i < 3; i++) {
		stage(i)->texture = oldTextures[i];
	}
	
}

void D3D11Renderer::SetFogColor(Color color) {
	Color4f c(color);
	m_pixel.fogColor[0] = c.r, m_pixel.fogColor[1] = c.g, m_pixel.fogColor[2] = c.b, m_pixel.fogColor[3] = c.a;
}

void D3D11Renderer::SetFogParams(float fogStart, float fogEnd) {
	m_pixel.fogParams[0] = fogStart;
	m_pixel.fogParams[1] = (fogEnd == fogStart) ? fogStart + 0.001f : fogEnd;
}

void D3D11Renderer::setMaxAnisotropy(float value) {
	m_anisotropy = std::min(std::max(value, 1.f), getMaxSupportedAnisotropy());
}

std::unique_ptr<VertexBuffer<TexturedVertex>> D3D11Renderer::createVertexBufferTL(size_t capacity, BufferUsage) {
	return std::make_unique<D3D11VertexBuffer<TexturedVertex>>(this, capacity);
}

std::unique_ptr<VertexBuffer<SMY_VERTEX>> D3D11Renderer::createVertexBuffer(size_t capacity, BufferUsage) {
	return std::make_unique<D3D11VertexBuffer<SMY_VERTEX>>(this, capacity);
}

std::unique_ptr<VertexBuffer<SMY_VERTEX3>> D3D11Renderer::createVertexBuffer3(size_t capacity, BufferUsage) {
	return std::make_unique<D3D11VertexBuffer<SMY_VERTEX3>>(this, capacity);
}

// State objects

ID3D11SamplerState * D3D11Renderer::getSampler(const D3D11TextureStage & s) {
	
	const bool mips = s.texture->hasMipmaps();
	const bool minLinear = s.getMinFilter() == TextureStage::FilterLinear;
	const bool magLinear = s.getMagFilter() == TextureStage::FilterLinear;
	const TextureStage::WrapMode wrap = s.texture->isNPOT() ? TextureStage::WrapClamp : s.getWrapMode();
	const int bias = int(s.bias * 16.f);
	const unsigned aniso = (mips && minLinear && magLinear) ? unsigned(m_anisotropy) : 1;
	
	const u64 key = u64(mips) | (u64(minLinear) << 1) | (u64(magLinear) << 2) | (u64(wrap) << 3)
	                | (u64(aniso) << 8) | (u64(u32(bias)) << 32);
	ComPtr<ID3D11SamplerState> & sampler = m_samplers[key];
	if(!sampler) {
		D3D11_SAMPLER_DESC desc = { };
		if(aniso > 1) {
			desc.Filter = D3D11_FILTER_ANISOTROPIC;
		} else {
			desc.Filter = D3D11_FILTER((minLinear ? 0x10 : 0) | (magLinear ? 0x4 : 0) | (mips ? 0x1 : 0));
		}
		static const D3D11_TEXTURE_ADDRESS_MODE modes[] = {
			D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_MIRROR, D3D11_TEXTURE_ADDRESS_CLAMP
		};
		desc.AddressU = desc.AddressV = desc.AddressW = modes[wrap];
		desc.MipLODBias = float(bias) / 16.f;
		desc.MaxAnisotropy = aniso;
		desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		desc.MaxLOD = mips ? D3D11_FLOAT32_MAX : 0.f;
		check(m_device->CreateSamplerState(&desc, &sampler), "creating a sampler");
	}
	return sampler.Get();
}

ID3D11BlendState * D3D11Renderer::getBlend(BlendingFactor src, BlendingFactor dst) {
	
	ComPtr<ID3D11BlendState> & blend = m_blends[u32(src) | (u32(dst) << 8)];
	if(!blend) {
		auto convert = [](BlendingFactor factor, bool alpha) {
			switch(factor) {
				case BlendZero:             return D3D11_BLEND_ZERO;
				case BlendOne:              return D3D11_BLEND_ONE;
				case BlendSrcColor:         return alpha ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_SRC_COLOR;
				case BlendSrcAlpha:         return D3D11_BLEND_SRC_ALPHA;
				case BlendInvSrcColor:      return alpha ? D3D11_BLEND_INV_SRC_ALPHA : D3D11_BLEND_INV_SRC_COLOR;
				case BlendInvSrcAlpha:      return D3D11_BLEND_INV_SRC_ALPHA;
				case BlendSrcAlphaSaturate: return alpha ? D3D11_BLEND_ONE : D3D11_BLEND_SRC_ALPHA_SAT;
				case BlendDstColor:         return alpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_DEST_COLOR;
				case BlendDstAlpha:         return D3D11_BLEND_DEST_ALPHA;
				case BlendInvDstColor:      return alpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_INV_DEST_COLOR;
				case BlendInvDstAlpha:      return D3D11_BLEND_INV_DEST_ALPHA;
			}
			return D3D11_BLEND_ONE;
		};
		D3D11_BLEND_DESC desc = { };
		D3D11_RENDER_TARGET_BLEND_DESC & target = desc.RenderTarget[0];
		target.BlendEnable = src != BlendOne || dst != BlendZero;
		target.SrcBlend = convert(src, false);
		target.DestBlend = convert(dst, false);
		target.SrcBlendAlpha = convert(src, true);
		target.DestBlendAlpha = convert(dst, true);
		target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		check(m_device->CreateBlendState(&desc, &blend), "creating a blend state");
	}
	return blend.Get();
}

ID3D11RasterizerState * D3D11Renderer::getRasterizer(bool cull, unsigned depthOffset, bool scissor) {
	
	const bool wire = m_fillMode == FillWireframe;
	ComPtr<ID3D11RasterizerState> & state = m_rasterizers[u32(cull) | (u32(scissor) << 1) | (u32(wire) << 2)
	                                                      | (depthOffset << 3)];
	if(!state) {
		D3D11_RASTERIZER_DESC desc = { };
		desc.FillMode = wire ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
		desc.CullMode = cull ? D3D11_CULL_BACK : D3D11_CULL_NONE;
		desc.FrontCounterClockwise = TRUE;
		desc.DepthBias = -int(depthOffset);
		desc.SlopeScaledDepthBias = -float(depthOffset);
		desc.DepthClipEnable = TRUE;
		desc.ScissorEnable = scissor;
		check(m_device->CreateRasterizerState(&desc, &state), "creating a rasterizer state");
	}
	return state.Get();
}

ID3D11DepthStencilState * D3D11Renderer::getDepth(bool test, bool write) {
	
	ComPtr<ID3D11DepthStencilState> & state = m_depthStates[(test ? 1 : 0) | (write ? 2 : 0)];
	if(!state) {
		D3D11_DEPTH_STENCIL_DESC desc = { };
		desc.DepthEnable = TRUE;
		desc.DepthFunc = test ? D3D11_COMPARISON_LESS_EQUAL : D3D11_COMPARISON_ALWAYS;
		desc.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
		check(m_device->CreateDepthStencilState(&desc, &state), "creating a depth state");
	}
	return state.Get();
}

// Drawing

bool D3D11Renderer::prepare(VertexType type, UINT stride, ID3D11Buffer * buffer, Primitive primitive) {
	
	if(!m_colorView || !buffer || !m_ps[3] || m_viewport.width() <= 0 || m_viewport.height() <= 0) {
		return false;
	}
	
	// Transform
	glm::mat4x4 matrix(1.f);
	if(type == VertexTL) {
		// Pixels to clip space, with (0, 0) being the center of the first pixel as in Direct3D 7
		const float w = float(m_viewport.width()), h = float(m_viewport.height());
		matrix[0][0] = 2.f / w;
		matrix[1][1] = -2.f / h;
		matrix[3][0] = 1.f / w - 1.f;
		matrix[3][1] = 1.f - 1.f / h;
	} else {
		matrix = m_projection * m_view;
	}
	if(!m_matrixValid || matrix != m_boundMatrix) {
		m_context->UpdateSubresource(m_vsConstants.Get(), 0, nullptr, glm::value_ptr(matrix), 0, 0);
		m_boundMatrix = matrix;
		m_matrixValid = true;
	}
	
	// Blending and alpha test
	BlendingFactor src = m_state.getBlendSrc();
	const BlendingFactor dst = m_state.getBlendDst();
	float alphaRef = -1.f;
	if(m_state.getAlphaCutout()) {
		if(src == BlendOne && dst == BlendOne) {
			src = BlendSrcAlpha;
			alphaRef = 0.f;
		} else if(src == BlendSrcAlpha || dst == BlendInvSrcAlpha) {
			alphaRef = 0.f;
		} else {
			alphaRef = 0.5f;
		}
	}
	m_pixel.fogParams[2] = m_state.getFog() ? 1.f : 0.f;
	m_pixel.fogParams[3] = alphaRef;
	
	// Textures
	size_t stages = 0;
	ID3D11ShaderResourceView * views[3] = { };
	ID3D11SamplerState * samplers[3] = { };
	for(size_t i = 0; i < 3; i++) {
		const D3D11TextureStage & s = *stage(i);
		float * op = m_pixel.ops[i];
		op[0] = op[2] = 0.f, op[1] = op[3] = 1.f;
		if(!s.isActive()) {
			continue;
		}
		auto set = [](TextureStage::TextureOp value, float & mode, float & scale) {
			switch(value) {
				case TextureStage::OpDisable:    mode = 0.f; break;
				case TextureStage::OpSelectArg1: mode = 1.f; break;
				case TextureStage::OpModulate:   mode = 2.f; break;
				case TextureStage::OpModulate2X: mode = 2.f, scale = 2.f; break;
				case TextureStage::OpModulate4X: mode = 2.f, scale = 4.f; break;
			}
		};
		set(s.colorOp, op[0], op[1]);
		set(s.alphaOp, op[2], op[3]);
		views[i] = s.texture->view();
		samplers[i] = getSampler(s);
		stages = i + 1;
	}
	if(!m_pixelValid || std::memcmp(&m_pixel, &m_boundPixel, sizeof(m_pixel)) != 0) {
		m_context->UpdateSubresource(m_psConstants.Get(), 0, nullptr, &m_pixel, 0, 0);
		m_boundPixel = m_pixel;
		m_pixelValid = true;
	}
	
	// Bind everything
	const D3D11_VIEWPORT viewport = {
		float(m_viewport.left), float(m_viewport.top), float(m_viewport.width()), float(m_viewport.height()), 0.f, 1.f
	};
	m_context->RSSetViewports(1, &viewport);
	const bool scissor = m_scissor.isValid();
	if(scissor) {
		const D3D11_RECT rect = { m_scissor.left, m_scissor.top, m_scissor.right, m_scissor.bottom };
		m_context->RSSetScissorRects(1, &rect);
	}
	m_context->RSSetState(getRasterizer(m_state.getCull(), m_state.getDepthOffset(), scissor));
	m_context->OMSetRenderTargets(1, m_colorView.GetAddressOf(), m_depthView.Get());
	m_context->OMSetBlendState(getBlend(src, dst), nullptr, 0xffffffff);
	m_context->OMSetDepthStencilState(getDepth(m_state.getDepthTest(), m_state.getDepthWrite()), 0);
	m_context->VSSetShader(m_vs[type].Get(), nullptr, 0);
	m_context->VSSetConstantBuffers(0, 1, m_vsConstants.GetAddressOf());
	m_context->PSSetShader(m_ps[stages].Get(), nullptr, 0);
	m_context->PSSetConstantBuffers(0, 1, m_psConstants.GetAddressOf());
	m_context->PSSetShaderResources(0, 3, views);
	m_context->PSSetSamplers(0, 3, samplers);
	m_context->IASetInputLayout(m_layout[type].Get());
	const UINT zero = 0;
	m_context->IASetVertexBuffers(0, 1, &buffer, &stride, &zero);
	
	static const D3D11_PRIMITIVE_TOPOLOGY topologies[] = {
		D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST,
		D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP,
		D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, // fans are converted
		D3D11_PRIMITIVE_TOPOLOGY_LINELIST,
		D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP,
	};
	m_context->IASetPrimitiveTopology(topologies[primitive]);
	
	return true;
}

UINT D3D11Renderer::stream(ComPtr<ID3D11Buffer> & buffer, UINT & size, UINT & pos, UINT bind,
                           const void * data, UINT bytes, UINT align) {
	
	UINT offset = (pos + align - 1) / align * align;
	D3D11_MAP mode = D3D11_MAP_WRITE_NO_OVERWRITE;
	if(!buffer || bytes > size) {
		size = std::max(bytes * 2, UINT(1024 * 1024));
		D3D11_BUFFER_DESC desc = { };
		desc.ByteWidth = size;
		desc.Usage = D3D11_USAGE_DYNAMIC;
		desc.BindFlags = bind;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		buffer.Reset();
		if(!check(m_device->CreateBuffer(&desc, nullptr, &buffer), "creating a stream buffer")) {
			size = 0;
			return 0;
		}
		mode = D3D11_MAP_WRITE_DISCARD, offset = 0;
	} else if(offset + bytes > size) {
		mode = D3D11_MAP_WRITE_DISCARD, offset = 0;
	}
	D3D11_MAPPED_SUBRESOURCE map;
	if(check(m_context->Map(buffer.Get(), 0, mode, 0, &map), "mapping a stream buffer")) {
		std::memcpy(static_cast<char *>(map.pData) + offset, data, bytes);
		m_context->Unmap(buffer.Get(), 0);
	}
	pos = offset + bytes;
	return offset;
}

void D3D11Renderer::draw(VertexType type, ID3D11Buffer * buffer, UINT stride, Primitive primitive,
                         size_t count, size_t offset) {
	
	if(primitive == TriangleFan) {
		m_fan.resize(count);
		for(size_t i = 0; i < count; i++) {
			m_fan[i] = static_cast<unsigned short>(i);
		}
		const std::vector<unsigned short> indices = m_fan;
		drawIndexed(type, buffer, stride, primitive, offset, indices.data(), indices.size());
		return;
	}
	
	if(count && prepare(type, stride, buffer, primitive)) {
		m_context->Draw(UINT(count), UINT(offset));
	}
	
}

void D3D11Renderer::drawIndexed(VertexType type, ID3D11Buffer * buffer, UINT stride, Primitive primitive,
                                size_t offset, const unsigned short * indices, size_t nindices) {
	
	if(primitive == TriangleFan) {
		m_fan.clear();
		for(size_t i = 2; i < nindices; i++) {
			m_fan.push_back(indices[0]);
			m_fan.push_back(indices[i - 1]);
			m_fan.push_back(indices[i]);
		}
		indices = m_fan.data();
		nindices = m_fan.size();
	}
	
	if(nindices == 0 || !prepare(type, stride, buffer, primitive)) {
		return;
	}
	
	const UINT start = stream(m_streamIndices, m_streamIndicesSize, m_streamIndicesPos, D3D11_BIND_INDEX_BUFFER,
	                          indices, UINT(nindices * sizeof(*indices)), sizeof(*indices));
	m_context->IASetIndexBuffer(m_streamIndices.Get(), DXGI_FORMAT_R16_UINT, 0);
	m_context->DrawIndexed(UINT(nindices), start / UINT(sizeof(*indices)), INT(offset));
	
}

void D3D11Renderer::drawIndexed(Primitive primitive, const TexturedVertex * vertices, size_t nvertices,
                                unsigned short * indices, size_t nindices) {
	
	if(nvertices == 0 || nindices == 0 || !m_device) {
		return;
	}
	
	const UINT stride = sizeof(TexturedVertex);
	const UINT start = stream(m_streamVertices, m_streamVerticesSize, m_streamVerticesPos, D3D11_BIND_VERTEX_BUFFER,
	                          vertices, UINT(nvertices * stride), stride);
	drawIndexed(VertexTL, m_streamVertices.Get(), stride, primitive, start / stride, indices, nindices);
	
}

// Snapshots

bool D3D11Renderer::getSnapshot(Image & image) {
	
	if(!m_color) {
		return false;
	}
	
	D3D11_TEXTURE2D_DESC desc;
	m_color->GetDesc(&desc);
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Texture2D> staging;
	if(!check(m_device->CreateTexture2D(&desc, nullptr, &staging), "creating a snapshot")) {
		return false;
	}
	m_context->CopyResource(staging.Get(), m_color.Get());
	
	D3D11_MAPPED_SUBRESOURCE map;
	if(!check(m_context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map), "reading a snapshot")) {
		return false;
	}
	image.create(desc.Width, desc.Height, Image::Format_R8G8B8);
	unsigned char * out = image.getData();
	for(UINT y = 0; y < desc.Height; y++) {
		const unsigned char * in = static_cast<const unsigned char *>(map.pData) + size_t(y) * map.RowPitch;
		for(UINT x = 0; x < desc.Width; x++, in += 4, out += 3) {
			out[0] = in[0], out[1] = in[1], out[2] = in[2];
		}
	}
	m_context->Unmap(staging.Get(), 0);
	
	return true;
}

bool D3D11Renderer::getSnapshot(Image & image, size_t width, size_t height) {
	
	Image fullsize;
	if(!getSnapshot(fullsize)) {
		return false;
	}
	image.resizeFrom(fullsize, width, height);
	
	return true;
}
