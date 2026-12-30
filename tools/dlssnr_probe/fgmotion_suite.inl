// --tfgmotion: the motion a frame generator is given -- every source of it against the
// truth, and where in the chain it is best measured.
//
// Included by harness.cpp after the other suites. Every source the frame generation could
// be given, on the same pictures:
// - NVIDIA Optical Flow as it comes (CDlssStabilizer with nothing turned on: a vector a
//   4x4 block, spread over its pixels);
// - Optical Flow cleaned as DLSS Super Resolution has it (ForDlssSR: the global motion
//   refined, blocks drawn to it within its noise, the moving ones steadied, a cut sent out
//   of the picture), and as DLSS 5 NR has it, at two thirds of the picture (ForDlssNR);
// - EchoStorm's estimate and its FlowFix (CEchoFlow), shaders that run on any card;
// - the frame generation branch's Combined (Optical Flow cleaned, EchoStorm or none, a
//   pixel at a time, by how well the 3x3 around it matches the picture before);
// - three of them again through Veyra's FlowRefine and FlowFill (R/F below), with the
//   backward field the check needs measured on the pair taken the other way: the filter's Edge
//   Aegis, whose shader fg_motion_passes.hlsl includes, and which CEdgeAegis, the filter's own,
//   must give to the bit on the same fields;
// - EchoStorm as the frame maker measures it, from nothing on each pair (CFrameMaker::MeasurePair),
//   and the same with Edge Aegis as the filter runs it (CEdgeAegis);
// - Optical Flow cleaned as a camera moves, and with its kept vectors proved as the DLAA
//   Picture cleaner has them, then the proved field through R/F, and given the raw vectors or
//   EchoStorm's a pixel at a time (FgSource says how);
// - none: zero vectors, the floor, and what a plain blend of two pictures stands on.
// The passes that are not the filter's are in fg_motion_passes.hlsl, compiled here.
//
// The scenes (as on the frame generation branch): a 4K film frame of upscale_refs, a
// window moving over it by known amounts a picture a step -- still, pans from a third of a
// pixel to 120 pixels, an object moving over a still picture, and a band of fine bars that
// pans by less than their period. Counted are the pixels whose truth is known inside the
// picture; apart, the band along its edges where the content was in the picture before
// (what a pan brings in has no truth), what the object uncovers (the background, still),
// and the bars. Endpoint error in pixels: the mean, and the share more than a pixel off.
// The first two steps of a scene are not counted: a source with a history settles there.
//
// Four configurations: 1920x1080 SDR; the same pictures as PQ HDR10 (the SDR white at 203
// nits), measured as each source measures PQ; 3840x2160; and 3840x2160 measured on the
// picture at 1920x1080, its vectors scaled to 4K -- the motion measured before the
// picture is enlarged, against measuring it on the enlarged one.
//
// Then a film: the 50 pictures a second of fg_truth (an interlaced film deinterlaced a
// picture a field), taken one in two -- or one in four -- as the renderer would play them,
// the pictures between as the truth. Each source measures the pictures it is given, and
// EchoFG (CEchoSynth11, the filter's) makes the picture half way -- or a quarter, half and
// three quarters -- from its vectors: its PSNR against the picture truly there, beside the
// plain blend and the two pictures met half way along the vectors alone. A pair a cut lies
// between is counted apart.

#include <d3dcompiler.h>
#include <map>

namespace temporal {

// The folder of the film: --fgfilm, or fg_truth's.
static std::wstring g_fgFilm = L"upscale_refs\\fg_truth";
// --fgstretches first:count,..: which pictures of it, where the film is one file of raw pictures (--fggen's)
static std::wstring g_fgStretches;
// --fgocc2: OccFGv2 makes the pictures in --tfgmotion, and not EchoFG.
static bool g_fgOcc2 = false;

namespace {

// The bench's own passes, compiled from fg_motion_passes.hlsl beside the harness.
class CFgPasses
{
public:
	enum Entry { Combine, Luma, Refine, Fill, Upscale, Warp, EntryCount };
	struct Constants {
		UINT size[2] = {};
		UINT srcSize[2] = {};
		UINT encoding = 0;
		float white = 203.0f;
		float bias = 0.004f;
		UINT mode = 0;
	};

	bool Init(ID3D11Device* dev, std::string& error)
	{
		static const char* const names[EntryCount] = { "Combine", "Luma", "Refine", "Fill", "Upscale", "Warp" };
		for (int e = 0; e < EntryCount; e++) {
			CComPtr<ID3DBlob> code, errors;
			const HRESULT hr = D3DCompileFromFile(L"fg_motion_passes.hlsl", nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, names[e], "cs_5_0",
				D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
			if (FAILED(hr) || FAILED(dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &m_cs[e]))) {
				error = std::format("fg_motion_passes.hlsl, {}: {}", names[e],
					errors ? std::string((const char*)errors->GetBufferPointer()) : std::format("0x{:08X}", (unsigned)hr));
				return false;
			}
		}
		D3D11_BUFFER_DESC bd = {};
		bd.ByteWidth = sizeof(Constants);
		bd.Usage = D3D11_USAGE_DEFAULT;
		bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		D3D11_SAMPLER_DESC sd = {};
		sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sd.MaxLOD = D3D11_FLOAT32_MAX;
		if (FAILED(dev->CreateBuffer(&bd, nullptr, &m_cb)) || FAILED(dev->CreateSamplerState(&sd, &m_linear))) {
			error = "the passes' constants or sampler";
			return false;
		}
		return true;
	}

	// One pass: t0..t6 bound as given, the output on u<slot>, everything unbound after. A
	// compute pass sets no render target: one left bound from a draw would take the view
	// of a texture it reads away.
	void Run(ID3D11DeviceContext* ctx, Entry e, std::initializer_list<ID3D11ShaderResourceView*> srvs,
		ID3D11UnorderedAccessView* uav, UINT slot, const Constants& c)
	{
		ctx->UpdateSubresource(m_cb, 0, nullptr, &c, 0, 0);
		ID3D11ShaderResourceView* views[7] = {};
		size_t i = 0;
		for (ID3D11ShaderResourceView* v : srvs) {
			views[i++] = v;
		}
		ID3D11UnorderedAccessView* uavs[4] = {};
		uavs[slot] = uav;
		ctx->OMSetRenderTargets(0, nullptr, nullptr);
		ctx->CSSetShader(m_cs[e], nullptr, 0);
		ctx->CSSetShaderResources(0, 7, views);
		ctx->CSSetUnorderedAccessViews(0, 4, uavs, nullptr);
		ctx->CSSetConstantBuffers(0, 1, &m_cb.p);
		ctx->CSSetSamplers(0, 1, &m_linear.p);
		const UINT group = (e == Luma || e == Refine || e == Fill) ? 16 : 8;
		ctx->Dispatch((c.size[0] + group - 1) / group, (c.size[1] + group - 1) / group, 1);
		ID3D11ShaderResourceView* noViews[7] = {};
		ID3D11UnorderedAccessView* noUavs[4] = {};
		ctx->CSSetShaderResources(0, 7, noViews);
		ctx->CSSetUnorderedAccessViews(0, 4, noUavs, nullptr);
	}

private:
	CComPtr<ID3D11ComputeShader> m_cs[EntryCount];
	CComPtr<ID3D11Buffer> m_cb;
	CComPtr<ID3D11SamplerState> m_linear;
};

// A texture a pass writes and another reads.
struct FgField {
	CComPtr<ID3D11Texture2D> tex;
	CComPtr<ID3D11ShaderResourceView> srv;
	CComPtr<ID3D11UnorderedAccessView> uav;
	UINT W = 0, H = 0;
	bool Create(ID3D11Device* dev, UINT w, UINT h, DXGI_FORMAT format)
	{
		tex.Release();
		srv.Release();
		uav.Release();
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = W = w;
		d.Height = H = h;
		d.MipLevels = d.ArraySize = 1;
		d.Format = format;
		d.SampleDesc.Count = 1;
		d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
		return SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &tex)) && SUCCEEDED(dev->CreateShaderResourceView(tex, nullptr, &srv))
			&& SUCCEEDED(dev->CreateUnorderedAccessView(tex, nullptr, &uav));
	}
};

// A vector field read back as two planes of floats.
bool ReadField(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, int W, int H, std::vector<float>& vx, std::vector<float>& vy)
{
	D3D11_TEXTURE2D_DESC d = {};
	tex->GetDesc(&d);
	if ((int)d.Width != W || (int)d.Height != H || d.Format != DXGI_FORMAT_R16G16_FLOAT) {
		return false;
	}
	std::vector<uint8_t> bytes;
	if (!ReadTexture(dev, ctx, tex, 4, bytes)) {
		return false;
	}
	std::vector<float> row(2 * (size_t)W);
	vx.resize((size_t)W * H);
	vy.resize((size_t)W * H);
	for (int y = 0; y < H; y++) {
		DirectX::PackedVector::XMConvertHalfToFloatStream(row.data(), sizeof(float), (const HALF*)(bytes.data() + 4 * (size_t)W * y),
			sizeof(HALF), 2 * (size_t)W);
		for (int x = 0; x < W; x++) {
			vx[(size_t)y * W + x] = row[2 * x];
			vy[(size_t)y * W + x] = row[2 * x + 1];
		}
	}
	return true;
}

// The camera model's (December 2026): Optical Flow cleaned with the global motion found on
// blurred frames as a camera moves (ForDlssCamera, the lists' "camera model"), and with each
// kept vector proved against it besides (ForDlaaCleaner, what the DLAA Picture cleaner runs
// on); the proved field through Edge Aegis's passes, its backward field from a session of its
// own as R/F's are; and the proved field given the raw vectors or EchoStorm's a pixel at a
// time where they match the picture before better (the Combine pass, the proved field first):
// the camera for the background, the raw measure where something moves on its own. And, for
// the filter's choice (--fgcombine), that last one through Edge Aegis with no backward field,
// and the camera model's field unproved given the raw vectors the same way. Last, what the filter
// runs for EchoFG's Camera + raw: its own motion stage, the camera field, the raw one and the raw
// one backward out of one measurement, and CEdgeAegis::RunMerged on them -- checked against this
// file's Combine and R/F passes on the same three fields, to the bit.
enum FgSource { SrcRaw, SrcSR, SrcNR, SrcEcho, SrcCombined, SrcRawRF, SrcSRRF, SrcEchoRF, SrcEchoPair, SrcEchoPairEA, SrcEchoPairEAHalf,
	SrcEchoS1, SrcEchoS2, SrcEchoS4, SrcCam, SrcProof, SrcProofRF, SrcProofRaw, SrcProofRawRF, SrcProofEcho, SrcProofRawRF1, SrcCamRaw, SrcCamRawRF, SrcFilterMerged, SrcFilterMergedHalf, SrcZero, SrcCount };
const char* const kFgSourceNames[SrcCount] = {
	"OF raw", "OF cleaned, SR", "OF cleaned, NR 2/3", "EchoStorm", "Combined", "OF raw + R/F", "OF SR + R/F", "EchoStorm + R/F",
	"EchoStorm, the pair", "EchoStorm pair + EA", "pair + EA at half", "pair, EchoStorm 1/1", "pair, EchoStorm 1/2", "pair, EchoStorm 1/4",
	"OF cleaned, camera", "OF camera, proved", "OF proved + R/F", "proved | raw", "proved | raw + R/F", "proved | EchoStorm",
	"proved|raw R/F 1-way", "camera | raw", "camera | raw + R/F", "filter: camera + raw", "the same, EA at half", "zero",
};
constexpr UINT kFgEchoScales[3] = { 1, 2, 4 };   // SrcEchoS1, S2, S4: the analysis scales the slider gives EchoStorm

