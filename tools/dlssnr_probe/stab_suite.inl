// --tstab: the post-DLSS stabilizer on real pictures with known motion.
//
// Included by harness.cpp after flow_suite.inl. Runs DLSS 5 NR plainly, then the
// stabilizer of Shaders/d3d11/ps_dlss_stabilize.hlsl in its two variants -- EFFECT
// filters only out - in, OUTPUT filters the output -- with two sources of motion:
// NVIDIA Optical Flow and the true motion. Also vectors given to the network as
// DLSSNR.MVec: Optical Flow's own, as the stabilizer turns them out, the cleaned ones
// DLSS Super Resolution gets (CDlssStabilizer::ForDlssSR), and the true motion. The
// shader detector measured here as a third source until it left the filter. Measures
// the shimmer (low-frequency frame-to-frame change, compensated by the true motion), how
// much of the network's effect survives, grain, and the deviation from plain DLSS
// overall, on edges and where a moving object was. Where an object moves, it also
// measures the object itself -- its shimmer, compensated by its own motion, and how
// much of the effect it keeps -- and the trail it leaves: what differs, where it was in
// the last eight frames, from the same run with no object at all.
//
// --tstabport runs the renderer's CDlssStabilizer, shaders embedded the way the
// filter embeds them, next to these passes on the same pictures and the same
// network output, and redraws every fifth picture once more: its rows must
// measure what the rows above them measure, and every redraw must show exactly
// what its picture showed. Then the network's own redraw (CheckNetworkRedraw): a picture
// it has seen given to it again, with the vectors it came with and with them stilled.

#include "DLSS/DlssStabilizer.h"

namespace temporal {

class CStabilizerPasses
{
public:
	struct Params {
		float minCurrent   = 0.25f;   // weight of the current frame where the history is trusted
		float tolerance    = 0.02f;
		float reprojection = 0.03f;
		bool  reset        = false;
		bool  outputMode   = false;
	};

	bool Init(ID3D11Device* dev, std::string& error);

	ID3D11VertexShader* VertexShader() const { return m_vs; }
	ID3D11InputLayout*  InputLayout() const { return m_layout; }
	ID3D11SamplerState* SamplerPoint() const { return m_point; }
	ID3D11SamplerState* SamplerLinear() const { return m_linear; }

	void FlowFrame(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* picture, ID3D11RenderTargetView* target,
	               UINT width, UINT height, float factor);
	void FlowMotion(ID3D11DeviceContext* ctx, const CDlssOpticalFlow& of, ID3D11RenderTargetView* motion,
	                ID3D11RenderTargetView* confidence, UINT width, UINT height);
	void Stabilize(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* current, ID3D11ShaderResourceView* network,
	               ID3D11ShaderResourceView* history, ID3D11ShaderResourceView* motion,
	               ID3D11ShaderResourceView* previous, ID3D11ShaderResourceView* confidence,
	               ID3D11RenderTargetView* historyOut, ID3D11RenderTargetView* colorOut,
	               UINT width, UINT height, const Params& p);

private:
	void Draw(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, std::initializer_list<ID3D11RenderTargetView*> targets,
	          UINT width, UINT height, std::initializer_list<ID3D11ShaderResourceView*> inputs,
	          const float* constants, size_t count);