// Every source at one size, measured on the same pictures. Optical Flow's three run as
// three sessions; R/F's backward fields come from three more, each given the pair the
// other way round from nothing (a session of its own, reset, then the picture now and the
// picture before), which is what NVIDIA's bidirectional flow gives in one run in the
// filter.
struct CFgSources {
	CDlssStabilizer raw, sr, nr, rawBack, srBack;
	CDlssStabilizer cam, proof, proofBack;   // the camera model's, and proved
	CEchoFlow echo, echoBack;
	CEchoFlow pairForward, pairBack;   // as the frame maker measures the pair
	CEchoFlow pairScale[3];            // and forward at each of kFgEchoScales
	CEdgeAegis aegis, aegisSame;       // the filter's Edge Aegis on those; and on the R/F rows' own fields
	CEdgeAegis aegisHalf;              // and at half resolution
	int aegisChecked = 0, aegisDiffering = 0;
	FgField combined, refined, rf[7], zero, lumaCur, lumaPrev;
	FgField proofRaw, proofEcho;       // the proved field with the raw one, with EchoStorm's
	FgField camRaw;                    // the camera model's with the raw one
	CMotionStage filterStage;          // the filter's Camera + raw: one measurement, three fields
	CEdgeAegis filterMerge;            // and the filter's merge and Edge Aegis on them
	CEdgeAegis filterMergeHalf;        // the same, Edge Aegis at half resolution, as the filter has it at 4K
	FgField filterCombined, filterRF;  // the same by this file's passes
	int mergeChecked = 0;
	size_t mergeVectors = 0, mergeDiffering = 0;
	UINT W = 0, H = 0, encoding = 0;
	bool bFlow = false;
	std::map<ID3D11Texture2D*, CComPtr<ID3D11ShaderResourceView>> views;

	bool Create(ID3D11Device* dev, ID3D11DeviceContext* ctx, CStabilizerPasses& sp, UINT w, UINT h, UINT enc, std::string& error)
	{
		W = w;
		H = h;
		encoding = enc;
		auto make = [&](CDlssStabilizer& s, const CDlssStabilizer::FlowSettings& flow) {
			return SUCCEEDED(s.Create(dev, ctx, W, H, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(), true, flow));
		};
		const CDlssStabilizer::FlowSettings plain;
		if (!make(raw, plain) || !make(sr, CDlssStabilizer::ForDlssSR()) || !make(nr, CDlssStabilizer::ForDlssNR(1.5f))
				|| !make(rawBack, plain) || !make(srBack, CDlssStabilizer::ForDlssSR())
				|| !make(cam, CDlssStabilizer::ForDlssCamera()) || !make(proof, CDlssStabilizer::ForDlaaCleaner())
				|| !make(proofBack, CDlssStabilizer::ForDlaaCleaner())) {
			error = "the Optical Flow sessions";
			return false;
		}
		// As the renderer measures for EchoFG alone (MeasureMotion): the camera model's settings, the
		// flow frame unblurred, about 540 lines.
		CMotionStage::FlowSettings filterFlow = CDlssStabilizer::ForDlssCamera();
		filterFlow.flowBlur = 0;
		if (FAILED(filterStage.Create(dev, ctx, W, H, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(),
				filterFlow))) {
			error = "the filter's motion stage";
			return false;
		}
		bFlow = raw.HasFlow() && sr.HasFlow() && nr.HasFlow() && filterStage.HasFlow();
		if (!echo.Init(dev) || !echo.Ensure(dev, W, H) || !echoBack.Init(dev) || !echoBack.Ensure(dev, W, H)
				|| !pairForward.Init(dev) || !pairForward.Ensure(dev, W, H) || !pairBack.Init(dev) || !pairBack.Ensure(dev, W, H)) {
			error = "EchoStorm: " + std::string(CW2A(echo.Status().c_str()));
			return false;
		}
		for (int s = 0; s < 3; s++) {
			pairScale[s].SetAnalysisScale(kFgEchoScales[s]);
			if (!pairScale[s].Init(dev) || !pairScale[s].Ensure(dev, W, H)) {
				error = "EchoStorm at a scale: " + std::string(CW2A(pairScale[s].Status().c_str()));
				return false;
			}
		}
		if (!aegis.Init(dev) || !aegis.Ensure(dev, W, H) || !aegisSame.Init(dev) || !aegisSame.Ensure(dev, W, H)
				|| !aegisHalf.Init(dev) || !aegisHalf.Ensure(dev, W, H) || !filterMerge.Init(dev) || !filterMerge.Ensure(dev, W, H)
			|| !filterMergeHalf.Init(dev) || !filterMergeHalf.Ensure(dev, W, H)) {
			error = "Edge Aegis: " + std::string(CW2A(aegis.Status().c_str()));
			return false;
		}
		bool ok = combined.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT) && refined.Create(dev, W, H, DXGI_FORMAT_R16G16B16A16_FLOAT)
			&& zero.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT) && lumaCur.Create(dev, W, H, DXGI_FORMAT_R32_FLOAT)
			&& lumaPrev.Create(dev, W, H, DXGI_FORMAT_R32_FLOAT) && proofRaw.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT)
			&& proofEcho.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT) && camRaw.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT)
			&& filterCombined.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT) && filterRF.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT);
		for (FgField& f : rf) {
			ok = ok && f.Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT);
		}
		if (!ok) {
			error = "the fields";
			return false;
		}
		const float none[4] = {};
		ctx->ClearUnorderedAccessViewFloat(zero.uav, none);
		return true;
	}

	void Reset()
	{
		raw.Reset();
		sr.Reset();
		nr.Reset();
		cam.Reset();
		proof.Reset();
		filterStage.Reset();
		echo.Forget();
	}

	ID3D11ShaderResourceView* View(ID3D11Device* dev, ID3D11Texture2D* tex)
	{
		if (!tex) {
			return nullptr;
		}
		CComPtr<ID3D11ShaderResourceView>& v = views[tex];
		if (!v) {
			dev->CreateShaderResourceView(tex, nullptr, &v);
		}
		return v;
	}

	ID3D11Texture2D* Field(FgSource s) const
	{
		switch (s) {
		case SrcRaw: return bFlow ? raw.GetMotionVectors() : nullptr;
		case SrcSR: return bFlow ? sr.GetMotionVectors() : nullptr;
		case SrcNR: return bFlow ? nr.GetMotionVectors() : nullptr;
		case SrcEcho: return echo.Motion();
		case SrcCombined: return bFlow ? combined.tex.p : nullptr;
		case SrcRawRF: return bFlow ? rf[0].tex.p : nullptr;
		case SrcSRRF: return bFlow ? rf[1].tex.p : nullptr;
		case SrcEchoRF: return rf[2].tex;
		case SrcEchoPair: return pairForward.Motion();
		case SrcEchoPairEA: return aegis.Motion();
		case SrcEchoPairEAHalf: return aegisHalf.Motion();
		case SrcEchoS1: case SrcEchoS2: case SrcEchoS4: return pairScale[s - SrcEchoS1].Motion();
		case SrcCam: return bFlow ? cam.GetMotionVectors() : nullptr;
		case SrcProof: return bFlow ? proof.GetMotionVectors() : nullptr;
		case SrcProofRF: return bFlow ? rf[3].tex.p : nullptr;
		case SrcProofRaw: return bFlow ? proofRaw.tex.p : nullptr;
		case SrcProofRawRF: return bFlow ? rf[4].tex.p : nullptr;
		case SrcProofEcho: return bFlow ? proofEcho.tex.p : nullptr;
		case SrcProofRawRF1: return bFlow ? rf[5].tex.p : nullptr;
		case SrcCamRaw: return bFlow ? camRaw.tex.p : nullptr;
		case SrcCamRawRF: return bFlow ? rf[6].tex.p : nullptr;
		case SrcFilterMerged: return bFlow ? filterMerge.Motion() : nullptr;
		case SrcFilterMergedHalf: return bFlow ? filterMergeHalf.Motion() : nullptr;
		default: return zero.tex;
		}
	}

	CFgPasses::Constants Constants(UINT mode = 0) const
	{
		CFgPasses::Constants c;
		c.size[0] = W;
		c.size[1] = H;
		c.encoding = encoding;
		c.mode = mode;
		return c;
	}

	void Combine(ID3D11Device* dev, ID3D11DeviceContext* ctx, CFgPasses& fp, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		fp.Run(ctx, CFgPasses::Combine, { cur, prev, View(dev, sr.GetMotionVectors()), echo.MotionView() }, combined.uav, 0, Constants());
	}

	// The proved field, the raw one or EchoStorm's taken a pixel at a time where it matches better.
	void CombineProof(ID3D11Device* dev, ID3D11DeviceContext* ctx, CFgPasses& fp, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		ID3D11ShaderResourceView* proved = View(dev, proof.GetMotionVectors());
		fp.Run(ctx, CFgPasses::Combine, { cur, prev, proved, View(dev, raw.GetMotionVectors()) }, proofRaw.uav, 0, Constants());
		fp.Run(ctx, CFgPasses::Combine, { cur, prev, proved, echo.MotionView() }, proofEcho.uav, 0, Constants());
		fp.Run(ctx, CFgPasses::Combine, { cur, prev, View(dev, cam.GetMotionVectors()), View(dev, raw.GetMotionVectors()) },
			camRaw.uav, 0, Constants());
	}

	void RefineFill(ID3D11DeviceContext* ctx, CFgPasses& fp, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev,
		ID3D11ShaderResourceView* forward, ID3D11ShaderResourceView* backward, FgField& out)
	{
		fp.Run(ctx, CFgPasses::Luma, { cur }, lumaCur.uav, 3, Constants());
		fp.Run(ctx, CFgPasses::Luma, { prev }, lumaPrev.uav, 3, Constants());
		fp.Run(ctx, CFgPasses::Refine, { cur, prev, forward, backward, nullptr, lumaCur.srv, lumaPrev.srv }, refined.uav, 1,
			Constants(backward ? 1 : 0));
		fp.Run(ctx, CFgPasses::Fill, { cur, nullptr, nullptr, nullptr, refined.srv }, out.uav, 0, Constants(backward ? 1 : 0));
	}

	// The motion of cur since prev into every field; prev null for the first picture.
	void Measure(ID3D11Device* dev, ID3D11DeviceContext* ctx, CFgPasses& fp, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		if (bFlow) {
			raw.PrepareMotion(ctx, cur);
			sr.PrepareMotion(ctx, cur);
			nr.PrepareMotion(ctx, cur);
			cam.PrepareMotion(ctx, cur);
			proof.PrepareMotion(ctx, cur);
			CMotionStage::Work work;
			work.bClean = true;
			work.bCut = true;
			filterStage.Measure(ctx, cur, work);
		}
		echo.Measure(ctx, cur, prev, encoding, 203.0f);
		if (!prev) {
			return;
		}
		if (bFlow) {
			Combine(dev, ctx, fp, cur, prev);
			CombineProof(dev, ctx, fp, cur, prev);
			for (CDlssStabilizer* back : { &rawBack, &srBack, &proofBack }) {
				back->Reset();
				back->PrepareMotion(ctx, cur);
				back->PrepareMotion(ctx, prev);
			}
			RefineFill(ctx, fp, cur, prev, View(dev, raw.GetMotionVectors()), View(dev, rawBack.GetMotionVectors()), rf[0]);
			RefineFill(ctx, fp, cur, prev, View(dev, sr.GetMotionVectors()), View(dev, srBack.GetMotionVectors()), rf[1]);
			RefineFill(ctx, fp, cur, prev, View(dev, proof.GetMotionVectors()), View(dev, proofBack.GetMotionVectors()), rf[3]);
			RefineFill(ctx, fp, cur, prev, proofRaw.srv, View(dev, rawBack.GetMotionVectors()), rf[4]);
			RefineFill(ctx, fp, cur, prev, proofRaw.srv, nullptr, rf[5]);
			RefineFill(ctx, fp, cur, prev, camRaw.srv, View(dev, rawBack.GetMotionVectors()), rf[6]);
			MeasureFilterMerged(dev, ctx, fp, cur, prev);
		}
		// The pair the other way round, from nothing: the picture now's pyramid first, which the
		// picture before is compared with. Measured without it until 2 December 2026, the backward
		// field was zero, the check threw out every vector that moved, and the row read 34.84 dB.
		echoBack.Forget();
		echoBack.Prime(ctx, cur, encoding, 203.0f);
		echoBack.Measure(ctx, prev, cur, encoding, 203.0f);
		RefineFill(ctx, fp, cur, prev, echo.MotionView(), echoBack.MotionView(), rf[2]);
		MeasurePair(ctx, cur, prev);
		// The filter's class on the R/F row's own fields: the same to the bit, every picture.
		aegisSame.Run(ctx, cur, prev, echo.MotionView(), echoBack.MotionView(), encoding, 203.0f);
		std::vector<uint8_t> a, b;
		if (ReadTexture(dev, ctx, rf[2].tex, 4, a) && ReadTexture(dev, ctx, aegisSame.Motion(), 4, b)) {
			aegisChecked++;
			aegisDiffering += a != b ? 1 : 0;
		}
	}

	// The filter's Camera + raw, as CadenceMake and CFrameMaker::Make run it, and this file's passes on
	// the same three fields: the same vectors nearly everywhere. The filter's Merge reads each picture's
	// luma drawn once, a half float, where Combine works out the luma of each sample.
	bool FilterMerged(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev, bool bHalf = false)
	{
		CMotionStage::Output o;
		o.kind = CMotionStage::Kind::Cleaned;
		o.width = W;
		o.height = H;
		o.bShared = false;
		CMotionStage::Output r = o, b = o;
		r.kind = CMotionStage::Kind::Raw;
		b.kind = CMotionStage::Kind::RawBack;
		if (!filterStage.Vectors(ctx, 0, o) || !filterStage.Vectors(ctx, 1, r) || !filterStage.Vectors(ctx, 2, b)) {
			return false;
		}
		filterMerge.RunMerged(ctx, cur, prev, filterStage.VectorsView(0), filterStage.VectorsView(1), filterStage.VectorsView(2),
			encoding, 203.0f, bHalf);
		return true;
	}

	void MeasureFilterMerged(ID3D11Device* dev, ID3D11DeviceContext* ctx, CFgPasses& fp, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		if (!FilterMerged(ctx, cur, prev)) {
			return;
		}
		ID3D11ShaderResourceView* const camera = filterStage.VectorsView(0);
		ID3D11ShaderResourceView* const rawField = filterStage.VectorsView(1);
		ID3D11ShaderResourceView* const back = filterStage.VectorsView(2);
		filterMergeHalf.RunMerged(ctx, cur, prev, camera, rawField, back, encoding, 203.0f, true);
		fp.Run(ctx, CFgPasses::Combine, { cur, prev, camera, rawField }, filterCombined.uav, 0, Constants());
		RefineFill(ctx, fp, cur, prev, filterCombined.srv, back, filterRF);
		std::vector<uint8_t> a, c;
		if (ReadTexture(dev, ctx, filterRF.tex, 4, a) && ReadTexture(dev, ctx, filterMerge.Motion(), 4, c)) {
			mergeChecked++;
			for (size_t i = 0; i + 4 <= a.size(); i += 4) {
				mergeVectors++;
				mergeDiffering += memcmp(&a[i], &c[i], 4) ? 1 : 0;
			}
		}
	}

	// EchoStorm from nothing on the pair, forward and backward, and Edge Aegis on the two: what
	// CFrameMaker::MeasurePair does.
	void MeasurePair(ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		pairForward.Prime(ctx, prev, encoding, 203.0f);
		pairForward.Measure(ctx, cur, prev, encoding, 203.0f);
		pairBack.Prime(ctx, cur, encoding, 203.0f);
		pairBack.Measure(ctx, prev, cur, encoding, 203.0f);
		aegis.Run(ctx, cur, prev, pairForward.MotionView(), pairBack.MotionView(), encoding, 203.0f);
		aegisHalf.Run(ctx, cur, prev, pairForward.MotionView(), pairBack.MotionView(), encoding, 203.0f, true);
		for (CEchoFlow& e : pairScale) {
			e.Prime(ctx, prev, encoding, 203.0f);
			e.Measure(ctx, cur, prev, encoding, 203.0f);
		}
	}
};

struct FgScene {
	const char* name;
	float vx, vy;       // the window's move a picture, pixels (the content moves the other way)
	bool bObject;       // the window stays; an object moves by (10, 6) a picture over it
	bool bFence;        // a band of bars, period 7 pixels, in the picture
};

const FgScene kFgScenes[] = {
	{ "still",                    0.0f,   0.0f,  false, false },
	{ "pan 0.37 x -0.21 px",      0.37f, -0.21f, false, false },
	{ "pan 3.5 x 1.25 px",        3.5f,   1.25f, false, false },
	{ "pan 12.25 x -4.5 px",     12.25f, -4.5f,  false, false },
	{ "pan 48 px",               48.0f,   0.0f,  false, false },
	{ "pan 120 x 20 px",        120.0f,  20.0f,  false, false },
	{ "object 10 x 6 px",         0.0f,   0.0f,  true,  false },
	{ "fence, pan 5 px",          5.0f,   0.0f,  false, true },
};
constexpr int kFgSteps = 6;     // pictures a scene
constexpr int kFgSettle = 2;    // not counted
constexpr int kFgObjectW = 480, kFgObjectH = 320, kFgObjectVX = 10, kFgObjectVY = 6;
constexpr int kFgFencePeriod = 7;
constexpr int kFgDetailLevels = 8;    // the 3x3's range of luma, 8-bit, from which a pixel has detail
enum : uint8_t { FgCounted = 1, FgInFence = 2, FgDetail = 4, FgEdge = 8, FgUncovered = 16 };

// The big picture's RGBA at (x, y), bilinear.
void FgSample(const std::vector<float>& big, int BW, int BH, float x, float y, float out[4])
{
	const float fx = std::clamp(x, 0.0f, (float)BW - 1.001f), fy = std::clamp(y, 0.0f, (float)BH - 1.001f);
	const int x0 = (int)fx, y0 = (int)fy;
	const float tx = fx - x0, ty = fy - y0;
	for (int c = 0; c < 4; c++) {
		const float* r0 = &big[4 * ((size_t)y0 * BW + x0) + c];
		const float* r1 = &big[4 * ((size_t)(y0 + 1) * BW + x0) + c];
		out[c] = (r0[0] * (1 - tx) + r0[4] * tx) * (1 - ty) + (r1[0] * (1 - tx) + r1[4] * tx) * ty;
	}
}

struct FgFrame {
	std::vector<uint8_t> bgra;      // the picture, as the renderer's B8G8R8A8 one
	std::vector<float> truthX, truthY;
	std::vector<uint8_t> known;     // FgCounted, FgInFence, FgDetail, FgEdge, FgUncovered
};

// Step t of a scene: the picture, and the true vector of each of its pixels. The window
// starts where its whole travel stays in the middle of the big picture.
void MakeFgFrame(const std::vector<float>& big, int BW, int BH, int W, int H, const FgScene& s, float t, FgFrame& f)
{
	f.bgra.assign(4 * (size_t)W * H, 0);
	f.truthX.assign((size_t)W * H, 0);
	f.truthY.assign((size_t)W * H, 0);
	f.known.assign((size_t)W * H, 0);
	const float travelX = s.vx * (kFgSteps - 1), travelY = s.vy * (kFgSteps - 1);
	const float ox = (BW - W - travelX) * 0.5f + s.vx * t, oy = (BH - H - travelY) * 0.5f + s.vy * t;
	const int margin = (int)std::ceil(std::max(std::abs(s.vx), std::abs(s.vy))) + 16;
	const int objX = W / 4 + (int)(kFgObjectVX * t), objY = H / 4 + (int)(kFgObjectVY * t);   // the object, now
	const int objPX = objX - kFgObjectVX, objPY = objY - kFgObjectVY;                       // and a picture before
	const int fenceY0 = H / 2, fenceY1 = H / 2 + H / 6;                                       // the band, in the window
	std::vector<uint8_t> luma((size_t)W * H);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const size_t i = (size_t)y * W + x;
			float rgba[4];
			FgSample(big, BW, BH, ox + x, oy + y, rgba);
			bool inObject = false;
			if (s.bObject && x >= objX && x < objX + kFgObjectW && y >= objY && y < objY + kFgObjectH) {
				// A part of the picture from far off, carried along.
				FgSample(big, BW, BH, (float)(BW - kFgObjectW - 64 + (x - objX)), (float)(BH - kFgObjectH - 64 + (y - objY)), rgba);
				inObject = true;
			}
			bool inFence = false;
			if (s.bFence && y >= fenceY0 && y < fenceY1) {
				// Bars fixed to the picture, so they pan with it: their phase follows the content.
				const float u = ox + x;
				const float bar = std::fmod(u, (float)kFgFencePeriod) < 3.0f ? 0.85f : 0.15f;
				rgba[0] = rgba[1] = rgba[2] = 0.5f * rgba[1] + 0.5f * bar;
				inFence = true;
			}
			for (int c = 0; c < 3; c++) {
				f.bgra[4 * i + 2 - c] = (uint8_t)std::lround(std::clamp(rgba[c], 0.0f, 1.0f) * 255);
			}
			f.bgra[4 * i + 3] = 255;
			luma[i] = (uint8_t)((54 * f.bgra[4 * i + 2] + 183 * f.bgra[4 * i + 1] + 19 * f.bgra[4 * i]) >> 8);

			// Content at x now was at x + v a picture before: current -> previous.
			const bool inside = x >= margin && x < W - margin && y >= margin && y < H - margin;
			uint8_t k = 0;
			if (s.bObject) {
				const bool wasObject = x >= objPX && x < objPX + kFgObjectW && y >= objPY && y < objPY + kFgObjectH;
				const bool nearEdge = x >= objX - 2 && x < objX + kFgObjectW + 2 && y >= objY - 2 && y < objY + kFgObjectH + 2
					&& !(x >= objX + 2 && x < objX + kFgObjectW - 2 && y >= objY + 2 && y < objY + kFgObjectH - 2);
				const bool nearOld = x >= objPX - 2 && x < objPX + kFgObjectW + 2 && y >= objPY - 2 && y < objPY + kFgObjectH + 2
					&& !(x >= objPX + 2 && x < objPX + kFgObjectW - 2 && y >= objPY + 2 && y < objPY + kFgObjectH - 2);
				if (inObject) {
					f.truthX[i] = -(float)kFgObjectVX;
					f.truthY[i] = -(float)kFgObjectVY;
					k = (inside && !nearEdge) ? FgCounted : 0;
				} else if (wasObject) {
					// Uncovered: it was not in the picture before. Its truth is the background's,
					// still, which is what a generator should be given there.
					k = (!nearEdge && !nearOld) ? FgUncovered : 0;
				} else {
					k = (inside && !nearEdge) ? FgCounted : (!inside ? FgEdge : 0);
				}
			} else {
				f.truthX[i] = s.vx;
				f.truthY[i] = s.vy;
				const float px = x + s.vx, py = y + s.vy;   // where it was, in the window before
				const bool wasIn = px >= 1 && px < W - 2 && py >= 1 && py < H - 2;
				k = inside ? FgCounted : (wasIn ? FgEdge : 0);
			}
			if (s.bFence && (y < fenceY0 + 2 || y >= fenceY1 - 2) && y >= fenceY0 - 2 && y < fenceY1 + 2) {
				k = 0;   // the band's own edges
			}
			if (k == FgCounted && inFence) {
				k |= FgInFence;
			}
			f.known[i] = k;
		}
	}
	for (int y = 1; y < H - 1; y++) {
		for (int x = 1; x < W - 1; x++) {
			const size_t i = (size_t)y * W + x;
			if (!(f.known[i] & FgCounted)) {
				continue;
			}
			int lo = 255, hi = 0;
			for (int j = -1; j <= 1; j++) {
				for (int k = -1; k <= 1; k++) {
					const int v = luma[i + (ptrdiff_t)j * W + k];
					lo = std::min(lo, v);
					hi = std::max(hi, v);
				}
			}
			if (hi - lo >= kFgDetailLevels) {
				f.known[i] |= FgDetail;
			}
		}
	}
}