	CComPtr<ID3D11VertexShader> m_vs;
	CComPtr<ID3D11InputLayout>  m_layout;
	CComPtr<ID3D11PixelShader>  m_ps[3];
	CComPtr<ID3D11SamplerState> m_point;
	CComPtr<ID3D11SamplerState> m_linear;
	CComPtr<ID3D11Buffer>       m_vb;
	CComPtr<ID3D11Buffer>       m_cb;
};

bool CStabilizerPasses::Init(ID3D11Device* dev, std::string& error)
{
	const wchar_t* psFile = L"..\\..\\Shaders\\d3d11\\ps_dlss_stabilize.hlsl";
	const wchar_t* vsFile = L"..\\..\\Shaders\\d3d11\\vs_simple.hlsl";

	CComPtr<ID3DBlob> code, errors;
	HRESULT hr = D3DCompileFromFile(vsFile, nullptr, nullptr, "main", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
	if (FAILED(hr) || FAILED(dev->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &m_vs))) {
		error = errors ? std::string((const char*)errors->GetBufferPointer(), errors->GetBufferSize()) : "vs_simple.hlsl";
		return false;
	}
	const D3D11_INPUT_ELEMENT_DESC layout[] = {
		{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0},
		{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}
	};
	if (FAILED(dev->CreateInputLayout(layout, (UINT)std::size(layout), code->GetBufferPointer(), code->GetBufferSize(), &m_layout))) {
		error = "CreateInputLayout failed";
		return false;
	}

	for (int pass = 0; pass < 3; pass++) {
		const char passText[2] = { char('0' + pass), 0 };
		const D3D_SHADER_MACRO defines[] = { { "PASS", passText }, { nullptr, nullptr } };
		code.Release();
		errors.Release();
		hr = D3DCompileFromFile(psFile, defines, nullptr, "main", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
		if (FAILED(hr)) {
			error = std::string("ps_dlss_stabilize.hlsl PASS ") + passText + ": "
				+ (errors ? std::string((const char*)errors->GetBufferPointer(), errors->GetBufferSize()) : "not found");
			return false;
		}
		if (FAILED(dev->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &m_ps[pass]))) {
			error = "CreatePixelShader failed";
			return false;
		}
	}

	// The renderer's samplers.
	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	dev->CreateSamplerState(&sd, &m_point);
	sd.Filter = D3D11_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT;
	dev->CreateSamplerState(&sd, &m_linear);

	// The renderer's quad (FillVertices, unrotated): survives back-face culling.
	const Vertex11 quad[4] = {
		{ -1, -1, 0, 0, 1 }, { -1, 1, 0, 0, 0 }, { 1, -1, 0, 1, 1 }, { 1, 1, 0, 1, 0 },
	};
	D3D11_BUFFER_DESC bd = { sizeof(quad), D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
	D3D11_SUBRESOURCE_DATA init = { quad, 0, 0 };
	dev->CreateBuffer(&bd, &init, &m_vb);
	D3D11_BUFFER_DESC cbd = { 64, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
	dev->CreateBuffer(&cbd, nullptr, &m_cb);
	if (!m_point || !m_linear || !m_vb || !m_cb) {
		error = "pipeline state objects";
		return false;
	}
	return true;
}

void CStabilizerPasses::Draw(ID3D11DeviceContext* ctx, ID3D11PixelShader* ps, std::initializer_list<ID3D11RenderTargetView*> targets,
                             UINT width, UINT height, std::initializer_list<ID3D11ShaderResourceView*> inputs,
                             const float* constants, size_t count)
{
	ID3D11RenderTargetView* rtvs[2] = {};
	const UINT numTargets = (UINT)std::min<size_t>(targets.size(), std::size(rtvs));
	std::copy_n(targets.begin(), numTargets, rtvs);
	ID3D11ShaderResourceView* srvs[6] = {};
	std::copy_n(inputs.begin(), std::min<size_t>(inputs.size(), std::size(srvs)), srvs);

	if (constants && count) {
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (SUCCEEDED(ctx->Map(m_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mr))) {
			float block[16] = {};
			std::copy_n(constants, std::min<size_t>(count, std::size(block)), block);
			memcpy(mr.pData, block, sizeof(block));
			ctx->Unmap(m_cb, 0);
		}
	}

	const D3D11_VIEWPORT vp = { 0, 0, (FLOAT)width, (FLOAT)height, 0, 1 };
	const UINT stride = sizeof(Vertex11), offset = 0;
	ID3D11Buffer* vb = m_vb;
	ID3D11Buffer* cb = m_cb;
	ID3D11SamplerState* samplers[2] = { m_point, m_linear };

	ctx->IASetInputLayout(m_layout);
	ctx->OMSetRenderTargets(numTargets, rtvs, nullptr);
	ctx->RSSetViewports(1, &vp);
	ctx->RSSetState(nullptr);
	ctx->OMSetBlendState(nullptr, nullptr, D3D11_DEFAULT_SAMPLE_MASK);
	ctx->VSSetShader(m_vs, nullptr, 0);
	ctx->PSSetShader(ps, nullptr, 0);
	ctx->PSSetShaderResources(0, (UINT)std::size(srvs), srvs);
	ctx->PSSetSamplers(0, 2, samplers);
	ctx->PSSetConstantBuffers(0, 1, &cb);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
	ctx->Draw(4, 0);

	ID3D11ShaderResourceView* noViews[6] = {};
	ctx->PSSetShaderResources(0, (UINT)std::size(noViews), noViews);
	ID3D11RenderTargetView* noTargets[2] = {};
	ctx->OMSetRenderTargets(2, noTargets, nullptr);
}

void CStabilizerPasses::FlowFrame(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* picture, ID3D11RenderTargetView* target,
                                  UINT width, UINT height, float factor)
{
	const float constants[4] = { factor, 0, 0, 0 };
	Draw(ctx, m_ps[0], { target }, width, height, { picture }, constants, std::size(constants));
}

void CStabilizerPasses::FlowMotion(ID3D11DeviceContext* ctx, const CDlssOpticalFlow& of, ID3D11RenderTargetView* motion,
                                   ID3D11RenderTargetView* confidence, UINT width, UINT height)
{
	const float constants[12] = {
		(float)width / of.Width(), (float)height / of.Height(), (float)of.GridSize(), 1.0f,   // consistency: 1 flow pixel
		(float)of.Width(), (float)of.Height(), 48.0f, 160.0f,                               // cost range
		of.Bidirectional() ? 1.0f : 0.0f, of.HasCost() ? 1.0f : 0.0f, 0, 0
	};
	Draw(ctx, m_ps[1], { motion, confidence }, width, height,
	     { of.ForwardFlow(), of.BackwardFlow(), of.ForwardCost() }, constants, std::size(constants));
}

void CStabilizerPasses::Stabilize(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* current, ID3D11ShaderResourceView* network,
                                  ID3D11ShaderResourceView* history, ID3D11ShaderResourceView* motion,
                                  ID3D11ShaderResourceView* previous, ID3D11ShaderResourceView* confidence,
                                  ID3D11RenderTargetView* historyOut, ID3D11RenderTargetView* colorOut,
                                  UINT width, UINT height, const Params& p)
{
	const float constants[8] = {
		p.minCurrent, p.tolerance, 0, p.reprojection,
		p.reset ? 1.0f : 0.0f, p.outputMode ? 1.0f : 0.0f, 0, 0
	};
	Draw(ctx, m_ps[2], { historyOut, colorOut }, width, height,
	     { current, network, history, motion, previous, confidence }, constants, std::size(constants));
}

struct StabSequence {
	const char* name;
	float vx, vy;      // background content motion, pixels per frame
	bool  object;      // a window of another picture moving over it
	float ux, uy;      // object motion
	int   cutAt;       // frame where the view jumps to another part of the picture, or -1
	int   reference;   // the sequence that is this one without the object, for the trail; -1: none
	bool  measureOnly; // left out of --tstabport
};

enum StabMotion { MotionNone, MotionFlow, MotionTruth, MotionTruthInverted };   // the last: does the network use the direction?

// What the network is given as DLSSNR.MVec.
enum StabVectors {
	VectorsNone,
	VectorsOwn,        // this row's motion: Optical Flow's as PASS 1 turns it out, or the true motion
	VectorsCleaned,    // DLSS Super Resolution's, from a motion-only CDlssStabilizer::ForDlssSR
	VectorsCleaned0,   // the same from a flow frame left unblurred, as the stabilizer's own is:
	                   // what the filter gives the network (CDlssStabilizer::ForDlssNR)
};

struct StabConfig {
	const char* name;
	int   motion;       // StabMotion
	bool  stabilize;
	bool  outputMode;
	int   vectors;      // StabVectors
	float minCurrent;
	bool  renderer;     // motion and stabilizing by the renderer's CDlssStabilizer
};

// Mean |cur - prev taken where the content came from| inside a rectangle.
static double RectWarpDiff(const std::vector<float>& cur, const std::vector<float>& prev, int w, int h,
                           const Rect& r, float dx, float dy)
{
	double sum = 0;
	long long n = 0;
	for (int y = std::max(r.y0, 0); y < std::min(r.y1, h); y++) {
		for (int x = std::max(r.x0, 0); x < std::min(r.x1, w); x++) {
			sum += std::abs(cur[(size_t)y * w + x] - SampleClamp(prev, w, h, x - dx, y - dy));
			n++;
		}
	}
	return n ? sum / n : 0;
}

// Bilinear RGBA window of a larger picture.
static void WindowRgba(const std::vector<float>& big, int BW, int BH, float ox, float oy, int W, int H, std::vector<float>& out)
{
	out.resize(4 * (size_t)W * H);
	for (int y = 0; y < H; y++) {
		const float fy = std::clamp(oy + y, 0.0f, (float)BH - 1.001f);
		const int y0 = (int)fy;
		const float ty = fy - y0;
		for (int x = 0; x < W; x++) {
			const float fx = std::clamp(ox + x, 0.0f, (float)BW - 1.001f);
			const int x0 = (int)fx;
			const float tx = fx - x0;
			const float* a = &big[4 * ((size_t)y0 * BW + x0)];
			const float* b = a + 4;
			const float* c = &big[4 * ((size_t)(y0 + 1) * BW + x0)];
			const float* d = c + 4;
			float* o = &out[4 * ((size_t)y * W + x)];
			for (int k = 0; k < 3; k++) {
				o[k] = (a[k] * (1 - tx) + b[k] * tx) * (1 - ty) + (c[k] * (1 - tx) + d[k] * tx) * ty;
			}
			o[3] = 1.0f;
		}
	}
}

// Every texel of an RGBA16F texture, through a staging copy of the same size.
static bool ReadBytes(ID3D11DeviceContext* ctx, ID3D11Texture2D* stage, ID3D11Texture2D* tex, std::vector<BYTE>& out)
{
	ctx->CopyResource(stage, tex);
	D3D11_TEXTURE2D_DESC desc = {};
	stage->GetDesc(&desc);
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
		return false;
	}
	const size_t rowBytes = 8 * (size_t)desc.Width;
	out.resize(rowBytes * desc.Height);
	for (UINT y = 0; y < desc.Height; y++) {
		memcpy(&out[rowBytes * y], (const BYTE*)mr.pData + (size_t)mr.RowPitch * y, rowBytes);
	}
	ctx->Unmap(stage, 0);
	return true;
}

// PASS 0 of ps_dlss_stabilize.hlsl against the same box on the CPU: the flow frame at a
// whole factor and at 1.5, the slider's 2/3, where each working pixel counts for the part
// of the flow pixel it covers. On a picture of odd size and random colours, every flow
// pixel within one step of R8.
static void CheckFlowFrame(ID3D11Device* dev, ID3D11DeviceContext* ctx, CStabilizerPasses& passes)
{
	const int W = 97, H = 61;
	std::vector<float> rgba(4 * (size_t)W * H);
	uint32_t seed = 20261121u;
	for (size_t i = 0; i < rgba.size(); i++) {
		seed = seed * 1664525u + 1013904223u;
		rgba[i] = (i % 4 == 3) ? 1.0f : (float)(seed >> 8) / 16777216.0f;
	}
	std::vector<HALF> half(rgba.size());
	DirectX::PackedVector::XMConvertFloatToHalfStream(half.data(), sizeof(HALF), rgba.data(), sizeof(float), rgba.size());
	DirectX::PackedVector::XMConvertHalfToFloatStream(rgba.data(), sizeof(float), half.data(), sizeof(HALF), half.size());

	Target picture;
	bool ok = MakeTarget(dev, W, H, false, picture, DXGI_FORMAT_R16G16B16A16_FLOAT);
	Check(ok, "flow frame check: picture");
	if (!ok) {
		return;
	}
	ctx->UpdateSubresource(picture.tex, 0, nullptr, half.data(), 4 * sizeof(HALF) * W, 0);

	for (const float factor : { 2.0f, 1.5f }) {
		const UINT fw = (UINT)std::floor(W / factor), fh = (UINT)std::floor(H / factor);
		Target frame;
		CComPtr<ID3D11Texture2D> stage;
		D3D11_TEXTURE2D_DESC sd = {};
		ok = MakeTarget(dev, fw, fh, false, frame, DXGI_FORMAT_R8_UNORM);
		if (ok) {
			frame.tex->GetDesc(&sd);
			sd.Usage = D3D11_USAGE_STAGING;
			sd.BindFlags = 0;
			sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			ok = SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &stage));
		}
		Check(ok, "flow frame check: targets");
		if (!ok) {
			return;
		}
		passes.FlowFrame(ctx, picture.srv, frame.rtv, fw, fh, factor);
		ctx->CopyResource(stage, frame.tex);
		D3D11_MAPPED_SUBRESOURCE mr = {};
		if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
			Check(false, "flow frame check: read back");
			return;
		}
		int largest = 0;
		for (UINT y = 0; y < fh; y++) {
			for (UINT x = 0; x < fw; x++) {
				const double loX = x * (double)factor, hiX = loX + factor;
				const double loY = y * (double)factor, hiY = loY + factor;
				double c[3] = {};
				for (int sy = (int)std::floor(loY); sy < (int)std::ceil(hiY); sy++) {
					const double wy = std::min(hiY, sy + 1.0) - std::max(loY, (double)sy);
					for (int sx = (int)std::floor(loX); sx < (int)std::ceil(hiX); sx++) {
						const double wx = std::min(hiX, sx + 1.0) - std::max(loX, (double)sx);
						const float* p = &rgba[4 * ((size_t)std::min(sy, H - 1) * W + std::min(sx, W - 1))];
						for (int k = 0; k < 3; k++) {
							c[k] += wx * wy * p[k];
						}
					}
				}
				const double area = factor * (double)factor;
				const double luma = 0.2126 * std::clamp(c[0] / area, 0.0, 1.0) + 0.7152 * std::clamp(c[1] / area, 0.0, 1.0)
					+ 0.0722 * std::clamp(c[2] / area, 0.0, 1.0);
				const int expected = (int)std::lround(luma * 255.0);
				const int got = ((const BYTE*)mr.pData)[(size_t)mr.RowPitch * y + x];
				largest = std::max(largest, std::abs(got - expected));
			}
		}
		ctx->Unmap(stage, 0);
		Out("  flow frame at %g working pixels per flow pixel, %ux%u from %dx%d: largest difference from the CPU %d of 255\n",
		    factor, fw, fh, W, H, largest);
		Check(largest <= 1, factor == 1.5f ? "flow frame at 2/3 against the CPU" : "flow frame at a whole factor against the CPU");
	}
}