// The picture as PQ HDR10 in R10G10B10A2, as the renderer hands an HDR picture on: its SDR
// light (gamma 2.4) at 203 nits for the white, in BT.2020 primaries.
std::vector<uint32_t> ToPq(const std::vector<uint8_t>& bgra)
{
	static float lut[256];
	static bool bLut = false;
	if (!bLut) {
		for (int v = 0; v < 256; v++) {
			lut[v] = 203.0f * std::pow(v / 255.0f, 2.4f);
		}
		bLut = true;
	}
	auto pq = [](float nits) {
		const double m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
		const double y = std::pow(std::max(nits, 0.0f) / 10000.0, m1);
		return (uint32_t)std::lround(std::clamp(std::pow((c1 + c2 * y) / (1 + c3 * y), m2), 0.0, 1.0) * 1023.0);
	};
	std::vector<uint32_t> out(bgra.size() / 4);
	for (size_t i = 0; i < out.size(); i++) {
		const float r = lut[bgra[4 * i + 2]], g = lut[bgra[4 * i + 1]], b = lut[bgra[4 * i]];
		const float R = 0.6274f * r + 0.3293f * g + 0.0433f * b;
		const float G = 0.0691f * r + 0.9195f * g + 0.0114f * b;
		const float B = 0.0164f * r + 0.0880f * g + 0.8956f * b;
		out[i] = pq(R) | (pq(G) << 10) | (pq(B) << 20) | (3u << 30);
	}
	return out;
}

// A picture at half size, each pixel the mean of its 2x2.
std::vector<uint8_t> HalfBgra(const std::vector<uint8_t>& bgra, int W, int H)
{
	const int w = W / 2, h = H / 2;
	std::vector<uint8_t> out(4 * (size_t)w * h);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			for (int c = 0; c < 4; c++) {
				const size_t a = 4 * ((size_t)(2 * y) * W + 2 * x) + c, b = a + 4 * (size_t)W;
				out[4 * ((size_t)y * w + x) + c] = (uint8_t)((bgra[a] + bgra[a + 4] + bgra[b] + bgra[b + 4] + 2) / 4);
			}
		}
	}
	return out;
}

struct FgErrors {
	std::vector<float> all, detail, edge, uncovered, fence;
	void Add(const FgFrame& f, const std::vector<float>& vx, const std::vector<float>& vy)
	{
		for (size_t i = 0; i < f.known.size(); i++) {
			const uint8_t k = f.known[i];
			if (!k) {
				continue;
			}
			const float e = std::hypot(vx[i] - f.truthX[i], vy[i] - f.truthY[i]);
			if (k & FgCounted) {
				all.push_back(e);
			}
			if (k & FgDetail) {
				detail.push_back(e);
			}
			if (k & FgEdge) {
				edge.push_back(e);
			}
			if (k & FgUncovered) {
				uncovered.push_back(e);
			}
			if (k & FgInFence) {
				fence.push_back(e);
			}
		}
	}
	static double Mean(const std::vector<float>& e)
	{
		double s = 0;
		for (float v : e) {
			s += v;
		}
		return e.empty() ? -1 : s / e.size();
	}
	static double Off(const std::vector<float>& e)
	{
		size_t n = 0;
		for (float v : e) {
			n += v > 1.0f;
		}
		return e.empty() ? -1 : 100.0 * n / e.size();
	}
};

void FgCell(double v)
{
	if (v < 0) {
		Out("%9s", "-");
	} else {
		Out("%9.3f", v);
	}
}

// One configuration: the scenes at W x H, the sources measuring at mW x mH (the picture
// halved when smaller, their vectors scaled back up), the pictures SDR or PQ.
struct FgConfig {
	const char* what;
	int W, H, BW, BH, mW, mH;
	UINT encoding;
};

struct FgSummary {
	double mean[SrcCount] = {}, detail[SrcCount] = {}, edge[SrcCount] = {};
	int n[SrcCount] = {};
	double ms[SrcCount];
	FgSummary() { std::fill(std::begin(ms), std::end(ms), -1.0); }
};

bool RunFgScenes(ID3D11Device* dev, ID3D11DeviceContext* ctx, IWICImagingFactory* factory, CStabilizerPasses& sp, CFgPasses& fp,
	const FgConfig& cfg, FgSummary& sum)
{
	std::vector<float> big;
	std::string error;
	if (!LoadPicture(factory, L"upscale_refs\\4K1.png", cfg.BW, cfg.BH, big, error)) {
		Check(false, ("the picture: " + error).c_str());
		return false;
	}
	CFgSources src;
	const bool bCreated = src.Create(dev, ctx, sp, cfg.mW, cfg.mH, cfg.encoding, error);
	Check(bCreated, std::format("every source at {}x{}{}", cfg.mW, cfg.mH, bCreated ? "" : ": " + error).c_str());
	if (!bCreated) {
		return false;
	}
	if (!src.bFlow) {
		Out("  Optical Flow: %S\n", src.raw.GetStatusLine().c_str());
	}
	const bool bScaled = cfg.mW != cfg.W;
	FgField up;
	if (bScaled && !up.Create(dev, cfg.W, cfg.H, DXGI_FORMAT_R16G16_FLOAT)) {
		Check(false, "the scaled field");
		return false;
	}
	Tex2D_t frames[2];
	const DXGI_FORMAT format = cfg.encoding ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
	for (Tex2D_t& t : frames) {
		if (FAILED(t.Create(dev, format, cfg.mW, cfg.mH, Tex2D_DefaultShader))) {
			Check(false, "the pictures' textures");
			return false;
		}
	}

	Out("\n  %s; endpoint error in pixels: the mean where the truth is known, the share more than a pixel off,\n"
		"  the mean where there is detail, along the picture's edges, where an object uncovers and in the bars\n", cfg.what);
	Out("  %-22s %-20s %9s %9s %9s %9s %9s %9s\n", "", "", "mean", "> 1 px %", "detail", "edges", "uncovered", "bars");
	for (const FgScene& s : kFgScenes) {
		FgErrors e[SrcCount];
		src.Reset();
		FgFrame f;
		bool bRead = true;
		for (int t = 0; t < kFgSteps && bRead; t++) {
			MakeFgFrame(big, cfg.BW, cfg.BH, cfg.W, cfg.H, s, (float)t, f);
			const std::vector<uint8_t> pic = bScaled ? HalfBgra(f.bgra, cfg.W, cfg.H) : f.bgra;
			const int cur = t & 1;
			if (cfg.encoding) {
				const std::vector<uint32_t> pq = ToPq(pic);
				ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, pq.data(), 4 * cfg.mW, 0);
			} else {
				ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, pic.data(), 4 * cfg.mW, 0);
			}
			src.Measure(dev, ctx, fp, frames[cur].pShaderResource, t ? frames[1 - cur].pShaderResource.p : nullptr);
			if (t < kFgSettle) {
				continue;
			}
			for (int k = 0; k < SrcCount && bRead; k++) {
				ID3D11Texture2D* field = src.Field((FgSource)k);
				if (!field) {
					continue;
				}
				if (bScaled) {
					CFgPasses::Constants c;
					c.size[0] = cfg.W;
					c.size[1] = cfg.H;
					c.srcSize[0] = cfg.mW;
					c.srcSize[1] = cfg.mH;
					fp.Run(ctx, CFgPasses::Upscale, { nullptr, nullptr, src.View(dev, field) }, up.uav, 0, c);
					field = up.tex;
				}
				std::vector<float> vx, vy;
				bRead = ReadField(dev, ctx, field, cfg.W, cfg.H, vx, vy);
				if (bRead) {
					e[k].Add(f, vx, vy);
				}
			}
		}
		Check(bRead, (std::string("the vectors read back: ") + s.name).c_str());
		Check(src.aegisChecked > 0 && src.aegisDiffering == 0, std::format("Edge Aegis, the filter's, as the R/F row's passes on the same fields: "
			"{} pictures of {} differ ({})", src.aegisDiffering, src.aegisChecked, s.name).c_str());
		const bool bMoving = s.vx != 0 || s.vy != 0 || s.bObject;
		for (int k = 0; k < SrcCount; k++) {
			if (!src.Field((FgSource)k)) {
				continue;
			}
			Out("  %-22s %-20s", k == 0 ? s.name : "", kFgSourceNames[k]);
			FgCell(FgErrors::Mean(e[k].all));
			FgCell(FgErrors::Off(e[k].all));
			FgCell(FgErrors::Mean(e[k].detail));
			FgCell(FgErrors::Mean(e[k].edge));
			FgCell(FgErrors::Mean(e[k].uncovered));
			FgCell(FgErrors::Mean(e[k].fence));
			Out("\n");
			if (bMoving) {
				sum.mean[k] += FgErrors::Mean(e[k].all);
				sum.detail[k] += FgErrors::Mean(e[k].detail);
				const double edge = FgErrors::Mean(e[k].edge);
				sum.edge[k] += edge > 0 ? edge : 0;
				sum.n[k]++;
			}
		}

		// The cost, on the 48 px pan: the last two pictures in turn, each source alone.
		if (s.vx == 48.0f) {
			int turn = 0;
			ID3D11ShaderResourceView* const pic[2] = { frames[0].pShaderResource, frames[1].pShaderResource };
			if (src.bFlow) {
				sum.ms[SrcRaw] = GpuMs(dev, ctx, 20, [&] { src.raw.PrepareMotion(ctx, pic[turn ^= 1]); });
				sum.ms[SrcSR] = GpuMs(dev, ctx, 20, [&] { src.sr.PrepareMotion(ctx, pic[turn ^= 1]); });
				sum.ms[SrcNR] = GpuMs(dev, ctx, 20, [&] { src.nr.PrepareMotion(ctx, pic[turn ^= 1]); });
				sum.ms[SrcCombined] = GpuMs(dev, ctx, 20, [&] { turn ^= 1; src.Combine(dev, ctx, fp, pic[turn], pic[1 - turn]); });
				sum.ms[SrcSRRF] = GpuMs(dev, ctx, 20, [&] {
					turn ^= 1;
					src.RefineFill(ctx, fp, pic[turn], pic[1 - turn], src.View(dev, src.sr.GetMotionVectors()), src.View(dev, src.srBack.GetMotionVectors()), src.rf[1]);
				});
				sum.ms[SrcRawRF] = sum.ms[SrcSRRF];
				sum.ms[SrcCam] = GpuMs(dev, ctx, 20, [&] { src.cam.PrepareMotion(ctx, pic[turn ^= 1]); });
				sum.ms[SrcProof] = GpuMs(dev, ctx, 20, [&] { src.proof.PrepareMotion(ctx, pic[turn ^= 1]); });
				sum.ms[SrcProofRaw] = GpuMs(dev, ctx, 20, [&] {
					turn ^= 1;
					fp.Run(ctx, CFgPasses::Combine, { pic[turn], pic[1 - turn], src.View(dev, src.proof.GetMotionVectors()),
						src.View(dev, src.raw.GetMotionVectors()) }, src.proofRaw.uav, 0, src.Constants());
				});
				sum.ms[SrcProofEcho] = sum.ms[SrcCamRaw] = sum.ms[SrcProofRaw];
				sum.ms[SrcProofRF] = sum.ms[SrcProofRawRF] = sum.ms[SrcCamRawRF] = sum.ms[SrcSRRF];
				sum.ms[SrcProofRawRF1] = GpuMs(dev, ctx, 20, [&] {
					turn ^= 1;
					src.RefineFill(ctx, fp, pic[turn], pic[1 - turn], src.proofRaw.srv, nullptr, src.rf[5]);
				});
			}
			sum.ms[SrcEcho] = GpuMs(dev, ctx, 20, [&] { turn ^= 1; src.echo.Measure(ctx, pic[turn], pic[1 - turn], cfg.encoding, 203.0f); });
			sum.ms[SrcEchoRF] = sum.ms[SrcSRRF];
			sum.ms[SrcEchoPair] = GpuMs(dev, ctx, 20, [&] {
				turn ^= 1;
				src.pairForward.Prime(ctx, pic[1 - turn], cfg.encoding, 203.0f);
				src.pairForward.Measure(ctx, pic[turn], pic[1 - turn], cfg.encoding, 203.0f);
			});
			sum.ms[SrcEchoPairEA] = GpuMs(dev, ctx, 20, [&] {
				turn ^= 1;
				src.aegis.Run(ctx, pic[turn], pic[1 - turn], src.pairForward.MotionView(), src.pairBack.MotionView(), cfg.encoding, 203.0f);
			});
			sum.ms[SrcEchoPairEAHalf] = GpuMs(dev, ctx, 20, [&] {
				turn ^= 1;
				src.aegisHalf.Run(ctx, pic[turn], pic[1 - turn], src.pairForward.MotionView(), src.pairBack.MotionView(), cfg.encoding, 203.0f, true);
			});
			for (int e = 0; e < 3; e++) {
				sum.ms[SrcEchoS1 + e] = GpuMs(dev, ctx, 20, [&] {
					turn ^= 1;
					src.pairScale[e].Prime(ctx, pic[1 - turn], cfg.encoding, 203.0f);
					src.pairScale[e].Measure(ctx, pic[turn], pic[1 - turn], cfg.encoding, 203.0f);
				});
			}
		}
	}
	return true;
}

void FgSummaryLines(const FgConfig& cfg, const FgSummary& sum)
{
	Out("\n  %s, over the scenes that move: mean error, where there is detail, along the edges; the GPU a picture\n", cfg.what);
	for (int k = 0; k < SrcCount; k++) {
		if (!sum.n[k]) {
			continue;
		}
		Out("  %-20s %8.3f %8.3f %8.3f   ", kFgSourceNames[k], sum.mean[k] / sum.n[k], sum.detail[k] / sum.n[k], sum.edge[k] / sum.n[k]);
		switch (k) {
		case SrcCombined: Out("+%.2f ms (OF cleaned and EchoStorm, then this pass)\n", sum.ms[k]); break;
		case SrcProofRaw: Out("+%.2f ms (OF proved and raw, then this pass)\n", sum.ms[k]); break;
		case SrcCamRaw: Out("+%.2f ms (OF camera and raw, then this pass)\n", sum.ms[k]); break;
		case SrcProofRawRF1: Out("+%.2f ms (the two passes, no backward field)\n", sum.ms[k]); break;
		case SrcProofEcho: Out("+%.2f ms (OF proved and EchoStorm, then this pass)\n", sum.ms[k]); break;
		case SrcRawRF: case SrcSRRF: case SrcProofRF: case SrcProofRawRF: case SrcCamRawRF:
			Out("+%.2f ms (the two passes; the backward field comes with the flow)\n", sum.ms[k]);
			break;
		case SrcEchoRF: Out("+%.2f ms (the two passes) + EchoStorm once more, backward\n", sum.ms[k]); break;
		case SrcEchoPair: case SrcEchoS1: case SrcEchoS2: case SrcEchoS4: Out("%.2f ms (from nothing on each pair)\n", sum.ms[k]); break;
		case SrcEchoPairEA: Out("+%.2f ms (Edge Aegis alone; EchoStorm backward besides)\n", sum.ms[k]); break;
		case SrcEchoPairEAHalf: Out("+%.2f ms (Edge Aegis at half resolution alone; EchoStorm backward besides)\n", sum.ms[k]); break;
		case SrcZero: Out("\n"); break;
		default: Out("%.2f ms\n", sum.ms[k]); break;
		}
	}
}

// ---- the film ---------------------------------------------------------------------------

// PSNR of the colour channels of a (BGRA, or RGBA with bSwap) against b (BGRA), over the
// whole picture, inside a band of `band` pixels along its edges, or within it.
double FgPsnr(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int W, int H, bool bSwap, int region, int band)
{
	double sum = 0;
	size_t n = 0;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const bool inBand = x < band || x >= W - band || y < band || y >= H - band;
			if ((region == 1 && inBand) || (region == 2 && !inBand)) {
				continue;
			}
			const size_t p = 4 * ((size_t)y * W + x);
			for (int ch = 0; ch < 3; ch++) {
				const double d = (double)a[p + (bSwap ? 2 - ch : ch)] - (double)b[p + ch];
				sum += d * d;
				n++;
			}
		}
	}
	const double mse = n ? sum / n : 0;
	return mse > 0 ? 10.0 * std::log10(255.0 * 255.0 / mse) : 99.0;
}

std::vector<uint8_t> ToBgra(const std::vector<float>& rgba)
{
	std::vector<uint8_t> out(rgba.size());
	for (size_t i = 0; i < rgba.size(); i += 4) {
		for (int c = 0; c < 3; c++) {
			out[i + 2 - c] = (uint8_t)std::lround(std::clamp(rgba[i + c], 0.0f, 1.0f) * 255);
		}
		out[i + 3] = 255;
	}
	return out;
}

struct FgFilmScore {
	double made[3] = {}, edge[3] = {}, inner[3] = {}, warp = 0;
	int n = 0;
	double cutMade = 0;
	int cuts = 0;
};

// A film grain added to every picture the sources and EchoFG are given, a new one each (AddFilmGrain,
// as the DLAA bench has it, read off four grained films); what EchoFG makes is then measured
// against the picture truly between as it was before the grain, the structure a generator can get
// right, the grain no generator can foresee.
struct FgGrain {
	const char* name = nullptr;
	float sigma = 0, size = 0;
};