// A field of vectors (RG16F, W x H) as the bits it holds.
static bool ReadVectorBits(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, std::vector<uint32_t>& out)
{
	out.clear();
	if (!tex) {
		return false;
	}
	D3D11_TEXTURE2D_DESC desc = {};
	tex->GetDesc(&desc);
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.MiscFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	CComPtr<ID3D11Texture2D> stage;
	D3D11_MAPPED_SUBRESOURCE mr = {};
	if (FAILED(dev->CreateTexture2D(&desc, nullptr, &stage))) {
		return false;
	}
	ctx->CopyResource(stage, tex);
	if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &mr))) {
		return false;
	}
	out.resize((size_t)desc.Width * desc.Height);
	for (UINT y = 0; y < desc.Height; y++) {
		memcpy(&out[(size_t)y * desc.Width], (const BYTE*)mr.pData + (size_t)y * mr.RowPitch, 4 * (size_t)desc.Width);
	}
	ctx->Unmap(stage, 0);
	return true;
}

// The network run once more on a picture it has seen, as every redraw of the renderer does
// (the statistics, a window sized, a setting changed on a pause): its history is that picture
// by then, and the vectors that brought it the picture before fetch it from one motion too
// far. On a pan, every fourth picture evaluated twice, the second time with its vectors as
// they were, with them stilled (CMotionStage::Still, what DlssNRPass gives) and with none:
// how far the second output is from the first, beside the network's whole effect. And the
// stage's own part: zeros where they were stilled, the same vectors to the bit after.
static void CheckNetworkRedraw(ID3D11Device* dev, ID3D11DeviceContext* ctx, CDlssNR& dlss, CStabilizerPasses& passes,
                               const std::vector<float>& background, int BW, int BH, const CDlssNR::Params& params,
                               Tex2D_t& texIn, Tex2D_t& texOut, ID3D11Texture2D* stage)
{
	const int W = (int)texIn.desc.Width, H = (int)texIn.desc.Height;
	enum { Own, Stilled, None, Ways };
	CMotionStage motion;
	CMotionStage::Output out;
	out.kind = CMotionStage::Kind::Cleaned;
	out.width = W;
	out.height = H;
	if (FAILED(motion.Create(dev, ctx, W, H, passes.InputLayout(), passes.VertexShader(), passes.SamplerPoint(),
	                         passes.SamplerLinear(), CDlssStabilizer::ForDlssNR(0)))
	    || !motion.HasFlow() || FAILED(motion.Want(0, out))) {
		Check(false, "the network's redraw: Optical Flow");
		return;
	}
	CMotionStage::Work work;
	work.bClean = true;
	CDlssNR::Guides guides;
	guides.pMVec = motion.SlotTexture(0);

	Out("\nThe network run again on a picture it has seen, every fourth of a pan: mean |Y - Y(the first time)| beside its whole\n");
	Out("effect, |Y - Y(input)|, with the picture's own vectors, with them stilled as the renderer gives them, and with none.\n");
	Out("  %-22s %12s %12s %12s %12s\n", "pan, px/frame", "effect", "own vectors", "stilled", "none");
	const float pans[][2] = { { 3.0f, 1.0f }, { 12.0f, 4.0f } };
	bool bZeros = true, bSame = true;
	for (const auto& pan : pans) {
		double effect = 0, apart[Ways] = {};
		int redraws = 0;
		bool bRan = true;
		for (int way = 0; way < Ways && bRan; way++) {
			motion.Reset();
			dlss.ReleaseFeature();
			bRan = dlss.SetGuides(guides) && dlss.CreateFeature(texIn.pTexture, texOut.pTexture, W, H, params);
			dlss.RequestReset();
			std::vector<float> rgba, yIn, yFirst, yAgain;
			std::vector<HALF> half(4 * (size_t)W * H);
			redraws = 0;
			for (int t = 0; t < 24 && bRan; t++) {
				WindowRgba(background, BW, BH, 400.0f - pan[0] * t, 200.0f - pan[1] * t, W, H, rgba);
				Rng r(0xC0FFEEu + (uint32_t)t * 7919u);
				for (size_t i = 0; i < rgba.size(); i += 4) {
					const float n = r.Gauss() * (1.2f / 255);
					for (int k = 0; k < 3; k++) {
						rgba[i + k] = std::round(std::clamp(rgba[i + k] + n, 0.0f, 1.0f) * 255) / 255;
					}
				}
				DirectX::PackedVector::XMConvertFloatToHalfStream(half.data(), sizeof(HALF), rgba.data(), sizeof(float), rgba.size());
				ctx->UpdateSubresource(texIn.pTexture, 0, nullptr, half.data(), 4 * sizeof(HALF) * W, 0);
				motion.Measure(ctx, texIn.pShaderResource, work);
				motion.Vectors(ctx, 0, out);
				bRan = dlss.Evaluate(params);
				if (!bRan || t < 11 || t % 4 != 3) {
					continue;
				}
				ctx->CopyResource(stage, texOut.pTexture);
				bRan = ReadLumaHalf(ctx, stage, W, H, yFirst);
				std::vector<uint32_t> before, stilled, after;
				if (way == Stilled) {
					bRan = bRan && ReadVectorBits(dev, ctx, motion.SlotTexture(0), before);
					motion.Still(ctx, 0);
					bRan = bRan && ReadVectorBits(dev, ctx, motion.SlotTexture(0), stilled);
				} else if (way == None) {
					dlss.SetGuides(CDlssNR::Guides{});
				}
				bRan = bRan && dlss.Evaluate(params);
				ctx->CopyResource(stage, texOut.pTexture);
				bRan = bRan && ReadLumaHalf(ctx, stage, W, H, yAgain);
				if (way == Stilled) {
					bRan = bRan && ReadVectorBits(dev, ctx, motion.Vectors(ctx, 0, out), after);
					bZeros = bZeros && std::all_of(stilled.begin(), stilled.end(), [](uint32_t v) { return v == 0; });
					bSame = bSame && before == after && before != stilled;
				} else if (way == None) {
					dlss.SetGuides(guides);
				}
				if (!bRan) {
					continue;
				}
				double d = 0;
				for (size_t p = 0; p < yFirst.size(); p++) {
					d += std::abs(yAgain[p] - yFirst[p]);
				}
				apart[way] += d / yFirst.size();
				redraws++;
				if (way == Own) {
					LumaHalfFromFloat(rgba, W, H, yIn);
					double e = 0;
					for (size_t p = 0; p < yFirst.size(); p++) {
						e += std::abs(yFirst[p] - yIn[p]);
					}
					effect += e / yFirst.size();
				}
			}
			apart[way] /= std::max(redraws, 1);
			effect /= way == Own ? std::max(redraws, 1) : 1;
		}
		Check(bRan && redraws, "the network's redraw: evaluated");
		char name[32];
		snprintf(name, sizeof(name), "(%g, %g)", pan[0], pan[1]);
		Out("  %-22s %12.5f %12.5f %12.5f %12.5f\n", name, effect, apart[Own], apart[Stilled], apart[None]);
		Check(apart[Stilled] < apart[Own], "the network's redraw: nearer its picture with the vectors stilled");
	}
	Check(bZeros, "the network's redraw: the stilled vectors are zero");
	Check(bSame, "the network's redraw: and the same to the bit when asked for again");
	dlss.SetGuides(CDlssNR::Guides{});
	dlss.ReleaseFeature();
}