// The film at W x H, one picture in `step` given to the sources, EchoFG making the ones
// between from each source's vectors, or OccFGv2 (--fgocc2).
bool RunFgFilm(ID3D11Device* dev, ID3D11DeviceContext* ctx, IWICImagingFactory* factory, CStabilizerPasses& sp, CFgPasses& fp,
	int W, int H, int step, const std::vector<FgSource>& which, const FgGrain& grain = {})
{
	const wchar_t* const root = g_fgFilm.c_str();
	std::vector<std::wstring> segments;
	for (int i = 1; i <= 16; i++) {
		const std::wstring dir = std::format(L"{}\\seg{}", root, i);
		if (GetFileAttributesW((dir + L"\\f001.png").c_str()) != INVALID_FILE_ATTRIBUTES) {
			segments.push_back(dir);
		}
	}
	if (segments.empty()) {
		Out("\n  (no film: %S\\seg1.. holds none)\n", g_fgFilm.c_str());
		return true;
	}
	std::string error;
	CFgSources src;
	if (!src.Create(dev, ctx, sp, W, H, 0, error)) {
		Check(false, ("the sources for the film: " + error).c_str());
		return false;
	}
	std::vector<std::unique_ptr<CEchoSynth11>> synth(SrcCount);
	for (FgSource k : which) {
		synth[k] = std::make_unique<CEchoSynth11>();
		synth[k]->SetJudged(g_fgOcc2);
		if (!synth[k]->Init(dev) || !synth[k]->Ensure(dev, W, H)) {
			Check(false, ("EchoFG: " + std::string(CW2A(synth[k]->Status().c_str()))).c_str());
			return false;
		}
	}
	Tex2D_t frames[2], out;
	CComPtr<ID3D11UnorderedAccessView> outUav;
	FgField warped;
	bool ok = SUCCEEDED(frames[0].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
		&& SUCCEEDED(frames[1].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
		&& SUCCEEDED(out.Create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, W, H, Tex2D_DefaultShaderRTargetUAV))
		&& SUCCEEDED(dev->CreateUnorderedAccessView(out.pTexture, nullptr, &outUav))
		&& warped.Create(dev, W, H, DXGI_FORMAT_R8G8B8A8_UNORM);
	if (!ok) {
		Check(false, "the film's textures");
		return false;
	}
	const int truths = step - 1;
	const int band = 64 * W / 1920;
	FgFilmScore score[SrcCount], blend;
	int pairs = 0, cutPairs = 0;
	for (size_t seg = 0; seg < segments.size(); seg++) {
		const std::wstring& dir = segments[seg];
		// The pictures, and where a cut lies: a step of the mean luma difference past 20. With a
		// grain, pics are the grained ones and clean the truth.
		std::vector<std::vector<uint8_t>> pics, clean;
		for (int i = 1;; i++) {
			const std::wstring path = std::format(L"{}\\f{:03}.png", dir, i);
			if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
				break;
			}
			std::vector<float> rgba;
			if (!LoadPicture(factory, path.c_str(), W, H, rgba, error)) {
				Check(false, ("a film picture: " + error).c_str());
				return false;
			}
			if (grain.sigma > 0) {
				clean.push_back(ToBgra(rgba));
				AddFilmGrain(rgba, W, H, grain.sigma, grain.size, 0x46470000u + 7919u * (uint32_t)seg + 97u * (uint32_t)i);
			}
			pics.push_back(ToBgra(rgba));
		}
		const std::vector<std::vector<uint8_t>>& truthPics = grain.sigma > 0 ? clean : pics;
		std::vector<bool> cutAfter(pics.size(), false);
		for (size_t i = 0; i + 1 < pics.size(); i++) {
			double d = 0;
			for (size_t p = 0; p < truthPics[i].size(); p += 16) {
				d += std::abs((int)truthPics[i][p + 1] - (int)truthPics[i + 1][p + 1]);
			}
			cutAfter[i] = d / (truthPics[i].size() / 16) > 20.0;
		}
		src.Reset();
		for (size_t i = 0, n = 0; i < pics.size(); i += step, n++) {
			const int cur = n & 1;
			ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, pics[i].data(), 4 * W, 0);
			src.Measure(dev, ctx, fp, frames[cur].pShaderResource, n ? frames[1 - cur].pShaderResource.p : nullptr);
			if (!n) {
				continue;
			}
			const size_t a = i - step;
			bool bCut = false;
			for (size_t j = a; j < i; j++) {
				bCut = bCut || cutAfter[j];
			}
			(bCut ? cutPairs : pairs)++;
			for (int m = 1; m <= truths; m++) {
				const float t = (float)m / step;
				const std::vector<uint8_t>& truth = truthPics[a + m];
				// The plain blend, weighted by where the picture lies between the two.
				std::vector<uint8_t> mix(truth.size());
				for (size_t p = 0; p < mix.size(); p++) {
					mix[p] = (uint8_t)std::lround((1.0f - t) * pics[a][p] + t * pics[i][p]);
				}
				FgFilmScore& b = blend;
				if (bCut) {
					b.cutMade += FgPsnr(mix, truth, W, H, false, 0, band);
				} else {
					b.made[m - 1] += FgPsnr(mix, truth, W, H, false, 0, band);
					b.edge[m - 1] += FgPsnr(mix, truth, W, H, false, 2, band);
					b.inner[m - 1] += FgPsnr(mix, truth, W, H, false, 1, band);
				}
				for (FgSource k : which) {
					ID3D11Texture2D* field = src.Field(k);
					if (!field) {
						continue;
					}
					std::vector<uint8_t> made;
					const bool bMade = synth[k]->Make(ctx, frames[1 - cur].pShaderResource, frames[cur].pShaderResource, src.View(dev, field),
						outUav, t, 0, 203.0f, 0.6f, 0.0f) && ReadTexture(dev, ctx, out.pTexture, 4, made);
					if (!bMade) {
						Check(false, (std::string("EchoFG from ") + kFgSourceNames[k]).c_str());
						return false;
					}
					FgFilmScore& s = score[k];
					if (bCut) {
						s.cutMade += FgPsnr(made, truth, W, H, true, 0, band);
						continue;
					}
					s.made[m - 1] += FgPsnr(made, truth, W, H, true, 0, band);
					s.edge[m - 1] += FgPsnr(made, truth, W, H, true, 2, band);
					s.inner[m - 1] += FgPsnr(made, truth, W, H, true, 1, band);
					if (step == 2) {
						CFgPasses::Constants c;
						c.size[0] = W;
						c.size[1] = H;
						c.mode = 1;
						fp.Run(ctx, CFgPasses::Warp, { frames[cur].pShaderResource, frames[1 - cur].pShaderResource, src.View(dev, field) }, warped.uav, 2, c);
						std::vector<uint8_t> w;
						if (ReadTexture(dev, ctx, warped.tex, 4, w)) {
							s.warp += FgPsnr(w, truth, W, H, true, 0, band);
						}
					}
				}
			}
		}
	}
	// What the filter's Camera + raw costs a pair, on the last two pictures in turn: Optical Flow both
	// ways and the camera field, the three fields drawn, the merge and Edge Aegis; and the last two
	// alone (a field is drawn once a picture), at the picture's size and at half of it. Optical Flow
	// alone as this file's raw row has it, for scale.
	double filterMs = -1, filterHalfMs = -1, mergeMs = -1, mergeHalfMs = -1, rawMs = -1;
	if (std::find(which.begin(), which.end(), SrcFilterMerged) != which.end()) {
		const double differing = src.mergeVectors ? 100.0 * src.mergeDiffering / src.mergeVectors : 100.0;
		Check(src.mergeChecked > 0 && differing < 1.0, std::format("Camera + raw, the filter's merge and Edge Aegis, beside this file's "
			"Combine and R/F passes on the same fields: {:.3f} % of the vectors differ, {} pictures", differing, src.mergeChecked).c_str());
		if (src.bFlow) {
			int turn = 0;
			ID3D11ShaderResourceView* const pic[2] = { frames[0].pShaderResource, frames[1].pShaderResource };
			CMotionStage::Work work;
			work.bClean = true;
			work.bCut = true;
			filterMs = GpuMs(dev, ctx, 20, [&] {
				turn ^= 1;
				src.filterStage.Measure(ctx, pic[turn], work);
				src.FilterMerged(ctx, pic[turn], pic[1 - turn]);
			});
			filterHalfMs = GpuMs(dev, ctx, 20, [&] {
				turn ^= 1;
				src.filterStage.Measure(ctx, pic[turn], work);
				src.FilterMerged(ctx, pic[turn], pic[1 - turn], true);
			});
			mergeMs = GpuMs(dev, ctx, 20, [&] { turn ^= 1; src.FilterMerged(ctx, pic[turn], pic[1 - turn]); });
			mergeHalfMs = GpuMs(dev, ctx, 20, [&] { turn ^= 1; src.FilterMerged(ctx, pic[turn], pic[1 - turn], true); });
			rawMs = GpuMs(dev, ctx, 20, [&] { src.raw.PrepareMotion(ctx, pic[turn ^= 1]); });
		}
	}
	Out("\n  The film at %dx%d, one picture in %d played%s: %zu stretches, %d pairs (and %d a cut lies between, apart);\n"
		"  luma and colour PSNR of the picture EchoFG makes from each source's vectors against the one truly there%s,\n"
		"  over the whole picture, along its edges (%d px) and inside them%s\n", W, H, step,
		grain.sigma > 0 ? std::format(", {} added (deviation {:.3f}, {:.1f} px)", grain.name, grain.sigma, grain.size).c_str() : "",
		segments.size(), pairs, cutPairs, grain.sigma > 0 ? " before the grain" : "", band,
		step == 2 ? "; then the two pictures met half way along the vectors alone" : "");
	Out("  %-20s", "");
	for (int m = 1; m <= truths; m++) {
		Out("   at %d/%d: whole    edges   inside", m, step);
	}
	Out("%s   across a cut\n", step == 2 ? "   half way" : "");
	auto row = [&](const char* name, const FgFilmScore& s, bool bWarp) {
		Out("  %-20s", name);
		for (int m = 0; m < truths; m++) {
			Out("        %8.2f %8.2f %8.2f", pairs ? s.made[m] / pairs : 0, pairs ? s.edge[m] / pairs : 0, pairs ? s.inner[m] / pairs : 0);
		}
		if (step == 2) {
			if (bWarp) {
				Out("   %8.2f", pairs ? s.warp / pairs : 0);
			} else {
				Out("   %8s", "");
			}
		}
		Out("   %8.2f\n", cutPairs ? s.cutMade / (cutPairs * truths) : 0);
	};
	for (FgSource k : which) {
		if (src.Field(k)) {
			row(kFgSourceNames[k], score[k], true);
		}
	}
	row("plain blend", blend, false);
	if (filterMs >= 0) {
		Out("  GPU time a pair: the filter's Camera + raw %.2f ms, of which the merge and Edge Aegis %.2f; with Edge Aegis\n"
			"  at half resolution %.2f, of which %.2f; Optical Flow raw alone %.2f\n", filterMs, mergeMs, filterHalfMs, mergeHalfMs, rawMs);
	}
	return true;
}

} // namespace

static int RunFgMotion(ID3D11Device* dev, ID3D11DeviceContext* ctx, bool bFilmOnly, bool bScenesOnly, bool bEdgeAegisOnly,
	bool bEchoScaleOnly, bool bCameraOnly, bool bGrainOnly, bool bCombineOnly)
{
	Head("The motion frame generation is given: every source against the truth, and where it is measured");
	g_report = _wfopen(L"temporal_results_fgmotion.txt", L"w");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	std::string error;
	CStabilizerPasses sp;
	CFgPasses fp;
	const bool bReady = factory && sp.Init(dev, error) && fp.Init(dev, error);
	Check(bReady, ("the stabilizer's and the bench's passes" + (bReady ? std::string() : ": " + error)).c_str());
	int rc = bReady ? 0 : 1;
	if (bReady && !bFilmOnly) {
		const FgConfig configs[] = {
			{ "1920x1080, SDR", 1920, 1080, 3840, 2160, 1920, 1080, 0 },
			{ "1920x1080, PQ HDR10", 1920, 1080, 3840, 2160, 1920, 1080, 2 },
			{ "3840x2160 (the frame enlarged 1.25 times)", 3840, 2160, 4800, 2700, 3840, 2160, 0 },
			{ "3840x2160 measured at 1920x1080, scaled up", 3840, 2160, 4800, 2700, 1920, 1080, 0 },
		};
		FgSummary sums[std::size(configs)];
		for (size_t c = 0; c < std::size(configs) && !rc; c++) {
			rc = RunFgScenes(dev, ctx, factory, sp, fp, configs[c], sums[c]) ? 0 : 1;
		}
		for (size_t c = 0; c < std::size(configs) && !rc; c++) {
			FgSummaryLines(configs[c], sums[c]);
		}
	}
	if (!rc && bCombineOnly) {
		// --fgcombine: the proved field given the raw vectors where they match better, through Edge
		// Aegis with the backward field and without; the camera model's unproved the same way. What
		// the filter's choice of EchoFG's motion is made on: clean at 1080p, heavy grain at 1080p and 4K.
		const std::vector<FgSource> combos = { SrcRaw, SrcCam, SrcProof, SrcProofRaw, SrcProofRawRF, SrcProofRawRF1, SrcCamRaw,
			SrcCamRawRF, SrcFilterMerged, SrcFilterMergedHalf, SrcZero };
		const FgGrain grainHeavy = { "heavy film grain", 0.018f, 1.1f };
		rc = (RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, combos)
			&& RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, combos, grainHeavy)
			&& RunFgFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2, combos, grainHeavy)) ? 0 : 1;
	} else if (!rc && bCameraOnly) {
		// --fgcamera: the camera model's vectors, proved or not, through Edge Aegis and given the raw
		// measure where something moves, against what EchoFG stands on today; in the filter's cells.
		const std::vector<FgSource> cams = { SrcRaw, SrcSR, SrcCam, SrcProof, SrcRawRF, SrcProofRF, SrcProofRaw, SrcProofRawRF,
			SrcProofEcho, SrcEchoPair, SrcEchoPairEA, SrcZero };
		// Then grained as the DLAA bench grains its film: what the cleaning is for.
		const FgGrain grainFilm = { "film grain", 0.012f, 0.8f }, grainHeavy = { "heavy film grain", 0.018f, 1.1f };
		const bool bClean = bGrainOnly
			|| (RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, cams) && RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 4, cams)
				&& RunFgFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2, cams));
		rc = (bClean && RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, cams, grainFilm)
			&& RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, cams, grainHeavy)
			&& RunFgFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2, cams, grainHeavy)) ? 0 : 1;
	} else if (!rc && bEchoScaleOnly) {
		// --fgechoscale: EchoStorm on the pair at each analysis scale the slider can give it, EchoFG
		// in the filter's cells, on the film at 1080p and at 4K.
		const std::vector<FgSource> scales = { SrcEchoS1, SrcEchoS2, SrcEchoS4 };
		rc = (RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, scales)
			&& RunFgFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2, scales)) ? 0 : 1;
	} else if (!rc && bEdgeAegisOnly) {
		// --fgea: Edge Aegis as the frame maker runs it, whole and at half resolution, on the film at 4K.
		const std::vector<FgSource> ea = { SrcEchoPair, SrcEchoPairEA, SrcEchoPairEAHalf };
		rc = RunFgFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2, ea) ? 0 : 1;
	} else if (!rc && !bScenesOnly) {
		const std::vector<FgSource> all = { SrcRaw, SrcSR, SrcNR, SrcEcho, SrcCombined, SrcRawRF, SrcSRRF, SrcEchoRF, SrcEchoPair, SrcEchoPairEA,
			SrcEchoPairEAHalf, SrcZero };
		const std::vector<FgSource> main = { SrcSR, SrcEcho, SrcCombined, SrcSRRF, SrcEchoPair, SrcEchoPairEA, SrcEchoPairEAHalf, SrcZero };
		rc = (RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2, all) && RunFgFilm(dev, ctx, factory, sp, fp, 1920, 1080, 4, main)
			&& RunFgFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2, main)) ? 0 : 1;
	}
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	factory.Release();   // before COM goes: released after it, it took the harness down at its exit
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return rc;
}

// ---- the variants: what else the motion could be ------------------------------------------
//
// --tfgmotion --fgvariants: Optical Flow run otherwise than the filter runs it -- on the
// picture at another size, a vector for each 2 or each pixel instead of each 4, its slow
// preset, its frame blurred as DLSS SR has it, without the last picture's flow to start
// from -- and the Combined built on the raw vectors as well as on the cleaned ones, against
// the truth as the sources above are: the synthetic scenes at 1920x1080 and 3840x2160, and
// EchoFG on the film, cells of 4 above 2560 pixels as the filter makes them.

namespace {

struct FgVariant {
	enum Kind { Flow, Echo, Combine };
	std::string name;
	Kind kind = Flow;
	CMotionStage::FlowSettings flow;
	int base = -1;   // Combine: the Flow variant combined with EchoStorm
};

std::string FgFraction(float factor)
{
	return factor == 1.5f ? std::string("2/3") : std::format("1/{}", (int)factor);
}

// What the filter's Auto measures a picture this high at: about 540 lines.
float FgAutoFactor(int H)
{
	return H >= 1440 ? 4.0f : (H >= 720 ? 2.0f : 1.0f);
}

std::vector<FgVariant> FgVariantList(int H)
{
	std::vector<FgVariant> v;
	const auto flow = [&](const std::string& name, const CMotionStage::FlowSettings& s) {
		FgVariant f;
		f.name = name;
		f.flow = s;
		v.push_back(f);
		return (int)v.size() - 1;
	};
	const float autoFactor = FgAutoFactor(H);
	CMotionStage::FlowSettings s;
	const int raw = flow("OF raw, " + FgFraction(autoFactor) + " (Auto)", s);
	for (const float f : { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f }) {
		if (f != autoFactor) {
			s = {};
			s.flowFactor = f;
			flow("OF raw, " + FgFraction(f), s);
		}
	}
	s = {};
	s.gridSize = 2;
	flow("OF raw, grid 2", s);
	s = {};
	s.gridSize = 1;
	flow("OF raw, grid 1", s);
	s = {};
	s.flowFactor = 1;
	s.gridSize = 2;
	flow("OF raw, 1/1, grid 2", s);
	s = {};
	s.perfLevel = NV_OF_PERF_LEVEL_SLOW;
	flow("OF raw, slow", s);
	s = {};
	s.flowBlur = 1;
	flow("OF raw, blur 1", s);
	s = {};
	s.temporalHints = false;
	flow("OF raw, no hints", s);
	const int sr = flow("OF cleaned, SR", CDlssStabilizer::ForDlssSR());
	flow("OF cleaned, camera", CDlssStabilizer::ForDlssCamera());   // the lists' camera model
	FgVariant echo;
	echo.name = "EchoStorm";
	echo.kind = FgVariant::Echo;
	v.push_back(echo);
	for (const int base : { raw, sr }) {
		FgVariant c;
		c.name = base == raw ? "Combined, OF raw" : "Combined, OF SR";
		c.kind = FgVariant::Combine;
		c.base = base;
		v.push_back(c);
	}
	return v;
}

// Every variant at one size, measured on the same pictures.
struct CFgVariantSources {
	std::vector<FgVariant> list;
	std::vector<std::unique_ptr<CDlssStabilizer>> flows;   // a Flow variant's
	std::vector<std::unique_ptr<FgField>> fields;          // a Combine variant's
	CEchoFlow echo;
	std::map<ID3D11Texture2D*, CComPtr<ID3D11ShaderResourceView>> views;
	UINT W = 0, H = 0, encoding = 0;

	bool Create(ID3D11Device* dev, ID3D11DeviceContext* ctx, CStabilizerPasses& sp, UINT w, UINT h, UINT enc, std::string& error)
	{
		W = w;
		H = h;
		encoding = enc;
		list = FgVariantList((int)h);
		flows.clear();
		fields.clear();
		flows.resize(list.size());
		fields.resize(list.size());
		for (size_t k = 0; k < list.size(); k++) {
			if (list[k].kind == FgVariant::Flow) {
				flows[k] = std::make_unique<CDlssStabilizer>();
				if (FAILED(flows[k]->Create(dev, ctx, W, H, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(),
						true, list[k].flow))) {
					error = "Optical Flow for " + list[k].name;
					return false;
				}
			} else if (list[k].kind == FgVariant::Combine) {
				fields[k] = std::make_unique<FgField>();
				if (!fields[k]->Create(dev, W, H, DXGI_FORMAT_R16G16_FLOAT)) {
					error = "the combined fields";
					return false;
				}
			}
		}
		if (!echo.Init(dev) || !echo.Ensure(dev, W, H)) {
			error = "EchoStorm: " + std::string(CW2A(echo.Status().c_str()));
			return false;
		}
		return true;
	}

	void Reset()
	{
		for (auto& f : flows) {
			if (f) {
				f->Reset();
			}
		}
		echo.Forget();
	}

	ID3D11ShaderResourceView* View(ID3D11Device* dev, ID3D11Texture2D* tex)
	{
		if (!tex) {
			return nullptr;
		}
		CComPtr<ID3D11ShaderResourceView>& v = views[tex];
		if (!v) {
			dev->CreateShaderResourceView(tex, nullptr, &v);
		}
		return v;
	}

	bool HasFlow(size_t k) const { return flows[k] && flows[k]->HasFlow(); }

	ID3D11Texture2D* Field(size_t k) const
	{
		switch (list[k].kind) {
		case FgVariant::Flow: return HasFlow(k) ? flows[k]->GetMotionVectors() : nullptr;
		case FgVariant::Echo: return echo.Motion();
		default: return HasFlow((size_t)list[k].base) ? fields[k]->tex.p : nullptr;
		}
	}

	void Combine(ID3D11Device* dev, ID3D11DeviceContext* ctx, CFgPasses& fp, size_t k, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		CFgPasses::Constants c;
		c.size[0] = W;
		c.size[1] = H;
		c.encoding = encoding;
		fp.Run(ctx, CFgPasses::Combine, { cur, prev, View(dev, flows[(size_t)list[k].base]->GetMotionVectors()), echo.MotionView() },
			fields[k]->uav, 0, c);
	}

	// The motion of cur since prev into every variant; prev null for the first picture.
	void Measure(ID3D11Device* dev, ID3D11DeviceContext* ctx, CFgPasses& fp, ID3D11ShaderResourceView* cur, ID3D11ShaderResourceView* prev)
	{
		for (size_t k = 0; k < list.size(); k++) {
			if (HasFlow(k)) {
				flows[k]->PrepareMotion(ctx, cur);
			}
		}
		echo.Measure(ctx, cur, prev, encoding, 203.0f);
		if (!prev) {
			return;
		}
		for (size_t k = 0; k < list.size(); k++) {
			if (list[k].kind == FgVariant::Combine && HasFlow((size_t)list[k].base)) {
				Combine(dev, ctx, fp, k, cur, prev);
			}
		}
	}
};

struct FgVariantScore {
	double mean = 0, detail = 0, edge = 0, uncovered = -1, bars = -1, ms = -1;
	int n = 0;
};

bool RunFgVariantScenes(ID3D11Device* dev, ID3D11DeviceContext* ctx, IWICImagingFactory* factory, CStabilizerPasses& sp, CFgPasses& fp,
	const FgConfig& cfg)
{
	std::vector<float> big;
	std::string error;
	if (!LoadPicture(factory, L"upscale_refs\\4K1.png", cfg.BW, cfg.BH, big, error)) {
		Check(false, ("the picture: " + error).c_str());
		return false;
	}
	CFgVariantSources src;
	const bool bCreated = src.Create(dev, ctx, sp, cfg.W, cfg.H, cfg.encoding, error);
	Check(bCreated, std::format("every variant at {}x{}{}", cfg.W, cfg.H, bCreated ? "" : ": " + error).c_str());
	if (!bCreated) {
		return false;
	}
	Tex2D_t frames[2];
	const DXGI_FORMAT format = cfg.encoding ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
	for (Tex2D_t& t : frames) {
		if (FAILED(t.Create(dev, format, cfg.W, cfg.H, Tex2D_DefaultShader))) {
			Check(false, "the pictures' textures");
			return false;
		}
	}
	Out("\n  %s: what each Optical Flow variant runs as\n", cfg.what);
	for (size_t k = 0; k < src.list.size(); k++) {
		if (src.flows[k]) {
			Out("  %-24s %S\n", src.list[k].name.c_str(), src.flows[k]->GetStatusLine().c_str());
		}
	}

	std::vector<FgVariantScore> score(src.list.size());
	for (const FgScene& s : kFgScenes) {
		std::vector<FgErrors> e(src.list.size());
		src.Reset();
		FgFrame f;
		bool bRead = true;
		for (int t = 0; t < kFgSteps && bRead; t++) {
			MakeFgFrame(big, cfg.BW, cfg.BH, cfg.W, cfg.H, s, (float)t, f);
			const int cur = t & 1;
			if (cfg.encoding) {
				const std::vector<uint32_t> pq = ToPq(f.bgra);
				ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, pq.data(), 4 * cfg.W, 0);
			} else {
				ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, f.bgra.data(), 4 * cfg.W, 0);
			}
			src.Measure(dev, ctx, fp, frames[cur].pShaderResource, t ? frames[1 - cur].pShaderResource.p : nullptr);
			if (t < kFgSettle) {
				continue;
			}
			for (size_t k = 0; k < src.list.size() && bRead; k++) {
				ID3D11Texture2D* field = src.Field(k);
				if (!field) {
					continue;
				}
				std::vector<float> vx, vy;
				bRead = ReadField(dev, ctx, field, cfg.W, cfg.H, vx, vy);
				if (bRead) {
					e[k].Add(f, vx, vy);
				}
			}
		}
		Check(bRead, (std::string("the vectors read back: ") + s.name).c_str());
		const bool bMoving = s.vx != 0 || s.vy != 0 || s.bObject;
		for (size_t k = 0; k < src.list.size(); k++) {
			if (!src.Field(k)) {
				continue;
			}
			FgVariantScore& v = score[k];
			if (bMoving) {
				v.mean += FgErrors::Mean(e[k].all);
				v.detail += FgErrors::Mean(e[k].detail);
				const double edge = FgErrors::Mean(e[k].edge);
				v.edge += edge > 0 ? edge : 0;
				v.n++;
			}
			if (s.bObject) {
				v.uncovered = FgErrors::Mean(e[k].uncovered);
			}
			if (s.bFence) {
				v.bars = FgErrors::Mean(e[k].fence);
			}
		}
		// The cost, on the 48 px pan: the last two pictures in turn, each alone.
		if (s.vx == 48.0f) {
			int turn = 0;
			ID3D11ShaderResourceView* const pic[2] = { frames[0].pShaderResource, frames[1].pShaderResource };
			for (size_t k = 0; k < src.list.size(); k++) {
				switch (src.list[k].kind) {
				case FgVariant::Flow:
					if (src.HasFlow(k)) {
						score[k].ms = GpuMs(dev, ctx, 20, [&] { src.flows[k]->PrepareMotion(ctx, pic[turn ^= 1]); });
					}
					break;
				case FgVariant::Echo:
					score[k].ms = GpuMs(dev, ctx, 20, [&] { turn ^= 1; src.echo.Measure(ctx, pic[turn], pic[1 - turn], cfg.encoding, 203.0f); });
					break;
				default:
					if (src.HasFlow((size_t)src.list[k].base)) {
						score[k].ms = GpuMs(dev, ctx, 20, [&] { turn ^= 1; src.Combine(dev, ctx, fp, k, pic[turn], pic[1 - turn]); });
					}
					break;
				}
			}
		}
	}

	Out("\n  %s, over the scenes that move: endpoint error in pixels, the mean, where there is detail, along\n"
		"  the edges; then what the object uncovers and the bars; the GPU a picture\n", cfg.what);
	Out("  %-24s %9s %9s %9s %9s %9s   %s\n", "", "mean", "detail", "edges", "uncovered", "bars", "GPU");
	for (size_t k = 0; k < src.list.size(); k++) {
		const FgVariantScore& v = score[k];
		if (!v.n) {
			Out("  %-24s (did not run)\n", src.list[k].name.c_str());
			continue;
		}
		Out("  %-24s", src.list[k].name.c_str());
		FgCell(v.mean / v.n);
		FgCell(v.detail / v.n);
		FgCell(v.edge / v.n);
		FgCell(v.uncovered);
		FgCell(v.bars);
		if (src.list[k].kind == FgVariant::Combine) {
			Out("   +%.2f ms (with %s and EchoStorm)\n", v.ms, src.list[(size_t)src.list[k].base].name.c_str());
		} else {
			Out("   %.2f ms\n", v.ms);
		}
	}
	return true;
}