static int RunStab(ID3D11Device* dev, ID3D11DeviceContext* ctx, CDlssNR& dlss, const wchar_t* imagePath, int frames, bool strong, bool port)
{
	const int W = 1920, H = 1080, BW = 2400, BH = 1350;
	const int w2 = W / 2, h2 = H / 2, w4 = W / 4, h4 = H / 4;
	const int warm = 16;
	const int OW = 480, OH = 320;
	const float originX = 400, originY = 240;      // leaves room for 72 frames of the fastest pan
	const float cutX = 60, cutY = 30;
	frames = std::max(frames, warm + 24);

	// T4 and T6 are T1 and T2 with an object over them: the same background, the same
	// noise, so that what differs behind the object is its trail.
	static const StabSequence seqs[] = {
		{ "T1 still picture, grain and 8x8 block noise",           0.0f, 0.0f, false,  0.0f, 0.0f, -1, -1, false },
		{ "T2 slow pan (0.5, 0.2) px/frame",                        0.5f, 0.2f, false,  0.0f, 0.0f, -1, -1, false },
		{ "T3 pan (3, 1) px/frame",                                 3.0f, 1.0f, false,  0.0f, 0.0f, -1, -1, false },
		{ "T4 object moving (4, 1) px/frame over a still picture",  0.0f, 0.0f, true,   4.0f, 1.0f, -1,  0, false },
		{ "T5 cut to another part of the picture at frame 40",      0.0f, 0.0f, false,  0.0f, 0.0f, 40, -1, false },
		{ "T6 object moving (12, 4) px/frame over the slow pan",    0.5f, 0.2f, true,  12.0f, 4.0f, -1,  1, true  },
	};
	static const StabConfig measureCfgs[] = {
		{ "plain",                  MotionNone,     false, false, VectorsNone,     1.0f,  false },
		{ "effect, optical flow",   MotionFlow,     true,  false, VectorsNone,     0.25f, false },
		{ "effect, true motion",    MotionTruth,    true,  false, VectorsNone,     0.25f, false },
		{ "output, optical flow",   MotionFlow,     true,  true,  VectorsNone,     0.25f, false },
		{ "MVec from flow",         MotionFlow,     false, false, VectorsOwn,      1.0f,  false },
		{ "MVec + effect, flow",    MotionFlow,     true,  false, VectorsOwn,      0.25f, false },
		{ "MVec cleaned",           MotionNone,     false, false, VectorsCleaned,  1.0f,  false },
		{ "MVec cleaned + effect",  MotionFlow,     true,  false, VectorsCleaned,  0.25f, false },
		{ "filter now",             MotionFlow,     true,  false, VectorsCleaned0, 0.25f, false },
		{ "filter, stabilizer 50",  MotionFlow,     true,  false, VectorsCleaned0, 0.625f, false },
		{ "MVec true motion",       MotionTruth,    false, false, VectorsOwn,      1.0f,  false },
		{ "MVec true, inverted",    MotionTruthInverted, false, false, VectorsOwn, 1.0f,  false },
	};
	// The renderer's class against these passes: alone, as with no vectors, and as the
	// filter runs it, giving the network its cleaned vectors.
	static const StabConfig portCfgs[] = {
		{ "plain",                  MotionNone,     false, false, VectorsNone,     1.0f,  false },
		{ "effect, optical flow",   MotionFlow,     true,  false, VectorsNone,     0.25f, false },
		{ "  renderer class",       MotionFlow,     true,  false, VectorsNone,     0.25f, true  },
		{ "filter now",             MotionFlow,     true,  false, VectorsCleaned0, 0.25f, false },
		{ "  renderer class",       MotionFlow,     true,  false, VectorsOwn,      0.25f, true  },
	};
	const StabConfig* const cfgs = port ? portCfgs : measureCfgs;
	const size_t cfgCount = port ? std::size(portCfgs) : std::size(measureCfgs);

	Head("Temporal suite: post-DLSS stabilizer on real pictures");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	int rc = 0;
	{
		CComPtr<IWICImagingFactory> factory;
		Check(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))), "WIC factory");
		std::vector<float> background, objectPicture;
		std::string error;
		// The object is a Windows wallpaper the desktop had and the HTPC has not; there it
		// is the background picture itself, whole and smaller.
		const wchar_t* objectPath = L"C:\\Windows\\Web\\Wallpaper\\Spotlight\\img14.jpg";
		if (GetFileAttributesW(objectPath) == INVALID_FILE_ATTRIBUTES) {
			objectPath = imagePath;
		}
		const bool picturesOk = factory
			&& LoadPicture(factory, imagePath, BW, BH, background, error)
			&& LoadPicture(factory, objectPath, 960, 540, objectPicture, error);
		Check(picturesOk, "pictures decoded");
		if (!picturesOk) {
			printf("  %s\n", error.c_str());
			rc = 1;
		}

		CStabilizerPasses passes;
		CDlssOpticalFlow flow;
		CDlssStabilizer stabilizer;
		CDlssStabilizer cleaned;   // DLSS Super Resolution's vectors, given to the network
		std::vector<BYTE> shownBytes, redrawBytes;
		Tex2D_t texIn, texOut, motionTex;
		Target confTex, history[2], finalTex, prevInput;
		CComPtr<ID3D11RenderTargetView> motionTarget;
		CComPtr<ID3D11Texture2D> stage;

		if (!rc) {
			const bool passesOk = passes.Init(dev, error);
			Check(passesOk, "stabilizer shaders compiled");
			if (!passesOk) {
				printf("  %s\n", error.c_str());
				rc = 1;
			}
		}
		if (!rc) {
			CDlssOpticalFlow::Options options;   // grid 4, medium, both directions, cost
			const bool texturesOk = MakeSharedPair(dev, texIn, texOut, W, H)
				&& SUCCEEDED(motionTex.CheckCreate(dev, DXGI_FORMAT_R16G16_FLOAT, W, H, Tex2D_DefaultShaderRTargetUAVShared))
				&& SUCCEEDED(dev->CreateRenderTargetView(motionTex.pTexture, nullptr, &motionTarget))
				&& MakeTarget(dev, W, H, false, confTex, DXGI_FORMAT_R8_UNORM)
				&& MakeTarget(dev, W, H, false, history[0], DXGI_FORMAT_R16G16B16A16_FLOAT)
				&& MakeTarget(dev, W, H, false, history[1], DXGI_FORMAT_R16G16B16A16_FLOAT)
				&& MakeTarget(dev, W, H, false, finalTex, DXGI_FORMAT_R16G16B16A16_FLOAT)
				&& MakeTarget(dev, W, H, false, prevInput, DXGI_FORMAT_R16G16B16A16_FLOAT);
			Check(texturesOk, "textures");
			const bool flowOk = flow.Init(dev, ctx, w2, h2, options);
			Check(flowOk, "Optical Flow at 960x540, grid 4");
			if (!flowOk) {
				printf("  %S\n", flow.GetStatusLine().c_str());
			}
			if (texturesOk) {
				D3D11_TEXTURE2D_DESC sd = texOut.desc;
				sd.Usage = D3D11_USAGE_STAGING;
				sd.BindFlags = 0;
				sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				sd.MiscFlags = 0;
				dev->CreateTexture2D(&sd, nullptr, &stage);
			}
			if (!texturesOk || !flowOk || !stage) {
				rc = 1;
			}
		}

		if (!rc) {
			CDlssNR::Params params;
			params.iStyle = 0;
			params.iPreset = 0;
			params.fIntensity = 1.50f;
			params.fLocalTone = strong ? 1.0f : 0.30f;
			params.fLocalStructure = strong ? 1.0f : 0.50f;
			params.fSkinStructure = 0.90f;
			params.bUseAutoMask = true;
			params.bNoHistory = false;

			const char* const reportName = port ? "temporal_results_stabport.txt" : "temporal_results_stab.txt";
			g_report = fopen(reportName, "w");
			Out("\nPost-DLSS stabilizer on %S (1920x1080 windows) -- %d frames per run, first %d skipped, %s strengths.\n",
			    imagePath, frames, warm, strong ? "strong (tone 1.00, structure 1.00)" : "default (tone 0.30, structure 0.50)");
			if (port) {
				Out("Port check: each \"renderer class\" row runs CDlssStabilizer (embedded shaders, its own Optical Flow,\n");
				Out("strength 1.0) on the network output of the row above it, and steadies every 5th picture twice.\n");
				CheckFlowFrame(dev, ctx, passes);
			}
			Out("Grain 1.2/255 and 8x8 block offsets of up to 1.5/255 per frame. Stabilizer: current-frame weight 0.25 where trusted,\n");
			Out("history clamped to the 3x3 neighbourhood +-0.02. Optical Flow at 960x540, grid 4, medium, both directions.\n");
			Out("LF flick = frame-to-frame change of blurred luma (sigma ~8 px), compensated by the true motion; the moving object's\n");
			Out("sweep and the cut are left out. effect = mean |Y - Y(input)|, of plain = its share of plain DLSS. grain = mean\n");
			Out("|Y - blurred Y|. dev = mean |Y - Y(plain)| at 1/4 resolution: overall, weighted by local contrast, and in the\n");
			Out("band the moving object sweeps.\n");
			if (!port) {
				Out("On the object, its inside 24 px in from its edges: obj flick = the LF flick there, compensated by the\n");
				Out("object's own motion, against the input's; obj effect = mean |Y - Y(input)| there, against plain DLSS's. trail =\n");
				Out("mean |Y - Y(the same row, no object)| at 1/4 resolution where the object was in the last 8 frames and is no\n");
				Out("longer, x1000.\n");
			}

			std::vector<float> rgba(4 * (size_t)W * H), window, yIn, yOut, bIn, bOut, bInPrev, bOutPrev;
			std::vector<HALF> half(rgba.size());
			std::vector<HALF> motionHalf(2 * (size_t)W * H);
			std::vector<float> motionFloat(2 * (size_t)W * H);
			std::vector<uint8_t> confBytes((size_t)W * H);
			std::vector<float> lowres((size_t)w4 * h4);

			// Each row's output at 1/4 resolution, per measured frame, of the sequences
			// another is measured against, in 1/65535 of luma.
			std::vector<std::vector<std::vector<std::vector<uint16_t>>>> noObject(std::size(seqs));
			for (size_t si = 0; si < std::size(seqs); si++) {
				const StabSequence& s = seqs[si];
				if (port && s.measureOnly) {
					continue;
				}
				const bool referenced = !port && std::any_of(std::begin(seqs), std::end(seqs),
					[si](const StabSequence& o) { return o.reference == (int)si; });
				if (referenced) {
					noObject[si].resize(cfgCount);
				}
				std::vector<float> reference;   // plain DLSS at 1/4 resolution, per measured frame
				double inputFlicker = 0, plainEffect = 0, inputObjFlick = 0, plainObjEffect = 0;
				int inputCount = 0, inputObjCount = 0;
				struct ObjectRow { const char* name; double flick, effect, trail; };
				std::vector<ObjectRow> objectRows;
				// Where the object is at a frame, source pixels.
				const auto objectAt = [&](int tt) {
					const float px = 300 + s.ux * std::max(tt, 0), py = 300 + s.uy * std::max(tt, 0);
					return Rect{ (int)std::floor(px), (int)std::floor(py), (int)std::ceil(px) + OW, (int)std::ceil(py) + OH };
				};

				Out("\n%s\n", s.name);
				Out("  %-22s %9s %7s %9s %8s %8s %9s %9s %9s\n",
				    "config", "LF flick", "ratio", "effect", "of plain", "grain", "dev all", "dev edge", "dev band");

				for (size_t ci = 0; ci < cfgCount; ci++) {
					const StabConfig& c = cfgs[ci];
					const bool isPlain = (ci == 0);
					dlss.ReleaseFeature();
					dlss.SetGuides(CDlssNR::Guides{});   // before the class's vectors go away
					stabilizer.Release();
					cleaned.Release();
					if (c.renderer) {
						// As the filter makes it: the network's vectors cleaned, its own motion raw.
						if (FAILED(stabilizer.Create(dev, ctx, W, H, passes.InputLayout(), passes.VertexShader(),
						                             passes.SamplerPoint(), passes.SamplerLinear(), false, CDlssStabilizer::ForDlssNR(0)))
						    || !stabilizer.HasFlow()) {
							Out("  %-22s could not start the renderer class: %S\n", c.name, stabilizer.GetStatusLine().c_str());
							g_failures++;
							continue;
						}
					}
					if (c.vectors == VectorsCleaned || c.vectors == VectorsCleaned0) {
						const CDlssStabilizer::FlowSettings settings = (c.vectors == VectorsCleaned0)
							? CDlssStabilizer::ForDlssNR(0) : CDlssStabilizer::ForDlssSR();
						if (FAILED(cleaned.Create(dev, ctx, W, H, passes.InputLayout(), passes.VertexShader(),
						                          passes.SamplerPoint(), passes.SamplerLinear(), true, settings))
						    || !cleaned.HasFlow()) {
							Out("  %-22s could not start the cleaned vectors: %S\n", c.name, cleaned.GetStatusLine().c_str());
							g_failures++;
							continue;
						}
					}
					CDlssNR::Guides g;
					if (c.vectors == VectorsOwn) {
						g.pMVec = c.renderer ? stabilizer.GetMotionVectors() : motionTex.pTexture.p;
					} else if (c.vectors == VectorsCleaned || c.vectors == VectorsCleaned0) {
						g.pMVec = cleaned.GetMotionVectors();   // made shareable, as the network's guides must be
					}
					if (!dlss.SetGuides(g) || !dlss.CreateFeature(texIn.pTexture, texOut.pTexture, W, H, params)) {
						Out("  %-22s could not set up: %S\n", c.name, dlss.GetStatusLine().c_str());
						g_failures++;
						continue;
					}
					dlss.RequestReset();
					flow.Reset();

					double flick = 0, effect = 0, grain = 0, devAll = 0, devEdge = 0, devBand = 0;
					double objFlick = 0, objEffect = 0, trail = 0;
					int count = 0, flickCount = 0, bandCount = 0, failed = 0, redraws = 0, redrawsDiffering = 0;
					int objFlickCount = 0, objCount = 0, trailCount = 0;
					int historyIndex = 0;
					bool historyValid = false;

					for (int t = 0; t < frames; t++) {
						// The frame: a window of the background, maybe an object over it, then noise.
						const bool afterCut = s.cutAt >= 0 && t >= s.cutAt;
						const float ox = (afterCut ? cutX : originX) - s.vx * t;
						const float oy = (afterCut ? cutY : originY) - s.vy * t;
						WindowRgba(background, BW, BH, ox, oy, W, H, rgba);
						Rect objNow = { 0, 0, 0, 0 }, objPrev = { 0, 0, 0, 0 };
						if (s.object) {
							const float px = 300 + s.ux * t, py = 300 + s.uy * t;
							const float qx = 300 + s.ux * std::max(t - 1, 0), qy = 300 + s.uy * std::max(t - 1, 0);
							objNow = { (int)std::floor(px), (int)std::floor(py), (int)std::ceil(px) + OW, (int)std::ceil(py) + OH };
							objPrev = { (int)std::floor(qx), (int)std::floor(qy), (int)std::ceil(qx) + OW, (int)std::ceil(qy) + OH };
							for (int y = std::max(objNow.y0, 0); y < std::min(objNow.y1, H); y++) {
								for (int x = std::max(objNow.x0, 0); x < std::min(objNow.x1, W); x++) {
									const float lx = x - px, ly = y - py;
									if (lx < 0 || ly < 0 || lx >= OW - 1 || ly >= OH - 1) {
										continue;
									}
									const int x0 = (int)lx, y0 = (int)ly;
									const float tx = lx - x0, ty = ly - y0;
									const float* a = &objectPicture[4 * ((size_t)(y0 + 110) * 960 + x0 + 240)];
									const float* b = a + 4;
									const float* cc = &objectPicture[4 * ((size_t)(y0 + 111) * 960 + x0 + 240)];
									const float* d = cc + 4;
									float* o = &rgba[4 * ((size_t)y * W + x)];
									for (int k = 0; k < 3; k++) {
										o[k] = (a[k] * (1 - tx) + b[k] * tx) * (1 - ty) + (cc[k] * (1 - tx) + d[k] * tx) * ty;
									}
								}
							}
						}
						{
							Rng r(0xC0FFEEu + (uint32_t)t * 7919u);
							const int bw = (W + 7) / 8;
							std::vector<float> blockDc((size_t)bw * ((H + 7) / 8));
							for (float& v : blockDc) {
								v = (r.Uniform() * 2 - 1) * (1.5f / 255);
							}
							for (int y = 0; y < H; y++) {
								for (int x = 0; x < W; x++) {
									const float n = blockDc[(size_t)(y / 8) * bw + x / 8] + r.Gauss() * (1.2f / 255);
									float* o = &rgba[4 * ((size_t)y * W + x)];
									for (int k = 0; k < 3; k++) {
										o[k] = std::round(std::clamp(o[k] + n, 0.0f, 1.0f) * 255) / 255;
									}
								}
							}
						}
						DirectX::PackedVector::XMConvertFloatToHalfStream(half.data(), sizeof(HALF), rgba.data(), sizeof(float), rgba.size());
						ctx->UpdateSubresource(texIn.pTexture, 0, nullptr, half.data(), 4 * sizeof(HALF) * W, 0);

						// Motion.
						bool haveMotion = false;
						if (c.renderer) {
							stabilizer.PrepareMotion(ctx, texIn.pShaderResource);
						} else if (c.motion == MotionFlow) {
							passes.FlowFrame(ctx, texIn.pShaderResource, flow.FrameTarget(), w2, h2, 2);
							haveMotion = flow.Execute();
							if (haveMotion) {
								passes.FlowMotion(ctx, flow, motionTarget, confTex.rtv, W, H);
							}
						} else if (c.motion == MotionTruth || c.motion == MotionTruthInverted) {
							const float sign = (c.motion == MotionTruthInverted) ? -1.0f : 1.0f;
							const bool cutNow = s.cutAt >= 0 && t == s.cutAt;
							const Rect band = Expand(Union(objPrev, objNow), 2, W, H);
							for (int y = 0; y < H; y++) {
								for (int x = 0; x < W; x++) {
									const size_t i = (size_t)y * W + x;
									const bool inObject = s.object && Inside(objNow, x, y);
									motionFloat[2 * i]     = sign * (inObject ? -s.ux : -s.vx);
									motionFloat[2 * i + 1] = sign * (inObject ? -s.uy : -s.vy);
									bool trusted = !cutNow && t > 0;
									if (s.object && Inside(band, x, y)) {
										// Uncovered background, and the object's own edges.
										const Rect inner = { objNow.x0 + 2, objNow.y0 + 2, objNow.x1 - 2, objNow.y1 - 2 };
										trusted = trusted && Inside(inner, x, y);
									}
									confBytes[i] = trusted ? 255 : 0;
								}
							}
							DirectX::PackedVector::XMConvertFloatToHalfStream(motionHalf.data(), sizeof(HALF), motionFloat.data(), sizeof(float), motionFloat.size());
							ctx->UpdateSubresource(motionTex.pTexture, 0, nullptr, motionHalf.data(), 2 * sizeof(HALF) * W, 0);
							ctx->UpdateSubresource(confTex.tex, 0, nullptr, confBytes.data(), W, 0);
							haveMotion = true;
						}
						if (c.vectors == VectorsOwn && !c.renderer && !haveMotion) {
							const FLOAT zero[4] = { 0, 0, 0, 0 };
							ctx->ClearRenderTargetView(motionTarget, zero);
						}
						if (c.vectors == VectorsCleaned || c.vectors == VectorsCleaned0) {
							cleaned.PrepareMotion(ctx, texIn.pShaderResource);
						}

						if (!dlss.Evaluate(params)) {
							if (++failed <= 2) {
								Out("  %-22s frame %d: Evaluate failed -- %S\n", c.name, t, dlss.GetStatusLine().c_str());
							}
							continue;
						}

						ID3D11Texture2D* shown = texOut.pTexture;
						if (c.stabilize && c.renderer) {
							stabilizer.Stabilize(ctx, texIn.pShaderResource, texOut.pShaderResource, 1.0f, true);
							shown = stabilizer.GetResult()->pTexture;
							if (t % 5 == 3) {
								// A redraw of this picture: the same result, and the history left
								// where it was -- the pictures after it are measured too.
								const bool readOk = ReadBytes(ctx, stage, shown, shownBytes);
								stabilizer.Stabilize(ctx, texIn.pShaderResource, texOut.pShaderResource, 1.0f, false);
								redraws++;
								if (!readOk || !ReadBytes(ctx, stage, shown, redrawBytes) || shownBytes != redrawBytes) {
									redrawsDiffering++;
								}
							}
						} else if (c.stabilize) {
							CStabilizerPasses::Params sp;
							sp.minCurrent = c.minCurrent;
							sp.tolerance = 0.02f;
							sp.reprojection = (c.motion == MotionFlow) ? 0.03f : 0.0f;
							sp.outputMode = c.outputMode;
							sp.reset = !historyValid || !haveMotion;
							const Target& read = history[historyIndex];
							const Target& write = history[1 - historyIndex];
							passes.Stabilize(ctx, texIn.pShaderResource, texOut.pShaderResource, read.srv, motionTex.pShaderResource,
							                 prevInput.srv, confTex.srv, write.rtv, finalTex.rtv, W, H, sp);
							historyIndex = 1 - historyIndex;
							historyValid = true;
							ctx->CopyResource(prevInput.tex, texIn.pTexture);
							shown = finalTex.tex;
						}

						ctx->CopyResource(stage, shown);
						if (!ReadLumaHalf(ctx, stage, W, H, yOut)) {
							failed++;
							continue;
						}
						LumaHalfFromFloat(rgba, W, H, yIn);
						Blur(yOut, w2, h2, 4, bOut);
						if (isPlain) {
							Blur(yIn, w2, h2, 4, bIn);
						}

						if (t >= warm) {
							const bool skipFlicker = s.cutAt >= 0 && (t == s.cutAt || t == s.cutAt + 1);
							const Rect sweepHalf = s.object ? Expand(Scale(Union(objPrev, objNow), 2), 24, w2, h2) : Rect{ 0, 0, 0, 0 };
							if (!skipFlicker && !bOutPrev.empty()) {
								flick += s.object ? OutsideDiff(bOut, bOutPrev, w2, h2, sweepHalf, 24)
								                  : WarpDiff(bOut, bOutPrev, w2, h2, s.vx / 2, s.vy / 2, 24, 0, w2);
								if (isPlain && !bInPrev.empty()) {
									inputFlicker += s.object ? OutsideDiff(bIn, bInPrev, w2, h2, sweepHalf, 24)
									                         : WarpDiff(bIn, bInPrev, w2, h2, s.vx / 2, s.vy / 2, 24, 0, w2);
									inputCount++;
								}
								flickCount++;
							}
							double e = 0, gr = 0;
							for (size_t p = 0; p < yOut.size(); p++) {
								e += std::abs(yOut[p] - yIn[p]);
								gr += std::abs(yOut[p] - bOut[p]);
							}
							effect += e / yOut.size();
							grain += gr / yOut.size();

							for (int y = 0; y < h4; y++) {
								for (int x = 0; x < w4; x++) {
									const size_t a = (size_t)(2 * y) * w2 + 2 * x;
									lowres[(size_t)y * w4 + x] = (yOut[a] + yOut[a + 1] + yOut[a + w2] + yOut[a + w2 + 1]) / 4;
								}
							}
							if (referenced) {
								std::vector<uint16_t> kept(lowres.size());
								for (size_t i = 0; i < lowres.size(); i++) {
									kept[i] = (uint16_t)std::lround(std::clamp(lowres[i], 0.0f, 1.0f) * 65535.0f);
								}
								noObject[si][ci].push_back(std::move(kept));
							}
							if (s.object) {
								// The object's inside, at half resolution: its shimmer, compensated by
								// its own motion, and how much of the effect it keeps.
								const Rect inside = { objNow.x0 / 2 + 12, objNow.y0 / 2 + 12, objNow.x1 / 2 - 12, objNow.y1 / 2 - 12 };
								if (!bOutPrev.empty()) {
									objFlick += RectWarpDiff(bOut, bOutPrev, w2, h2, inside, s.ux / 2, s.uy / 2);
									objFlickCount++;
									if (isPlain && !bInPrev.empty()) {
										inputObjFlick += RectWarpDiff(bIn, bInPrev, w2, h2, inside, s.ux / 2, s.uy / 2);
										inputObjCount++;
									}
								}
								double oe = 0;
								long long on = 0;
								for (int y = std::max(inside.y0, 0); y < std::min(inside.y1, h2); y++) {
									for (int x = std::max(inside.x0, 0); x < std::min(inside.x1, w2); x++) {
										oe += std::abs(yOut[(size_t)y * w2 + x] - yIn[(size_t)y * w2 + x]);
										on++;
									}
								}
								if (on) {
									objEffect += oe / on;
									objCount++;
								}
								// The trail: where the object was in the last eight frames and no longer
								// is, against the same row's output with no object.
								const auto& without = s.reference >= 0 ? noObject[s.reference] : noObject[si];
								if (s.reference >= 0 && ci < without.size() && (size_t)count < without[ci].size()) {
									const std::vector<uint16_t>& ref = without[ci][count];
									const Rect now4 = Expand(Scale(objNow, 4), 2, w4, h4);
									Rect before4 = Scale(objectAt(t - 1), 4);
									for (int k = 2; k <= 8; k++) {
										before4 = Union(before4, Scale(objectAt(t - k), 4));
									}
									double tr = 0;
									long long tn = 0;
									for (int y = std::max(before4.y0, 1); y < std::min(before4.y1, h4 - 1); y++) {
										for (int x = std::max(before4.x0, 1); x < std::min(before4.x1, w4 - 1); x++) {
											if (!Inside(now4, x, y)) {
												tr += std::abs(lowres[(size_t)y * w4 + x] - ref[(size_t)y * w4 + x] / 65535.0f);
												tn++;
											}
										}
									}
									if (tn) {
										trail += tr / tn;
										trailCount++;
									}
								}
							}
							if (isPlain) {
								reference.insert(reference.end(), lowres.begin(), lowres.end());
							} else if (reference.size() >= (size_t)(count + 1) * w4 * h4) {
								const float* ref = &reference[(size_t)count * w4 * h4];
								const Rect bandQ = s.object ? Expand(Scale(Union(objPrev, objNow), 4), 4, w4, h4) : Rect{ 0, 0, 0, 0 };
								double sa = 0, se = 0, sw = 0, sb = 0;
								long long nb = 0;
								for (int y = 1; y < h4 - 1; y++) {
									for (int x = 1; x < w4 - 1; x++) {
										const size_t i = (size_t)y * w4 + x;
										const double d = std::abs(lowres[i] - ref[i]);
										const double contrast = std::abs(ref[i + 1] - ref[i - 1]) + std::abs(ref[i + w4] - ref[i - w4]);
										sa += d;
										se += contrast * d;
										sw += contrast;
										if (s.object && Inside(bandQ, x, y)) {
											sb += d;
											nb++;
										}
									}
								}
								devAll += sa / ((double)(w4 - 2) * (h4 - 2));
								devEdge += sw > 0 ? se / sw : 0;
								if (nb) {
									devBand += sb / nb;
									bandCount++;
								}
							}
							count++;
						}

						bOutPrev.swap(bOut);
						if (isPlain) {
							bInPrev.swap(bIn);
						}
					}
					bOutPrev.clear();
					bInPrev.clear();

					if (!count) {
						Out("  %-22s no usable frames (%d failed)\n", c.name, failed);
						g_failures++;
						continue;
					}
					const double inL = inputCount ? inputFlicker / inputCount : 0;
					const double l = flickCount ? flick / flickCount : 0;
					const double e = effect / count;
					if (isPlain) {
						plainEffect = e;
					}
					Out("  %-22s %9.5f %6.2fx %9.5f %7.0f%% %8.5f", c.name, l, inL > 0 ? l / inL : 0.0, e,
					    plainEffect > 0 ? 100.0 * e / plainEffect : 0.0, grain / count);
					if (isPlain) {
						Out(" %9s %9s %9s", "-", "-", "-");
					} else {
						Out(" %9.5f %9.5f", devAll / count, devEdge / count);
						if (bandCount) {
							Out(" %9.5f", devBand / bandCount);
						} else {
							Out(" %9s", "-");
						}
					}
					if (failed) {
						Out("   (%d failed)", failed);
					}
					if (c.renderer) {
						Out("   redraws %d/%d identical", redraws - redrawsDiffering, redraws);
						if (redrawsDiffering || !redraws) {
							g_failures++;
						}
					}
					Out("\n");
					if (isPlain) {
						Out("  %-22s %9.5f\n", "(input)", inL);
					}
					if (s.object && !port) {
						const double oe = objCount ? objEffect / objCount : 0;
						if (isPlain) {
							plainObjEffect = oe;
						}
						objectRows.push_back({ c.name, objFlickCount ? objFlick / objFlickCount : 0, oe,
						                       trailCount ? trail / trailCount : -1 });
					}
				}
				if (!objectRows.empty()) {
					const double inObj = inputObjCount ? inputObjFlick / inputObjCount : 0;
					Out("  on the object, moving (%g, %g) px/frame, and behind it\n", s.ux, s.uy);
					Out("  %-22s %9s %7s %10s %8s %9s\n", "config", "obj flick", "ratio", "obj effect", "of plain", "trail");
					for (const ObjectRow& r : objectRows) {
						Out("  %-22s %9.5f %6.2fx %10.5f %7.0f%% ", r.name, r.flick, inObj > 0 ? r.flick / inObj : 0.0, r.effect,
						    plainObjEffect > 0 ? 100.0 * r.effect / plainObjEffect : 0.0);
						if (r.trail >= 0) {
							Out("%9.3f\n", 1000.0 * r.trail);
						} else {
							Out("%9s\n", "-");
						}
					}
					Out("  %-22s %9.5f\n", "(input)", inObj);
				}
			}

			dlss.SetGuides(CDlssNR::Guides{});
			stabilizer.Release();
			cleaned.Release();
			if (port) {
				CheckNetworkRedraw(dev, ctx, dlss, passes, background, BW, BH, params, texIn, texOut, stage);
			}
			fclose(g_report);
			g_report = nullptr;
			printf("\n  written to %s\n", reportName);
		}
	}
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return (rc || g_failures) ? 1 : 0;
}

// --tstabbench: what the renderer's CDlssStabilizer costs per picture, run the way
// DlssNRPass runs it, with Optical Flow at each divider the page offers: as the filter
// makes it (CDlssStabilizer::ForDlssNR), and without the network's cleaned vectors.
static int RunStabBench(ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
	Head("Temporal suite: stabilizer cost");

	CStabilizerPasses passes;   // for the renderer's vertex shader, input layout and samplers
	std::string error;
	const bool passesOk = passes.Init(dev, error);
	Check(passesOk, "pipeline objects");
	if (!passesOk) {
		printf("  %s\n", error.c_str());
		return 1;
	}

	CComPtr<ID3D11Query> disjoint, tsStart, tsMid, tsEnd;
	D3D11_QUERY_DESC qd = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
	dev->CreateQuery(&qd, &disjoint);
	qd.Query = D3D11_QUERY_TIMESTAMP;
	dev->CreateQuery(&qd, &tsStart);
	dev->CreateQuery(&qd, &tsMid);
	dev->CreateQuery(&qd, &tsEnd);
	Check(disjoint && tsStart && tsMid && tsEnd, "timestamp queries");
	if (!disjoint || !tsStart || !tsMid || !tsEnd) {
		return 1;
	}

	// Long enough a warm-up for the GPU's clocks: with 8 the first 4K rows came out up to
	// twice as slow and their p95 three times, from one run to the next.
	const int kWarm = 32, kFrames = 64, kDistinct = 4;
	g_report = fopen("temporal_results_stabbench.txt", "w");
	Out("\nCDlssStabilizer cost -- GPU time from timestamp queries around PrepareMotion (motion) and Stabilize (the\n");
	Out("stabilize pass and the input copy), and the CPU time of both calls together. NVIDIA Optical Flow's own work\n");
	Out("lands in the motion column. Each picture waits for the previous one to finish, so no stall is counted.\n");
	Out("Moving pictures, %d warm-up frames, then %d measured.\n\n", kWarm, kFrames);
	Out("  %-10s %-38s %10s %10s %10s %10s %10s %10s\n", "size", "motion", "motion GPU", "stab GPU", "GPU total", "GPU p95", "CPU mean", "CPU p95");

	struct Size { UINT w, h; const char* name; };
	static const Size sizes[] = { { 1920, 1080, "1920x1080" }, { 3840, 2160, "3840x2160" } };

	LARGE_INTEGER qpf = {};
	QueryPerformanceFrequency(&qpf);

	auto summarise = [](std::vector<double>& v, double& mean, double& p95) {
		double sum = 0;
		for (double x : v) {
			sum += x;
		}
		mean = v.empty() ? 0 : sum / v.size();
		std::sort(v.begin(), v.end());
		p95 = v.empty() ? 0 : v[std::min(v.size() - 1, v.size() * 95 / 100)];
	};

	for (const Size& sz : sizes) {
		printf("  building %s pictures...\n", sz.name);
		Tex2D_t pictures[kDistinct];
		bool ok = true;
		{
			const Image bg = MakeBase((int)sz.w, (int)sz.h, 20260913u);
			const Image obj = MakeBase((int)sz.w, (int)sz.h, 777u);
			std::vector<float> rgba(4 * (size_t)sz.w * sz.h);
			std::vector<HALF> half(rgba.size());
			for (int i = 0; i < kDistinct && ok; i++) {
				RenderOracleFrame(bg, obj, 200.0f + 3.0f * i, 300.0f + 1.0f * i, (int)sz.w / 4, (int)sz.h / 3, i, rgba);
				DirectX::PackedVector::XMConvertFloatToHalfStream(half.data(), sizeof(HALF), rgba.data(), sizeof(float), rgba.size());
				ok = SUCCEEDED(pictures[i].CheckCreate(dev, DXGI_FORMAT_R16G16B16A16_FLOAT, sz.w, sz.h, Tex2D_DefaultShaderRTarget))
					&& pictures[i].pShaderResource;
				if (ok) {
					ctx->UpdateSubresource(pictures[i].pTexture, 0, nullptr, half.data(), 4 * sizeof(HALF) * sz.w, 0);
				}
			}
		}
		Check(ok, sz.name);
		if (!ok) {
			continue;
		}

		// The page's dividers, 1.5 its 2/3.
		for (const float factor : { 4.0f, 3.0f, 2.0f, 1.5f, 1.0f })
		for (const bool vectors : { true, false }) {
			CDlssStabilizer stabilizer;
			CDlssStabilizer::FlowSettings flow;
			flow.flowFactor = factor;
			if (vectors) {
				flow = CDlssStabilizer::ForDlssNR(factor);
			}
			if (FAILED(stabilizer.Create(dev, ctx, sz.w, sz.h, passes.InputLayout(), passes.VertexShader(),
			                             passes.SamplerPoint(), passes.SamplerLinear(), false, flow))) {
				Out("  %-10s could not create the stabilizer\n", sz.name);
				g_failures++;
				continue;
			}

			std::vector<double> motionGpu, stabGpu, totalGpu, cpu;
			for (int f = 0; f < kWarm + kFrames; f++) {
				ID3D11ShaderResourceView* picture = pictures[f % kDistinct].pShaderResource;
				ID3D11ShaderResourceView* network = pictures[(f + 1) % kDistinct].pShaderResource;
				ctx->Begin(disjoint);
				ctx->End(tsStart);
				LARGE_INTEGER c0 = {}, c1 = {};
				QueryPerformanceCounter(&c0);
				stabilizer.PrepareMotion(ctx, picture);
				ctx->End(tsMid);
				stabilizer.Stabilize(ctx, picture, network, 1.0f, true);
				QueryPerformanceCounter(&c1);
				ctx->End(tsEnd);
				ctx->End(disjoint);

				D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
				UINT64 t0 = 0, t1 = 0, t2 = 0;
				while (ctx->GetData(disjoint, &dj, sizeof(dj), 0) == S_FALSE) {
					Sleep(0);
				}
				while (ctx->GetData(tsStart, &t0, sizeof(t0), 0) == S_FALSE) {
					Sleep(0);
				}
				while (ctx->GetData(tsMid, &t1, sizeof(t1), 0) == S_FALSE) {
					Sleep(0);
				}
				while (ctx->GetData(tsEnd, &t2, sizeof(t2), 0) == S_FALSE) {
					Sleep(0);
				}
				if (f >= kWarm && !dj.Disjoint && dj.Frequency) {
					motionGpu.push_back(double(t1 - t0) * 1000.0 / dj.Frequency);
					stabGpu.push_back(double(t2 - t1) * 1000.0 / dj.Frequency);
					totalGpu.push_back(double(t2 - t0) * 1000.0 / dj.Frequency);
					cpu.push_back(double(c1.QuadPart - c0.QuadPart) * 1000.0 / qpf.QuadPart);
				}
			}

			double mm = 0, mp = 0, sm = 0, sp = 0, tm = 0, tp = 0, cm = 0, cp = 0;
			summarise(motionGpu, mm, mp);
			summarise(stabGpu, sm, sp);
			summarise(totalGpu, tm, tp);
			summarise(cpu, cm, cp);
			Out("  %-10s %-38S %7.3f ms %7.3f ms %7.3f ms %7.3f ms %7.3f ms %7.3f ms   (%zu frames)\n", sz.name,
			    (stabilizer.GetStatusLine() + (vectors ? L", vectors cleaned" : L", raw only")).c_str(), mm, sm, tm, tp, cm, cp, cpu.size());
		}
	}

	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
		printf("\n  written to temporal_results_stabbench.txt\n");
	}
	return g_failures ? 1 : 0;
}

} // namespace temporal