// The film at W x H, one picture in `step`, EchoFG making the ones between from each
// variant's vectors.
bool RunFgVariantFilm(ID3D11Device* dev, ID3D11DeviceContext* ctx, IWICImagingFactory* factory, CStabilizerPasses& sp, CFgPasses& fp,
	int W, int H, int step)
{
	const wchar_t* const root = g_fgFilm.c_str();
	std::vector<std::wstring> segments;
	for (int i = 1; i <= 16; i++) {
		const std::wstring dir = std::format(L"{}\\seg{}", root, i);
		if (GetFileAttributesW((dir + L"\\f001.png").c_str()) != INVALID_FILE_ATTRIBUTES) {
			segments.push_back(dir);
		}
	}
	if (segments.empty()) {
		Out("\n  (no film: %S\\seg1.. holds none)\n", g_fgFilm.c_str());
		return true;
	}
	std::string error;
	CFgVariantSources src;
	if (!src.Create(dev, ctx, sp, W, H, 0, error)) {
		Check(false, ("the variants for the film: " + error).c_str());
		return false;
	}
	const size_t count = src.list.size();
	std::vector<std::unique_ptr<CEchoSynth11>> synth(count);
	for (size_t k = 0; k < count; k++) {
		synth[k] = std::make_unique<CEchoSynth11>();
		synth[k]->SetJudged(g_fgOcc2);
		if (!synth[k]->Init(dev) || !synth[k]->Ensure(dev, W, H)) {
			Check(false, ("EchoFG: " + std::string(CW2A(synth[k]->Status().c_str()))).c_str());
			return false;
		}
	}
	Tex2D_t frames[2], out;
	CComPtr<ID3D11UnorderedAccessView> outUav;
	bool ok = SUCCEEDED(frames[0].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
		&& SUCCEEDED(frames[1].Create(dev, DXGI_FORMAT_B8G8R8A8_UNORM, W, H, Tex2D_DefaultShader))
		&& SUCCEEDED(out.Create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, W, H, Tex2D_DefaultShaderRTargetUAV))
		&& SUCCEEDED(dev->CreateUnorderedAccessView(out.pTexture, nullptr, &outUav));
	if (!ok) {
		Check(false, "the film's textures");
		return false;
	}
	const int truths = step - 1;
	const int band = 64 * W / 1920;
	std::vector<FgFilmScore> score(count);
	FgFilmScore blend;
	int pairs = 0, cutPairs = 0;
	for (const std::wstring& dir : segments) {
		std::vector<std::vector<uint8_t>> pics;
		for (int i = 1;; i++) {
			const std::wstring path = std::format(L"{}\\f{:03}.png", dir, i);
			if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
				break;
			}
			std::vector<float> rgba;
			if (!LoadPicture(factory, path.c_str(), W, H, rgba, error)) {
				Check(false, ("a film picture: " + error).c_str());
				return false;
			}
			pics.push_back(ToBgra(rgba));
		}
		std::vector<bool> cutAfter(pics.size(), false);
		for (size_t i = 0; i + 1 < pics.size(); i++) {
			double d = 0;
			for (size_t p = 0; p < pics[i].size(); p += 16) {
				d += std::abs((int)pics[i][p + 1] - (int)pics[i + 1][p + 1]);
			}
			cutAfter[i] = d / (pics[i].size() / 16) > 20.0;
		}
		src.Reset();
		for (size_t i = 0, n = 0; i < pics.size(); i += step, n++) {
			const int cur = n & 1;
			ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, pics[i].data(), 4 * W, 0);
			src.Measure(dev, ctx, fp, frames[cur].pShaderResource, n ? frames[1 - cur].pShaderResource.p : nullptr);
			if (!n) {
				continue;
			}
			const size_t a = i - step;
			bool bCut = false;
			for (size_t j = a; j < i; j++) {
				bCut = bCut || cutAfter[j];
			}
			(bCut ? cutPairs : pairs)++;
			for (int m = 1; m <= truths; m++) {
				const float t = (float)m / step;
				const std::vector<uint8_t>& truth = pics[a + m];
				std::vector<uint8_t> mix(truth.size());
				for (size_t p = 0; p < mix.size(); p++) {
					mix[p] = (uint8_t)std::lround((1.0f - t) * pics[a][p] + t * pics[i][p]);
				}
				if (bCut) {
					blend.cutMade += FgPsnr(mix, truth, W, H, false, 0, band);
				} else {
					blend.made[m - 1] += FgPsnr(mix, truth, W, H, false, 0, band);
					blend.edge[m - 1] += FgPsnr(mix, truth, W, H, false, 2, band);
					blend.inner[m - 1] += FgPsnr(mix, truth, W, H, false, 1, band);
				}
				for (size_t k = 0; k < count; k++) {
					ID3D11Texture2D* field = src.Field(k);
					if (!field) {
						continue;
					}
					std::vector<uint8_t> made;
					const bool bMade = synth[k]->Make(ctx, frames[1 - cur].pShaderResource, frames[cur].pShaderResource, src.View(dev, field),
						outUav, t, 0, 203.0f, 0.6f, 0.0f) && ReadTexture(dev, ctx, out.pTexture, 4, made);
					if (!bMade) {
						Check(false, ("EchoFG from " + src.list[k].name).c_str());
						return false;
					}
					FgFilmScore& s = score[k];
					if (bCut) {
						s.cutMade += FgPsnr(made, truth, W, H, true, 0, band);
						continue;
					}
					s.made[m - 1] += FgPsnr(made, truth, W, H, true, 0, band);
					s.edge[m - 1] += FgPsnr(made, truth, W, H, true, 2, band);
					s.inner[m - 1] += FgPsnr(made, truth, W, H, true, 1, band);
				}
			}
		}
	}
	Out("\n  The film at %dx%d, one picture in %d played: %zu stretches, %d pairs (and %d a cut lies between, apart);\n"
		"  PSNR of the picture EchoFG makes from each variant's vectors against the one truly there, over the whole\n"
		"  picture, along its edges (%d px) and inside them\n", W, H, step, segments.size(), pairs, cutPairs, band);
	Out("  %-24s", "");
	for (int m = 1; m <= truths; m++) {
		Out("   at %d/%d: whole    edges   inside", m, step);
	}
	Out("   across a cut\n");
	auto row = [&](const std::string& name, const FgFilmScore& s) {
		Out("  %-24s", name.c_str());
		for (int m = 0; m < truths; m++) {
			Out("        %8.2f %8.2f %8.2f", pairs ? s.made[m] / pairs : 0, pairs ? s.edge[m] / pairs : 0, pairs ? s.inner[m] / pairs : 0);
		}
		Out("   %8.2f\n", cutPairs ? s.cutMade / (cutPairs * truths) : 0);
	};
	for (size_t k = 0; k < count; k++) {
		if (src.Field(k)) {
			row(src.list[k].name, score[k]);
		}
	}
	row("plain blend", blend);
	return true;
}

} // namespace

static int RunFgVariants(ID3D11Device* dev, ID3D11DeviceContext* ctx, bool bFilmOnly)
{
	Head("The motion a picture made could stand on: Optical Flow run otherwise, and the Combined on raw vectors");
	g_report = _wfopen(L"temporal_results_fgvariants.txt", L"w");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	std::string error;
	CStabilizerPasses sp;
	CFgPasses fp;
	const bool bReady = factory && sp.Init(dev, error) && fp.Init(dev, error);
	Check(bReady, ("the stabilizer's and the bench's passes" + (bReady ? std::string() : ": " + error)).c_str());
	int rc = bReady ? 0 : 1;
	if (bReady && !bFilmOnly) {
		const FgConfig configs[] = {
			{ "1920x1080, SDR", 1920, 1080, 3840, 2160, 1920, 1080, 0 },
			{ "3840x2160 (the frame enlarged 1.25 times)", 3840, 2160, 4800, 2700, 3840, 2160, 0 },
		};
		for (size_t c = 0; c < std::size(configs) && !rc; c++) {
			rc = RunFgVariantScenes(dev, ctx, factory, sp, fp, configs[c]) ? 0 : 1;
		}
	}
	if (!rc) {
		rc = (RunFgVariantFilm(dev, ctx, factory, sp, fp, 1920, 1080, 2) && RunFgVariantFilm(dev, ctx, factory, sp, fp, 1920, 1080, 4)
			&& RunFgVariantFilm(dev, ctx, factory, sp, fp, 3840, 2160, 2)) ? 0 : 1;
	}
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	factory.Release();
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return rc;
}

} // namespace temporal
