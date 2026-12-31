// --tfggen: every frame generator on the same film, against the pictures truly there.
//
// Included by harness.cpp after fgmotion_suite.inl, whose sources of motion it uses. The
// film is fg_truth's (an interlaced film deinterlaced a picture a field, 50 a second),
// taken one picture in two -- or in four -- as the renderer would play it; the pictures
// between are the truth. Each generator is given the pictures it would be given (and, if
// it takes them, the vectors of one of the sources, measured by the filter's code) and
// makes the picture half way -- or at a quarter, half and three quarters. Its PSNR against
// the truth is printed, over the whole picture, along its edges and inside them, beside the
// plain blend; a pair a cut lies between is counted apart. Then the GPU time of a picture
// made, the generator's own, without the copies between the APIs the filter would add.
//
//   --tfggen [--fggens vfg,echo,...] [--fgsize 1080|2160] [--fgstep 2|4] [--fgsource sr|raw|combined|...]
//            [--fgvfgmode 0|1|2] [--fggrain 1|2] [--fgfiltercells] [--fgcells 1|2|4] [--fgcellvectors] [--fgechograin 1]
//            [--fgoccmodes 7,3,..] [--fgocctau 60,..] [--fgocckappa 8,..] [--fgoccramp 20,..] [--fgocccap 1,..]
//            [--fgsave N [--fgsavefrom M] [--fgsavefields]] [--fgpairlog] [--fgfilm folder] [--fgfeatures file]
//
// --fgfilm takes the film from another folder than upscale_refs\\fg_truth: seg1, seg2.. of f001.png,
// f002.png.. in it, as --tfgmotion does; or from one .rgb file of raw pictures at the bench's size, all of it
// or the stretches --fgstretches first:count,.. names. --fgfeatures writes what EchoFG's judge is told at points of the
// pictures made, for echo_judge\judge.cpp.
// --fggrain gives the sources and the generators the film with a film grain on every picture (1
// as --tfgmotion's film grain, 2 its heavy one), the truth staying the clean picture; --fgfiltercells
// gives EchoFG and OccFG the cells the filter's frame maker does, 4 pixels above 2560 wide, and
// --fgcells those named; --fgcellvectors, with --fgsource raw, gives EchoFG its vectors drawn at
// its cells' size, as the filter does, instead of the pictures';
// --fgechograin 1 gives EchoFG the renderer's grain matching; --fgsave N saves the pictures made of N
// pairs as BMP, from the M-th with --fgsavefrom, and with --fgsavefields the pair itself, the
// picture after it and the fields given as raw floats (fg_field_v|w|n|nb_<pair>.f32, two a pixel),
// for a look along a row; --fgpairlog prints each pair's uncovered column, a generator after the
// other, to find the pairs worth a look.
// With the motion of Optical Flow (bFlow), three columns more: the pixels where its two fields, each
// way round, disagree by 2 px or more (occlusions, and where the motion is unsure), widened, all
// the pairs' together; then the points of the picture now alone (uncovered: what a subject leaves
// behind it, which the picture before does not show) and of the picture before alone (covered).
//
// The generators, each only where its runtime is found (none is the project's to ship):
// - echo: EchoFG, the filter's CEchoSynth11, on the source's vectors, the pair's passes kept
//   from a picture of the pair to the next as the filter keeps them; echofresh, every pass
//   every picture, as before; occ2: OccFGv2, the same with the filter's own passes round it
//   (CEchoSynth11::SetJudged); occ3: OccFGv3 (COccSynth3), on the source's vectors both ways round;
//   occrife, occ3rife: the two with RIFE's motion among those they weigh, its time counted;
// - occ: OccFG (Source/FrameGen/occ/OccSynth11.cpp), on the source's vectors and its motion the
//   other way round where the source has one; a row for each rule the lists make (--fgoccmodes,
//   COccSynth11's flags, 7 unless given; and tau, kappa, ramp and cap); with kNext (64) or kPrev
//   (128), Optical Flow's motion of the picture now to the picture after the pair, and of the
//   picture before since the picture before it, each where the film has it with no cut between
//   (the motion measured at the generators' own size only), and with kSideCheck (256) each of the
//   two measured the other way round as well; with kLayer (512) the background layer over the trail,
//   its motion the picture after's, or with kLayerCam (1024) the pair's median vector standing for
//   the camera's, or with kLayerFar (2048) the background's beyond the trail; with kShow (4096) the
//   decisions as colours in place of the picture (its numbers mean nothing); with kSure (8192) one
//   frame alone only where the picture either side says so (FG_BENCH.md);
// - vfg: NVIDIA Video Frame Generation (VFX SDK 1.3.0, the nvidia-vfx wheel's runtime in
//   external\nvidia-vfx\wheel\nvvfx\libs), its own motion, through the CUDA driver API:
//   the two pictures copied into device memory, the one made copied back out;
// - rife, rifelite, rife426: RIFE 4.25, 4.25 lite and 4.26 (Practical-RIFE, MIT), a learned
//   interpolator, its own motion, through ONNX Runtime with DirectML (only when asked for, and
//   only where the tools were built with ONNX Runtime): the models vs-mlrt converts, in
//   models\rife (not in git); the pictures through the CPU, and with gpu after the name
//   (rifegpu...) kept on the GPU, for the network's own time;
// - riferender: RIFE as the filter runs it (CRifeGenerator): rife426h's network, which gives the
//   flow and the mask, and the filter's own last warp;
// - blend: the two pictures mixed by where the made one lies, what a generator that finds
//   no motion makes.

#include <cfloat>
#include <memory>
#include <random>
#include <type_traits>
#include <d3d12.h>
#include "DLSS/NgxRuntime.h"
#include "FrameGen/occ/OccSynth11.h"
#include "FrameGen/occ/OccSynth3.h"
#include "FrameGen/rife/RifeGenerator.h"
#pragma comment(lib, "d3d12.lib")

// AMD's FidelityFX API, from the SDK the frame generation branch fetched (MIT, not in git):
// FSR 3.1's frame generation is only built in when it is there.
#if __has_include("../../external/framegen/FidelityFX-SDK/Kits/FidelityFX/framegeneration/include/ffx_framegeneration.h")
#define HAVE_FFX_FG 1
#include "../../external/framegen/FidelityFX-SDK/Kits/FidelityFX/api/include/ffx_api.h"
#include "../../external/framegen/FidelityFX-SDK/Kits/FidelityFX/api/include/dx12/ffx_api_dx12.h"
#include "../../external/framegen/FidelityFX-SDK/Kits/FidelityFX/framegeneration/include/ffx_framegeneration.h"
#endif

// NVIDIA's frame rate up conversion library, from the Optical Flow SDK kept beside the
// project for reference (not in git): only built in when it is there.
#if __has_include("../../Optical_Flow_SDK_5.0.7/NvOFFRUC/Interface/NvOFFRUC.h")
#define HAVE_NVOFFRUC 1
#include <d3d11_4.h>
#include "../../Optical_Flow_SDK_5.0.7/NvOFFRUC/Interface/NvOFFRUC.h"
#endif

namespace temporal {

namespace {

struct FgPair {
	int W = 0, H = 0;
	bool bHdr = false;                              // the pictures are PQ BT.2020 in R10G10B10A2, else BGRA
	const std::vector<uint8_t>* before = nullptr;   // BGRA
	const std::vector<uint8_t>* now = nullptr;
	ID3D11ShaderResourceView* beforeView = nullptr; // the same on the harness's device
	ID3D11ShaderResourceView* nowView = nullptr;
	ID3D11ShaderResourceView* vectors = nullptr;    // now -> before, pixels (RG16F), the source's
	ID3D11ShaderResourceView* backward = nullptr;   // before -> now, the source's other way round, where it has one
	ID3D11ShaderResourceView* next = nullptr;       // now -> the picture after the pair, Optical Flow's, for OccFG's kNext
	ID3D11ShaderResourceView* prev = nullptr;       // before -> the picture before it, Optical Flow's, for OccFG's kPrev
	ID3D11ShaderResourceView* nextBack = nullptr;   // the picture after -> now, the same measurement's (kSideCheck)
	ID3D11ShaderResourceView* prevBack = nullptr;   // the picture before -> before, the same (kSideCheck)
	ID3D11ShaderResourceView* camera = nullptr;     // the camera's motion as the pair's median vector, everywhere (kLayerCam)
	uint64_t pairId = 0;                            // a number of its own for each pair
	bool bReset = false;                            // the first pair of a stretch
	const std::vector<uint8_t>* truth = nullptr;    // BGRA, the picture truly there, for --fgfeatures alone
};

// --fgfeatures <file>: what EchoFG's judge is told of the motions at points of every picture made, with the
// picture truly there, for echo_judge\judge.cpp to learn from. Sixteen thousand points a picture, one in two
// anywhere, the others the hardest of six: where the two pictures' mean is furthest from the truth. The
// record: four floats a point (the truth's colour, and 1 for a point taken anywhere), then the points' features
// (echo_judge\features.hlsl), which runs with all the Judge pass has bound, from the hook called before it.
struct FgFeatures {
	static constexpr int kPoints = 16384;
	int kMotions = 9, kValues = 33;
	bool bLearned = false;
	FILE* file = nullptr;
	const FgPair* pair = nullptr;
	CComPtr<ID3D11ComputeShader> cs;
	CComPtr<ID3D11Buffer> points, told, back;
	CComPtr<ID3D11ShaderResourceView> pointsView;
	CComPtr<ID3D11UnorderedAccessView> toldView;
	std::mt19937 rng{ 7 };

	bool Init(ID3D11Device* dev)
	{
		if (cs) {
			return true;
		}
		CComPtr<ID3DBlob> code;
		if (FAILED(D3DReadFileToBlob(bLearned ? L"cs_echo_judge_featuresL.cso" : L"cs_echo_judge_features.cso", &code))) {   // build.cmd's, from echo_judge\features.hlsl
			printf("cs_echo_judge_features.cso cannot be read\n");
			return false;
		}
		const UINT values = (UINT)kPoints * kMotions * kValues;
		D3D11_BUFFER_DESC p = { kPoints * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
		D3D11_BUFFER_DESC t = { values * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4 };
		D3D11_BUFFER_DESC b = { values * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0 };
		return SUCCEEDED(dev->CreateBuffer(&p, nullptr, &points)) && SUCCEEDED(dev->CreateShaderResourceView(points, nullptr, &pointsView))
			&& SUCCEEDED(dev->CreateBuffer(&t, nullptr, &told)) && SUCCEEDED(dev->CreateUnorderedAccessView(told, nullptr, &toldView))
			&& SUCCEEDED(dev->CreateBuffer(&b, nullptr, &back))
			&& SUCCEEDED(dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs));
	}
	void Take(ID3D11DeviceContext* ctx)
	{
		const std::vector<uint8_t> &a = *pair->before, &c = *pair->now, &truth = *pair->truth;
		std::vector<uint32_t> at(kPoints);
		std::vector<float> colours(kPoints * 4);
		for (int i = 0; i < kPoints; i++) {
			int worst = -1;
			for (int k = i & 1 ? 5 : 0; k < 6; k++) {
				const uint32_t q = (rng() % pair->H) * pair->W + rng() % pair->W;
				int d = 0;
				for (int ch = 0; ch < 3; ch++) {
					d += std::abs((a[4 * (size_t)q + ch] + c[4 * (size_t)q + ch]) / 2 - truth[4 * (size_t)q + ch]);
				}
				if (d > worst) {
					worst = d;
					at[i] = q;
				}
			}
			for (int ch = 0; ch < 3; ch++) {
				colours[4 * i + ch] = truth[4 * (size_t)at[i] + 2 - ch] / 255.0f;
			}
			colours[4 * i + 3] = (float)(i & 1);
		}
		ctx->UpdateSubresource(points, 0, nullptr, at.data(), 0, 0);
		CComPtr<ID3D11UnorderedAccessView> held;
		CComPtr<ID3D11ComputeShader> judge;
		ctx->CSGetUnorderedAccessViews(13, 1, &held);
		ctx->CSGetShader(&judge, nullptr, nullptr);
		ctx->CSSetShaderResources(11, 1, &pointsView.p);
		ctx->CSSetUnorderedAccessViews(13, 1, &toldView.p, nullptr);
		ctx->CSSetShader(cs, nullptr, 0);
		ctx->Dispatch(kPoints / 64, 1, 1);
		ctx->CSSetUnorderedAccessViews(13, 1, &held.p, nullptr);
		ctx->CSSetShader(judge, nullptr, 0);
		ctx->CopyResource(back, told);
		D3D11_MAPPED_SUBRESOURCE m = {};
		if (SUCCEEDED(ctx->Map(back, 0, D3D11_MAP_READ, 0, &m))) {
			fwrite(colours.data(), 4, colours.size(), file);
			fwrite(m.pData, 4, (size_t)kPoints * kMotions * kValues, file);
			ctx->Unmap(back, 0);
		}
	}
} g_fgFeatures;

class IFgGenerator
{
public:
	virtual ~IFgGenerator() = default;
	virtual const char* Name() const = 0;
	// What the generator checked of itself on the way, printed under the table.
	virtual std::string Note() const { return {}; }
	// The first picture of a stretch (p.now), for a generator that keeps the picture before
	// itself: it is given it once, from nothing, and makes nothing from it.
	virtual bool Begin(ID3D11Device*, ID3D11DeviceContext*, const FgPair&, std::string&) { return true; }
	// The picture at t (index of count between the two, 1-based) into out as BGRA bytes,
	// and the GPU time it took.
	virtual bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int index, int count,
		std::vector<uint8_t>& out, double& ms, std::string& error) = 0;
};

class CFgBlend : public IFgGenerator
{
public:
	const char* Name() const override { return "plain blend"; }
	bool Make(ID3D11Device*, ID3D11DeviceContext*, const FgPair& p, float t, int, int, std::vector<uint8_t>& out, double& ms, std::string&) override
	{
		out.resize(p.before->size());
		if (p.bHdr) {
			const uint32_t* a = (const uint32_t*)p.before->data();
			const uint32_t* b = (const uint32_t*)p.now->data();
			uint32_t* o = (uint32_t*)out.data();
			for (size_t i = 0; i < out.size() / 4; i++) {
				uint32_t v = 3u << 30;
				for (int c = 0; c < 3; c++) {
					const float x = (1.0f - t) * ((a[i] >> (10 * c)) & 1023) + t * ((b[i] >> (10 * c)) & 1023);
					v |= (uint32_t)std::lround(x) << (10 * c);
				}
				o[i] = v;
			}
		} else {
			for (size_t i = 0; i < out.size(); i++) {
				out[i] = (uint8_t)std::lround((1.0f - t) * (*p.before)[i] + t * (*p.now)[i]);
			}
		}
		ms = 0;
		return true;
	}
};

// RIFE's motion for a picture between two, the filter's (CRifeGenerator, SetMotion): what OccFGv2 + RIFE and OccFGv3 + RIFE
// weigh among theirs. ms: what it took the GPU, on its own queue.
class CFgRifeMotion
{
public:
	~CFgRifeMotion() { m_rife.Release(); }
	ID3D11ShaderResourceView* Of(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, double& ms, std::string& error)
	{
		// FG_LEARNED, a folder: the motion of a network being tried, pair_001.bin and on, in the place of RIFE's (its
		// width and height, then its texture as cs_rife_unpack.hlsl's MOTION makes it, half floats)
		static const std::wstring given = [] { wchar_t s[MAX_PATH] = {}; GetEnvironmentVariableW(L"FG_LEARNED", s, MAX_PATH); return std::wstring(s); }();
		if (!given.empty()) {
			FILE* f = _wfopen(std::format(L"{}\\pair_{:03}.bin", given, p.pairId).c_str(), L"rb");
			int size[2] = {};
			if (!f || fread(size, 4, 2, f) != 2) {
				error = "no motion given for the pair";
				if (f) fclose(f);
				return nullptr;
			}
			std::vector<uint8_t> v((size_t)size[0] * size[1] * 8);
			const bool bRead = fread(v.data(), 1, v.size(), f) == v.size();
			fclose(f);
			if (!bRead || FAILED(m_given.CheckCreate(dev, DXGI_FORMAT_R16G16B16A16_FLOAT, size[0], size[1], Tex2D_DefaultShader))) {
				error = "the motion given cannot be used";
				return nullptr;
			}
			ctx->UpdateSubresource(m_given.pTexture, 0, nullptr, v.data(), size[0] * 8, 0);
			ms = 0;
			return m_given.pShaderResource;
		}
		CComPtr<ID3D11Resource> pBefore, pNow;
		p.beforeView->GetResource(&pBefore);
		p.nowView->GetResource(&pNow);
		CComQIPtr<ID3D11Texture2D> pBeforeTex(pBefore), pNowTex(pNow);
		if (m_rW != p.W || m_rH != p.H) {
			m_rife.Release();
			wchar_t exe[MAX_PATH] = {};
			GetModuleFileNameW(nullptr, exe, MAX_PATH);
			std::wstring dir = exe;
			dir.resize(dir.find_last_of(L'\\'));
			D3D11_TEXTURE2D_DESC d = {};
			pNowTex->GetDesc(&d);
			m_rife.SetMotion(true);
			if (!m_rife.Start(dev, (UINT)p.W, (UINT)p.H, d.Format, dir, dir + L"\\models\\rife")) {
				error = "RIFE not started";
				return nullptr;
			}
			for (int i = 0; i < 1800 && m_rife.GetState() == CRifeGenerator::Loading; i++) {
				Sleep(100);
			}
			if (m_rife.GetState() != CRifeGenerator::Ready) {
				error = "RIFE: " + std::string(CW2A(m_rife.Status().c_str()));
				return nullptr;
			}
			m_rW = p.W;
			m_rH = p.H;
			m_rPair = 0;
		}
		if (p.pairId != m_rPair && !m_rife.SetPair(ctx, pBeforeTex, 2 * p.pairId + 1, pNowTex, 2 * p.pairId + 2)) {
			error = "RIFE: the pair not given";
			return nullptr;
		}
		m_rPair = p.pairId;
		const uint64_t job = m_rife.Submit(t, 0);
		ctx->Flush();
		for (int i = 0; job && i < 10000 && !m_rife.Done(job); i++) {
			Sleep(1);
		}
		Tex2D_t* const made = job ? m_rife.Output(ctx, job, 0) : nullptr;
		m_rife.ReadTimes();
		ms = m_rife.LastMs();
		if (!made) {
			error = "RIFE made nothing";
			return nullptr;
		}
		return made->pShaderResource;
	}

private:
	CRifeGenerator m_rife;
	int m_rW = 0, m_rH = 0;
	uint64_t m_rPair = 0;
	Tex2D_t m_given;
};

// EchoFG, the filter's: soften 0.6 as the renderer, no grain unless asked (it lowers every PSNR
// alike; --fgechograin 1 is the renderer's grain matching). It makes the pictures of a pair as
// the filter does, the pair's passes run for the first and kept for the next (CEchoSynth11's
// pairKey), and a twin makes each from nothing: the two must be the same to the byte, and the
// note says how many were. The first picture of a pair is timed from nothing, but for the SDR
// view of an HDR picture before, which the pair before left, and the others from the passes kept:
// the GPU time is what each costs in turn. bFresh (echofresh): every pass every
// picture, as EchoFG made them before it kept any, for its GPU time.
class CFgEcho : public IFgGenerator
{
public:
	CFgEcho(bool bFilterCells, UINT cells, bool bFresh, float grain, bool bJudged = false, bool bLearned = false)
		: m_bFilterCells(bFilterCells), m_cells(cells), m_bFresh(bFresh), m_grain(grain), m_bJudged(bJudged), m_bLearned(bLearned) {}
	const char* Name() const override { return m_bLearned ? "OccFGv2 + RIFE" : m_bJudged ? "OccFGv2" : m_bFresh ? "EchoFG, every pass" : "EchoFG"; }
	std::string Note() const override
	{
		if (!m_checked) {
			return {};
		}
		std::string note = std::format("{}: as made from nothing, {} of {} pictures the same to the byte, {} of the {} after the first of their pair",
			Name(), m_checked - m_differing, m_checked, m_after - m_afterDiffering, m_after);
		if (m_firstTimed && m_laterTimed) {
			note += std::format("\n  {}: the GPU a picture, {:.2f} ms the first of a pair, {:.2f} ms each after it",
				Name(), m_firstMs / m_firstTimed, m_laterMs / m_laterTimed);
		}
		return note;
	}
	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int index, int, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if (m_W != p.W || m_H != p.H) {
			const UINT cells = m_cells ? m_cells : m_bFilterCells && p.W > 2560 ? 4 : 2;
			m_synth = std::make_unique<CEchoSynth11>();
			m_synth->SetAnalysisScale(cells);
			m_synth->SetJudged(m_bJudged);
			m_twin.reset();
			if (!m_bFresh) {
				m_twin = std::make_unique<CEchoSynth11>();
				m_twin->SetAnalysisScale(cells);
				m_twin->SetJudged(m_bJudged);
			}
			m_uav.Release();
			const DXGI_FORMAT format = p.bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
			if (!m_synth->Init(dev) || !m_synth->Ensure(dev, p.W, p.H) || (m_twin && (!m_twin->Init(dev) || !m_twin->Ensure(dev, p.W, p.H)))
					|| FAILED(m_out.Create(dev, format, p.W, p.H, Tex2D_DefaultShaderRTargetUAV))
					|| FAILED(dev->CreateUnorderedAccessView(m_out.pTexture, nullptr, &m_uav))) {
				error = "EchoFG: " + std::string(CW2A(m_synth->Status().c_str()));
				return false;
			}
			m_W = p.W;
			m_H = p.H;
		}
		double rifeMs = 0;
		ID3D11ShaderResourceView* learned = nullptr;
		if (m_bLearned) {
			learned = m_rife.Of(dev, ctx, p, t, rifeMs, error);
			if (!learned) {
				return false;
			}
		}
		const uint32_t encoding = p.bHdr ? 2 : 0;
		// The two pictures' names, as the filter counts them: the picture before is most often the
		// last pair's picture now.
		if (p.pairId != m_pairId) {
			m_beforeId = !p.bReset && p.before == m_nowBytes ? m_nowId : ++m_named;
			m_nowBytes = p.now;
			m_pairId = p.pairId;
		}
		auto make = [&](CEchoSynth11& synth, uint64_t key, uint64_t beforeId, uint64_t nowId) {
			return synth.Make(ctx, p.beforeView, p.nowView, p.vectors, m_uav, t, encoding, 203.0f, 0.6f, m_grain, key, beforeId, nowId, p.backward, learned);
		};
		bool ok = true;
		int calls = 0;
		ms = GpuMs(dev, ctx, 1, [&] {
			if (index == 1) {
				m_synth->Forget();
				m_nowId = ++m_named;
			}
			ok = m_bFresh ? make(*m_synth, 0, 0, 0) : make(*m_synth, p.pairId, m_beforeId, m_nowId);
			calls++;
		});
		if (ms >= 0) {
			(index > 1 ? m_laterMs : m_firstMs) += ms;
			(index > 1 ? m_laterTimed : m_firstTimed)++;
		}
		if (ms >= 0) ms += rifeMs;
		if (m_bLearned) { g_fgFeatures.bLearned = true; g_fgFeatures.kMotions = 11; g_fgFeatures.kValues = 37; }
		if (ok && m_bJudged && g_fgFeatures.file && p.truth && !p.bHdr && p.W <= 2560 && g_fgFeatures.Init(dev)) {
			g_fgFeatures.pair = &p;
			CEchoSynth11::s_passHook = [](ID3D11DeviceContext* x, int entry, bool bEnd) {
				if (!bEnd && entry == CEchoSynth11::JudgeFirst + CEchoSynth11::Judge) {
					g_fgFeatures.Take(x);
				}
			};
			ok = make(*m_synth, p.pairId, m_beforeId, m_nowId);
			CEchoSynth11::s_passHook = nullptr;
			calls++;
		}
		std::vector<uint8_t> rgba;
		if (!ok || !ReadTexture(dev, ctx, m_out.pTexture, 4, rgba)) {
			error = "EchoFG made nothing";
			return false;
		}
		if (m_twin) {
			// As many as were timed, two of them to warm up: the grain's seed counts the pictures.
			bool twinOk = true;
			for (int c = 0; c < calls; c++) {
				twinOk = make(*m_twin, 0, 0, 0) && twinOk;
			}
			std::vector<uint8_t> fresh;
			if (twinOk && ReadTexture(dev, ctx, m_out.pTexture, 4, fresh)) {
				const bool bDiffers = fresh != rgba;
				m_checked++;
				m_differing += bDiffers ? 1 : 0;
				m_after += index > 1 ? 1 : 0;
				m_afterDiffering += index > 1 && bDiffers ? 1 : 0;
			}
		}
		if (p.bHdr) {
			out.swap(rgba);   // R10G10B10A2 already
			return true;
		}
		out.resize(rgba.size());
		for (size_t i = 0; i < rgba.size(); i += 4) {
			out[i] = rgba[i + 2];
			out[i + 1] = rgba[i + 1];
			out[i + 2] = rgba[i];
			out[i + 3] = 255;
		}
		return true;
	}

private:
	bool m_bFilterCells;
	UINT m_cells;
	bool m_bFresh;
	float m_grain;
	bool m_bLearned = false;
	CFgRifeMotion m_rife;
	bool m_bJudged;
	std::unique_ptr<CEchoSynth11> m_synth, m_twin;
	Tex2D_t m_out;
	CComPtr<ID3D11UnorderedAccessView> m_uav;
	int m_W = 0, m_H = 0;
	uint64_t m_named = 0, m_beforeId = 0, m_nowId = 0, m_pairId = 0;
	const std::vector<uint8_t>* m_nowBytes = nullptr;
	int m_checked = 0, m_differing = 0, m_after = 0, m_afterDiffering = 0;
	double m_firstMs = 0, m_laterMs = 0;   // GPU times, the first picture of a pair's and the others'
	int m_firstTimed = 0, m_laterTimed = 0;
};

// --fgpasses: the GPU time of each pass of OccFGv3's, a timestamp before and after each; the first picture of
// each pair made again for it.
static bool g_fgPasses = false;
struct FgPassTimes {
	struct Span { int pass; CComPtr<ID3D11Query> from, to; };
	std::vector<Span> spans;
	size_t used = 0;
	CComPtr<ID3D11Query> disjoint;
	double ms[COccSynth3::PassCount] = {};
	int pictures = 0;
	void Mark(ID3D11DeviceContext* ctx, int pass, bool bEnd)
	{
		if (!bEnd) {
			if (used == spans.size()) {
				CComPtr<ID3D11Device> dev;
				ctx->GetDevice(&dev);
				Span span = { pass };
				const D3D11_QUERY_DESC d = { D3D11_QUERY_TIMESTAMP, 0 };
				dev->CreateQuery(&d, &span.from);
				dev->CreateQuery(&d, &span.to);
				spans.push_back(span);
			}
			spans[used].pass = pass;
			ctx->End(spans[used].from);
		} else {
			ctx->End(spans[used++].to);
		}
	}
	void Read(ID3D11DeviceContext* ctx)
	{
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
		while (ctx->GetData(disjoint, &dj, sizeof(dj), 0) == S_FALSE) Sleep(0);
		for (size_t i = 0; i < used; i++) {
			UINT64 a = 0, b = 0;
			while (ctx->GetData(spans[i].to, &b, sizeof(b), 0) == S_FALSE) Sleep(0);
			while (ctx->GetData(spans[i].from, &a, sizeof(a), 0) == S_FALSE) Sleep(0);
			if (!dj.Disjoint && dj.Frequency) ms[spans[i].pass] += (double)(b - a) * 1000.0 / (double)dj.Frequency;
		}
		pictures += dj.Disjoint ? 0 : 1;
		used = 0;
	}
} static g_fgPassTimes;

// OccFGv3, the filter's COccSynth3, on the source's raw vectors both ways round. As CFgEcho, the first picture of
// a pair is timed with the pair's work, the others without, and a twin makes each from nothing.
class CFgOcc3 : public IFgGenerator
{
public:
	explicit CFgOcc3(float grain, bool bRife = false) : m_grain(grain), m_bRife(bRife) {}
	const char* Name() const override { return m_bRife ? "OccFGv3 + RIFE" : "OccFGv3"; }
	std::string Note() const override
	{
		if (!m_checked) {
			return {};
		}
		std::string note = std::format("{}: as made from nothing, {} of {} pictures the same to the byte\n  {}: the GPU a picture{}, {:.2f} ms the first of a pair, {:.2f} ms each after it",
			Name(), m_checked - m_differing, m_checked, Name(), m_bRife ? " but RIFE's motion" : "", m_firstMs / std::max(1, m_first), m_laterMs / std::max(1, m_later));
		if (g_fgPassTimes.pictures) {
			static const char* const kPass[COccSynth3::Layers] = { "half", "quarter", "small", "fields", "coarse", "coarse mean", "grain floor", "blocks", "try 32", "settle 32", "take 32",
				"try 16", "settle 16", "take 16", "carry", "own", "way", "tries", "gather", "score", "weigh", "smooth", "draw" };
			double all = 0;
			note += "\n  passes, microseconds:";
			for (int i = 0; i < COccSynth3::PassCount; i++) {
				const double us = g_fgPassTimes.ms[i] * 1000.0 / g_fgPassTimes.pictures;
				all += us;
				if (i >= COccSynth3::TriesRife) {
					note += std::format(" {} {:.0f},", i == COccSynth3::TriesRife ? "tries with RIFE" : i == COccSynth3::ScoreRife ? "score with RIFE" : "weigh with RIFE", us);
				} else {
					note += i < COccSynth3::Layers ? std::format(" {} {:.0f},", kPass[i], us) : std::format(" layer {} {:.0f},", i - COccSynth3::Layers, us);
				}
			}
			note += std::format(" together {:.0f}", all);
		}
		return note;
	}
	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int index, int, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if (m_W != p.W || m_H != p.H) {
			m_uav.Release();
			const DXGI_FORMAT format = p.bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
			for (COccSynth3* s : { &m_synth, &m_twin }) {
				if (!s->Init(dev) || !s->Ensure(dev, ctx, p.W, p.H)) {
					error = "OccFGv3: " + std::string(CW2A(s->Status().c_str()));
					return false;
				}
			}
			if (FAILED(m_out.Create(dev, format, p.W, p.H, Tex2D_DefaultShaderRTargetUAV)) || FAILED(dev->CreateUnorderedAccessView(m_out.pTexture, nullptr, &m_uav))) {
				error = "OccFGv3: no texture to draw into";
				return false;
			}
			m_W = p.W;
			m_H = p.H;
		}
		if (p.pairId != m_pairId) {
			m_beforeId = !p.bReset && p.before == m_nowBytes ? m_nowId : ++m_named;
			m_nowBytes = p.now;
			m_pairId = p.pairId;
			m_nowId = ++m_named;
		}
		const uint32_t encoding = p.bHdr ? 2 : 0;
		double rifeMs = 0;
		ID3D11ShaderResourceView* const rife = m_bRife ? m_rife.Of(dev, ctx, p, t, rifeMs, error) : nullptr;
		if (m_bRife && !rife) {
			return false;
		}
		auto make = [&](COccSynth3& s, uint64_t key, uint64_t before, uint64_t now) {
			return s.Make(ctx, p.beforeView, p.nowView, p.vectors, p.backward, m_uav, t, encoding, 203.0f, m_grain, key, before, now, rife);
		};
		bool ok = true;
		int calls = 0;
		ms = GpuMs(dev, ctx, 1, [&] {
			if (index == 1) {
				m_synth.Forget();
			}
			ok = make(m_synth, p.pairId, m_beforeId, m_nowId);
			calls++;
		});
		if (ms >= 0) {
			(index > 1 ? m_laterMs : m_firstMs) += ms;
			(index > 1 ? m_later : m_first)++;
			ms += rifeMs;
		}
		if (g_fgPasses && ok && index == 1) {
			if (!g_fgPassTimes.disjoint) {
				const D3D11_QUERY_DESC d = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
				dev->CreateQuery(&d, &g_fgPassTimes.disjoint);
			}
			COccSynth3::s_passHook = [](ID3D11DeviceContext* x, int pass, bool bEnd) { g_fgPassTimes.Mark(x, pass, bEnd); };
			ctx->Begin(g_fgPassTimes.disjoint);
			m_synth.Forget();
			ok = make(m_synth, p.pairId, m_beforeId, ++m_named);   // this picture worked as a new one, the one before kept
			m_nowId = m_named;
			calls++;
			ctx->End(g_fgPassTimes.disjoint);
			ctx->Flush();
			COccSynth3::s_passHook = nullptr;
			g_fgPassTimes.Read(ctx);
		}
		std::vector<uint8_t> rgba, fresh;
		if (!ok || !ReadTexture(dev, ctx, m_out.pTexture, 4, rgba)) {
			error = "OccFGv3 made nothing";
			return false;
		}
		bool twin = true;
		for (int c = 0; c < calls; c++) {   // the grain's seed counts the pictures
			twin = make(m_twin, 0, 0, 0) && twin;
		}
		if (twin && ReadTexture(dev, ctx, m_out.pTexture, 4, fresh)) {
			m_checked++;
			m_differing += fresh != rgba ? 1 : 0;
		}
		if (p.bHdr) {
			out.swap(rgba);
			return true;
		}
		out.resize(rgba.size());
		for (size_t i = 0; i < rgba.size(); i += 4) {
			out[i] = rgba[i + 2];
			out[i + 1] = rgba[i + 1];
			out[i + 2] = rgba[i];
			out[i + 3] = 255;
		}
		return true;
	}

private:
	float m_grain;
	bool m_bRife;
	CFgRifeMotion m_rife;
	COccSynth3 m_synth, m_twin;
	Tex2D_t m_out;
	CComPtr<ID3D11UnorderedAccessView> m_uav;
	int m_W = 0, m_H = 0;
	uint64_t m_named = 0, m_beforeId = 0, m_nowId = 0, m_pairId = 0;
	const std::vector<uint8_t>* m_nowBytes = nullptr;
	int m_checked = 0, m_differing = 0, m_first = 0, m_later = 0;
	double m_firstMs = 0, m_laterMs = 0;
};

// OccFG on the source's vectors, and on its motion the other way round where it has one (the
// rule's kBackward is dropped where it has none), soften 0.6 and no grain as EchoFG's row. Two
// checks of itself on the way, in its note:
// - with no flag, the drawing pass is EchoFG's Synth: CEchoSynth11 makes every picture too, and
//   the two must be the same;
// - a picture after the first of a pair (--fgstep 4) is made from the pair's passes the first
//   left, and made again from nothing: the same to the bit.
// The first picture of a pair is timed from nothing, the others from the passes kept: the GPU
// time is what each costs in turn.
class CFgOcc : public IFgGenerator
{
public:
	CFgOcc(const COccSynth11::Rule& rule, bool bFilterCells) : m_rule(rule), m_bFilterCells(bFilterCells)
	{
		m_name = std::format("OccFG f{} t{:g} k{:g}", rule.flags, rule.tau, rule.kappa);
		if (rule.ramp != COccSynth11::Rule().ramp) {
			m_name += std::format(" r{:g}", rule.ramp);
		}
		if (rule.cap != COccSynth11::Rule().cap) {
			m_name += std::format(" c{:g}", rule.cap);
		}
	}
	const char* Name() const override { return m_name.c_str(); }
	std::string Note() const override
	{
		std::string note;
		if (m_echoChecked) {
			note += std::format("{}: as EchoFG's picture, {} of {} the same to the byte, the largest difference {} level(s)",
				m_name, m_echoChecked - m_echoDiffering, m_echoChecked, m_echoLargest);
		}
		if (m_keptChecked) {
			note += std::format("{}{}: from the pair's kept passes, {} of {} pictures the same to the bit", note.empty() ? "" : "\n  ", m_name,
				m_keptChecked - m_keptDiffering, m_keptChecked);
		}
		return note;
	}
	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int index, int, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		const UINT cells = m_bFilterCells && p.W > 2560 ? 4 : 2;
		if (m_W != p.W || m_H != p.H) {
			m_synth = std::make_unique<COccSynth11>();
			m_synth->SetAnalysisScale(cells);
			m_uav.Release();
			m_echo.reset();
			const DXGI_FORMAT format = p.bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
			if (!m_synth->Init(dev) || !m_synth->Ensure(dev, p.W, p.H) || FAILED(m_out.Create(dev, format, p.W, p.H, Tex2D_DefaultShaderRTargetUAV))
					|| FAILED(dev->CreateUnorderedAccessView(m_out.pTexture, nullptr, &m_uav))) {
				error = "OccFG: " + std::string(CW2A(m_synth->Status().c_str()));
				return false;
			}
			if (!m_rule.flags) {
				m_echo = std::make_unique<CEchoSynth11>();
				m_echo->SetAnalysisScale(cells);
				if (!m_echo->Init(dev) || !m_echo->Ensure(dev, p.W, p.H)) {
					error = "EchoFG, for OccFG's check: " + std::string(CW2A(m_echo->Status().c_str()));
					return false;
				}
			}
			m_W = p.W;
			m_H = p.H;
		}
		const uint32_t encoding = p.bHdr ? 2 : 0;
		bool ok = true;
		auto make = [&] {
			ok = m_synth->Make(ctx, p.beforeView, p.nowView, p.vectors, p.backward, m_uav, t, encoding, 203.0f, 0.6f, 0.0f, m_rule, p.pairId,
				p.next, p.prev, p.nextBack, p.prevBack, p.camera);
		};
		ms = GpuMs(dev, ctx, 1, [&] {
			if (index == 1) {
				m_synth->Forget();
			}
			make();
		});
		std::vector<uint8_t> rgba;
		if (!ok || !ReadTexture(dev, ctx, m_out.pTexture, 4, rgba)) {
			error = "OccFG made nothing";
			return false;
		}
		if (index > 1) {
			std::vector<uint8_t> fresh;
			m_synth->Forget();
			make();
			if (ok && ReadTexture(dev, ctx, m_out.pTexture, 4, fresh)) {
				m_keptChecked++;
				m_keptDiffering += fresh != rgba ? 1 : 0;
			}
		}
		if (m_echo) {
			std::vector<uint8_t> echo;
			if (m_echo->Make(ctx, p.beforeView, p.nowView, p.vectors, m_uav, t, encoding, 203.0f, 0.6f, 0.0f)
					&& ReadTexture(dev, ctx, m_out.pTexture, 4, echo) && echo.size() == rgba.size()) {
				m_echoChecked++;
				m_echoDiffering += echo != rgba ? 1 : 0;
				for (size_t i = 0; i < rgba.size(); i++) {
					if (p.bHdr) {
						if (i % 4 == 0) {
							const uint32_t a = *(const uint32_t*)&rgba[i], b = *(const uint32_t*)&echo[i];
							for (int c = 0; c < 3; c++) {
								m_echoLargest = std::max(m_echoLargest, std::abs((int)((a >> (10 * c)) & 1023) - (int)((b >> (10 * c)) & 1023)));
							}
						}
					} else if (i % 4 != 3) {
						m_echoLargest = std::max(m_echoLargest, std::abs((int)rgba[i] - (int)echo[i]));
					}
				}
			}
		}
		if (p.bHdr) {
			out.swap(rgba);   // R10G10B10A2 already
			return true;
		}
		out.resize(rgba.size());
		for (size_t i = 0; i < rgba.size(); i += 4) {
			out[i] = rgba[i + 2];
			out[i + 1] = rgba[i + 1];
			out[i + 2] = rgba[i];
			out[i + 3] = 255;
		}
		return true;
	}

private:
	COccSynth11::Rule m_rule;
	bool m_bFilterCells;
	std::string m_name;
	std::unique_ptr<COccSynth11> m_synth;
	std::unique_ptr<CEchoSynth11> m_echo;
	Tex2D_t m_out;
	CComPtr<ID3D11UnorderedAccessView> m_uav;
	int m_W = 0, m_H = 0;
	int m_echoChecked = 0, m_echoDiffering = 0, m_echoLargest = 0;
	int m_keptChecked = 0, m_keptDiffering = 0;
};

// NVIDIA's Video Frame Generation. Its C interface is not in the wheel: the calls are
// declared here as Veyra declares them (NvCVImage wrapped round our own device memory with
// NvCVImage_Create then NvCVImage_Init, the parameters by name).
class CFgVfg : public IFgGenerator
{
	typedef int CUresult;
	typedef int CUdevice;
	typedef struct CUctx_st* CUcontext;
	typedef struct CUstream_st* CUstream;
	typedef struct CUevent_st* CUevent;
	typedef unsigned long long CUdeviceptr;

public:
	// mode 0 low, 1 medium, 2 high; bAutoCut: the SDK's own test for a cut between the two
	// pictures (on by default there), which copies the picture now instead of making one.
	CFgVfg(unsigned mode, bool bAutoCut) : m_mode(mode), m_bAutoCut(bAutoCut)
	{
		m_name = std::format("NVIDIA VFG, {}{}", mode == 0 ? "low" : mode == 1 ? "medium" : "high", bAutoCut ? "" : ", no cut test");
	}
	~CFgVfg() override { Release(); }
	const char* Name() const override { return m_name.c_str(); }

	bool Make(ID3D11Device*, ID3D11DeviceContext*, const FgPair& p, float t, int index, int count, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if ((m_W != p.W || m_H != p.H || m_bHdr != p.bHdr) && !Start(p.W, p.H, p.bHdr, error)) {
			return false;
		}
		const size_t bytes = 4 * (size_t)p.W * p.H;
		if (!Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent", error)) {
			return false;
		}
		bool ok = true;
		if (p.before != m_lastBefore || p.now != m_lastNow) {
			ok = Cu(cuMemcpyHtoD(m_in[0], p.before->data(), bytes), "cuMemcpyHtoD", error) && Cu(cuMemcpyHtoD(m_in[1], p.now->data(), bytes), "cuMemcpyHtoD", error);
			m_lastBefore = p.before;
			m_lastNow = p.now;
		}
		// The instant as the SDK takes it: the multiplier and the index of the one wanted.
		ok = ok && Cv(setU32(m_effect, "FrameMultiplier", (unsigned)(count + 1)), "FrameMultiplier", error)
			&& Cv(setU32(m_effect, "FrameIndex", (unsigned)index), "FrameIndex", error)
			&& Cu(cuEventRecord(m_ev[0], m_stream), "cuEventRecord", error)
			&& Cv(run(m_effect, 0), "NvVFX_Run", error)
			&& Cu(cuEventRecord(m_ev[1], m_stream), "cuEventRecord", error)
			&& Cu(cuEventSynchronize(m_ev[1]), "cuEventSynchronize", error);
		float elapsed = 0;
		ok = ok && Cu(cuEventElapsedTime(&elapsed, m_ev[0], m_ev[1]), "cuEventElapsedTime", error);
		out.resize(bytes);
		ok = ok && Cu(cuMemcpyDtoH(out.data(), m_out, bytes), "cuMemcpyDtoH", error);
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
		ms = elapsed;
		(void)t;
		return ok;
	}

private:
	bool Cu(CUresult r, const char* what, std::string& error)
	{
		if (r != 0) {
			error = std::format("CUDA {}: error {}", what, r);
		}
		return r == 0;
	}
	bool Cv(int r, const char* what, std::string& error)
	{
		if (r != 0) {
			error = std::format("VFX {}: {} ({})", what, r, errorString ? errorString(r) : "");
		}
		return r == 0;
	}
	template <class T>
	bool Bind(HMODULE m, const char* name, T& fn)
	{
		fn = reinterpret_cast<T>(GetProcAddress(m, name));
		return fn != nullptr;
	}

	bool Load(std::string& error)
	{
		if (m_bLoaded) {
			return true;
		}
		const std::wstring dir = L"..\\..\\external\\nvidia-vfx\\wheel\\nvvfx\\libs\\";
		wchar_t full[MAX_PATH] = {};
		GetFullPathNameW(dir.c_str(), MAX_PATH, full, nullptr);
		HMODULE cuda = LoadLibraryW(L"nvcuda.dll");
		HMODULE core = nullptr, image = nullptr;
		for (const wchar_t* name : { L"cudart64_12.dll", L"NVCVImage.dll", L"nvngxruntime.dll", L"NVVideoEffects.dll", L"nvVFXVideoFrameGeneration.dll" }) {
			const std::wstring path = std::wstring(full) + name;
			HMODULE h = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
			if (!h) {
				error = std::format("VFG: {} not loaded ({}): the nvidia-vfx wheel goes in external\\nvidia-vfx\\wheel", (const char*)CW2A(name), GetLastError());
				return false;
			}
			if (!wcscmp(name, L"NVVideoEffects.dll")) {
				core = h;
			} else if (!wcscmp(name, L"NVCVImage.dll")) {
				image = h;
			}
		}
		const bool ok = cuda && Bind(cuda, "cuInit", cuInit) && Bind(cuda, "cuDeviceGet", cuDeviceGet)
			&& Bind(cuda, "cuDevicePrimaryCtxRetain", cuDevicePrimaryCtxRetain) && Bind(cuda, "cuDevicePrimaryCtxRelease_v2", cuDevicePrimaryCtxRelease)
			&& Bind(cuda, "cuCtxPushCurrent_v2", cuCtxPushCurrent) && Bind(cuda, "cuCtxPopCurrent_v2", cuCtxPopCurrent)
			&& Bind(cuda, "cuMemAlloc_v2", cuMemAlloc) && Bind(cuda, "cuMemFree_v2", cuMemFree)
			&& Bind(cuda, "cuMemcpyHtoD_v2", cuMemcpyHtoD) && Bind(cuda, "cuMemcpyDtoH_v2", cuMemcpyDtoH)
			&& Bind(cuda, "cuStreamCreate", cuStreamCreate) && Bind(cuda, "cuStreamDestroy_v2", cuStreamDestroy)
			&& Bind(cuda, "cuEventCreate", cuEventCreate) && Bind(cuda, "cuEventRecord", cuEventRecord)
			&& Bind(cuda, "cuEventSynchronize", cuEventSynchronize) && Bind(cuda, "cuEventElapsedTime", cuEventElapsedTime)
			&& Bind(cuda, "cuEventDestroy_v2", cuEventDestroy)
			&& Bind(core, "NvVFX_GetVersion", getVersion) && Bind(core, "NvVFX_CreateEffect", create) && Bind(core, "NvVFX_DestroyEffect", destroy)
			&& Bind(core, "NvVFX_SetU32", setU32) && Bind(core, "NvVFX_SetImage", setImage) && Bind(core, "NvVFX_SetCudaStream", setStream)
			&& Bind(core, "NvVFX_Load", loadEffect) && Bind(core, "NvVFX_Run", run)
			&& Bind(image, "NvCVImage_Create", imageCreate) && Bind(image, "NvCVImage_Destroy", imageDestroy)
			&& Bind(image, "NvCVImage_Init", imageInit) && Bind(image, "NvCVImage_FromD3DFormat", fromD3D)
			&& Bind(image, "NvCV_GetErrorStringFromCode", errorString);
		if (!ok) {
			error = "VFG: an entry point is missing from the CUDA driver or the VFX runtime";
			return false;
		}
		m_bLoaded = true;
		return true;
	}

	bool Start(int W, int H, bool bHdr, std::string& error)
	{
		Release();
		m_bHdr = bHdr;
		if (!Load(error)) {
			return false;
		}
		unsigned version = 0;
		if (!Cu(cuInit(0), "cuInit", error) || !Cu(cuDeviceGet(&m_device, 0), "cuDeviceGet", error)
				|| !Cu(cuDevicePrimaryCtxRetain(&m_ctx, m_device), "cuDevicePrimaryCtxRetain", error)) {
			return false;
		}
		m_bRetained = true;
		if (!Cu(cuCtxPushCurrent(m_ctx), "cuCtxPushCurrent", error)) {
			return false;
		}
		int format = 0, type = 0;
		unsigned char layout = 0;
		const size_t bytes = 4 * (size_t)W * H;
		bool ok = Cu(cuStreamCreate(&m_stream, 0), "cuStreamCreate", error) && Cu(cuEventCreate(&m_ev[0], 0), "cuEventCreate", error)
			&& Cu(cuEventCreate(&m_ev[1], 0), "cuEventCreate", error)
			&& Cu(cuMemAlloc(&m_in[0], bytes), "cuMemAlloc", error) && Cu(cuMemAlloc(&m_in[1], bytes), "cuMemAlloc", error)
			&& Cu(cuMemAlloc(&m_out, bytes), "cuMemAlloc", error)
			&& Cv(getVersion(&version), "NvVFX_GetVersion", error)
			&& (bHdr || Cv(fromD3D(DXGI_FORMAT_B8G8R8A8_UNORM, &format, &type, &layout), "NvCVImage_FromD3DFormat", error));
		if (bHdr) {
			// RGB10A2 in a 32-bit word, which the SDK's FromD3DFormat does not know: the codes
			// Veyra found the SDK takes (pixel format 13, component type 11, interleaved).
			format = 13;
			type = 11;
			layout = 0;
		}
		CUdeviceptr const pixels[3] = { m_in[0], m_in[1], m_out };
		for (int i = 0; i < 3 && ok; i++) {
			ok = Cv(imageCreate(1, 1, format, type, layout, 0, 1, &m_image[i]), "NvCVImage_Create", error)
				&& Cv(imageInit(m_image[i], W, H, 4 * W, (void*)pixels[i], format, type, layout, 1), "NvCVImage_Init", error);
		}
		ok = ok && Cv(create("VideoFrameGeneration", &m_effect), "NvVFX_CreateEffect", error)
			&& Cv(setStream(m_effect, "CudaStream", m_stream), "CudaStream", error)
			&& Cv(setU32(m_effect, "InputWidth", W), "InputWidth", error) && Cv(setU32(m_effect, "InputHeight", H), "InputHeight", error)
			&& Cv(setU32(m_effect, "Mode", m_mode), "Mode", error)
			&& Cv(setU32(m_effect, "AutomaticShotChangeDetectionEnabled", m_bAutoCut ? 1u : 0u), "AutomaticShotChangeDetectionEnabled", error)
			&& Cv(setImage(m_effect, "SrcImage0", m_image[0]), "SrcImage0", error) && Cv(setImage(m_effect, "SrcImage1", m_image[1]), "SrcImage1", error)
			&& Cv(loadEffect(m_effect), "NvVFX_Load", error)
			&& Cv(setImage(m_effect, "DstImage0", m_image[2]), "DstImage0", error)
			&& Cv(setU32(m_effect, "FrameMultiplier", 2), "FrameMultiplier", error);
		CUcontext popped = nullptr;
		cuCtxPopCurrent(&popped);
		if (ok) {
			m_W = W;
			m_H = H;
			Out("  (VFG: VFX SDK 0x%08X, model %u, %dx%d)\n", version, m_mode, W, H);
		}
		return ok;
	}

	void Release()
	{
		if (!m_bLoaded) {
			return;
		}
		if (m_ctx) {
			cuCtxPushCurrent(m_ctx);
		}
		if (m_effect) {
			destroy(m_effect);
			m_effect = nullptr;
		}
		for (void*& img : m_image) {
			if (img) {
				imageDestroy(img);
				img = nullptr;
			}
		}
		for (CUdeviceptr* d : { &m_in[0], &m_in[1], &m_out }) {
			if (*d) {
				cuMemFree(*d);
				*d = 0;
			}
		}
		for (CUevent& e : m_ev) {
			if (e) {
				cuEventDestroy(e);
				e = nullptr;
			}
		}
		if (m_stream) {
			cuStreamDestroy(m_stream);
			m_stream = nullptr;
		}
		if (m_ctx) {
			CUcontext popped = nullptr;
			cuCtxPopCurrent(&popped);
		}
		if (m_bRetained) {
			cuDevicePrimaryCtxRelease(m_device);
			m_bRetained = false;
			m_ctx = nullptr;
		}
		m_W = m_H = 0;
		m_lastBefore = m_lastNow = nullptr;
	}

	CUresult (__stdcall* cuInit)(unsigned) = nullptr;
	CUresult (__stdcall* cuDeviceGet)(CUdevice*, int) = nullptr;
	CUresult (__stdcall* cuDevicePrimaryCtxRetain)(CUcontext*, CUdevice) = nullptr;
	CUresult (__stdcall* cuDevicePrimaryCtxRelease)(CUdevice) = nullptr;
	CUresult (__stdcall* cuCtxPushCurrent)(CUcontext) = nullptr;
	CUresult (__stdcall* cuCtxPopCurrent)(CUcontext*) = nullptr;
	CUresult (__stdcall* cuMemAlloc)(CUdeviceptr*, size_t) = nullptr;
	CUresult (__stdcall* cuMemFree)(CUdeviceptr) = nullptr;
	CUresult (__stdcall* cuMemcpyHtoD)(CUdeviceptr, const void*, size_t) = nullptr;
	CUresult (__stdcall* cuMemcpyDtoH)(void*, CUdeviceptr, size_t) = nullptr;
	CUresult (__stdcall* cuStreamCreate)(CUstream*, unsigned) = nullptr;
	CUresult (__stdcall* cuStreamDestroy)(CUstream) = nullptr;
	CUresult (__stdcall* cuEventCreate)(CUevent*, unsigned) = nullptr;
	CUresult (__stdcall* cuEventRecord)(CUevent, CUstream) = nullptr;
	CUresult (__stdcall* cuEventSynchronize)(CUevent) = nullptr;
	CUresult (__stdcall* cuEventElapsedTime)(float*, CUevent, CUevent) = nullptr;
	CUresult (__stdcall* cuEventDestroy)(CUevent) = nullptr;
	int (__cdecl* getVersion)(unsigned*) = nullptr;
	int (__cdecl* create)(const char*, void**) = nullptr;
	void (__cdecl* destroy)(void*) = nullptr;
	int (__cdecl* setU32)(void*, const char*, unsigned) = nullptr;
	int (__cdecl* setImage)(void*, const char*, void*) = nullptr;
	int (__cdecl* setStream)(void*, const char*, CUstream) = nullptr;
	int (__cdecl* loadEffect)(void*) = nullptr;
	int (__cdecl* run)(void*, int) = nullptr;
	int (__cdecl* imageCreate)(unsigned, unsigned, int, int, unsigned, unsigned, unsigned, void**) = nullptr;
	void (__cdecl* imageDestroy)(void*) = nullptr;
	int (__cdecl* imageInit)(void*, unsigned, unsigned, int, void*, int, int, unsigned, unsigned) = nullptr;
	int (__cdecl* fromD3D)(DXGI_FORMAT, int*, int*, unsigned char*) = nullptr;
	const char* (__cdecl* errorString)(int) = nullptr;

	unsigned m_mode;
	bool m_bAutoCut;
	bool m_bHdr = false;
	std::string m_name;
	bool m_bLoaded = false, m_bRetained = false;
	CUdevice m_device = 0;
	CUcontext m_ctx = nullptr;
	CUstream m_stream = nullptr;
	CUevent m_ev[2] = {};
	CUdeviceptr m_in[2] = {}, m_out = 0;
	void* m_image[3] = {};
	void* m_effect = nullptr;
	int m_W = 0, m_H = 0;
	const std::vector<uint8_t>* m_lastBefore = nullptr;
	const std::vector<uint8_t>* m_lastNow = nullptr;
};

// A Direct3D 12 device on the harness's GPU, for the generators that work there: the
// pictures and the vectors uploaded from the host, the picture made read back, and the GPU
// time between two marks.
class CFgD3D12
{
public:
	CComPtr<ID3D12Device> dev;
	CComPtr<ID3D12CommandQueue> queue;
	CComPtr<ID3D12CommandAllocator> alloc;
	CComPtr<ID3D12GraphicsCommandList> list;

	~CFgD3D12()
	{
		if (m_event) {
			CloseHandle(m_event);
		}
	}

	bool Init(std::string& error)
	{
		if (dev) {
			return true;
		}
		D3D12_COMMAND_QUEUE_DESC qd = {};
		qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		D3D12_QUERY_HEAP_DESC hd = {};
		hd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		hd.Count = 2;
		HRESULT hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev));
		if (SUCCEEDED(hr)) hr = dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
		if (SUCCEEDED(hr)) hr = dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
		if (SUCCEEDED(hr)) hr = dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&list));
		if (SUCCEEDED(hr)) hr = list->Close();
		if (SUCCEEDED(hr)) hr = dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence));
		if (SUCCEEDED(hr)) hr = dev->CreateQueryHeap(&hd, IID_PPV_ARGS(&m_queries));
		if (SUCCEEDED(hr)) m_queryRead = Buffer(16, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
		if (SUCCEEDED(hr)) hr = queue->GetTimestampFrequency(&m_freq);
		m_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		if (FAILED(hr) || !m_queryRead || !m_event) {
			error = std::format("the Direct3D 12 device (0x{:08X})", (unsigned)hr);
			dev.Release();
			return false;
		}
		return true;
	}

	CComPtr<ID3D12Resource> Texture(UINT W, UINT H, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags)
	{
		D3D12_HEAP_PROPERTIES hp = {};
		hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		d.Width = W;
		d.Height = H;
		d.DepthOrArraySize = 1;
		d.MipLevels = 1;
		d.Format = format;
		d.SampleDesc.Count = 1;
		d.Flags = flags;
		CComPtr<ID3D12Resource> r;
		dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r));
		return r;
	}

	CComPtr<ID3D12Resource> Buffer(UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state,
		D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE)
	{
		D3D12_HEAP_PROPERTIES hp = {};
		hp.Type = heap;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		d.Width = bytes;
		d.Height = 1;
		d.DepthOrArraySize = 1;
		d.MipLevels = 1;
		d.SampleDesc.Count = 1;
		d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		d.Flags = flags;
		CComPtr<ID3D12Resource> r;
		dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r));
		return r;
	}

	void Start()
	{
		alloc->Reset();
		list->Reset(alloc, nullptr);
		m_uploads.clear();
		m_reads.clear();
	}

	void Barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
	{
		D3D12_RESOURCE_BARRIER b = {};
		b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
		b.Transition.pResource = r;
		b.Transition.StateBefore = before;
		b.Transition.StateAfter = after;
		b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		list->ResourceBarrier(1, &b);
	}

	// Host rows of rowBytes into a texture left in COMMON.
	void Upload(ID3D12Resource* tex, const uint8_t* data, UINT rowBytes)
	{
		const D3D12_RESOURCE_DESC d = tex->GetDesc();
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {};
		UINT rows = 0;
		UINT64 rowSize = 0, total = 0;
		dev->GetCopyableFootprints(&d, 0, 1, 0, &fp, &rows, &rowSize, &total);
		CComPtr<ID3D12Resource> up = Buffer(total, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
		uint8_t* p = nullptr;
		up->Map(0, nullptr, (void**)&p);
		for (UINT y = 0; y < rows; y++) {
			memcpy(p + fp.Offset + (size_t)fp.Footprint.RowPitch * y, data + (size_t)rowBytes * y, rowBytes);
		}
		up->Unmap(0, nullptr);
		Barrier(tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
		D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
		dst.pResource = tex;
		dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		src.pResource = up;
		src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		src.PlacedFootprint = fp;
		list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		Barrier(tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
		m_uploads.push_back(up);
	}

	// A texture in COMMON copied out; Finish fills out.
	void ReadBack(ID3D12Resource* tex, UINT rowBytes, std::vector<uint8_t>* out)
	{
		const D3D12_RESOURCE_DESC d = tex->GetDesc();
		Read r;
		UINT rows = 0;
		UINT64 rowSize = 0, total = 0;
		dev->GetCopyableFootprints(&d, 0, 1, 0, &r.fp, &rows, &rowSize, &total);
		r.buffer = Buffer(total, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
		r.rows = rows;
		r.rowBytes = rowBytes;
		r.out = out;
		Barrier(tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
		D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
		src.pResource = tex;
		src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		dst.pResource = r.buffer;
		dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		dst.PlacedFootprint = r.fp;
		list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		Barrier(tex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
		m_reads.push_back(r);
	}

	void Mark(UINT i) { list->EndQuery(m_queries, D3D12_QUERY_TYPE_TIMESTAMP, i); }

	// Run what was recorded and wait for it; the GPU time between marks 0 and 1, if made.
	bool Finish(double* ms, std::string& error)
	{
		if (ms) {
			list->ResolveQueryData(m_queries, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, m_queryRead, 0);
		}
		HRESULT hr = list->Close();
		if (FAILED(hr)) {
			error = std::format("the Direct3D 12 list (0x{:08X})", (unsigned)hr);
			return false;
		}
		ID3D12CommandList* lists[] = { list };
		queue->ExecuteCommandLists(1, lists);
		queue->Signal(m_fence, ++m_value);
		if (m_fence->GetCompletedValue() < m_value) {
			m_fence->SetEventOnCompletion(m_value, m_event);
			if (WaitForSingleObject(m_event, 10000) != WAIT_OBJECT_0) {
				error = "the Direct3D 12 work did not finish";
				return false;
			}
		}
		if (FAILED(dev->GetDeviceRemovedReason())) {
			error = std::format("the Direct3D 12 device was removed (0x{:08X})", (unsigned)dev->GetDeviceRemovedReason());
			return false;
		}
		for (Read& r : m_reads) {
			uint8_t* p = nullptr;
			r.buffer->Map(0, nullptr, (void**)&p);
			r.out->resize((size_t)r.rowBytes * r.rows);
			for (UINT y = 0; y < r.rows; y++) {
				memcpy(r.out->data() + (size_t)r.rowBytes * y, p + r.fp.Offset + (size_t)r.fp.Footprint.RowPitch * y, r.rowBytes);
			}
			r.buffer->Unmap(0, nullptr);
		}
		if (ms) {
			UINT64* t = nullptr;
			m_queryRead->Map(0, nullptr, (void**)&t);
			*ms = m_freq ? (double)(t[1] - t[0]) * 1000.0 / m_freq : -1;
			m_queryRead->Unmap(0, nullptr);
		}
		return true;
	}

private:
	struct Read {
		CComPtr<ID3D12Resource> buffer;
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {};
		UINT rows = 0, rowBytes = 0;
		std::vector<uint8_t>* out = nullptr;
	};
	CComPtr<ID3D12Fence> m_fence;
	UINT64 m_value = 0;
	HANDLE m_event = nullptr;
	CComPtr<ID3D12QueryHeap> m_queries;
	CComPtr<ID3D12Resource> m_queryRead;
	UINT64 m_freq = 0;
	std::vector<CComPtr<ID3D12Resource>> m_uploads;
	std::vector<Read> m_reads;
};

// An NGX parameter block of our own, for a runtime that has none to give (ANR's DLL, which
// is a whole NGX provider of its own); the same as Veyra's.
class CFgNgxParams final : public NVSDK_NGX_Parameter
{
	struct Value {
		int kind = 0;   // 1 number, 2 pointer
		double number = 0;
		unsigned long long whole = 0;
		void* pointer = nullptr;
	};
	std::map<std::string, Value> m_values;
	template <class T>
	NVSDK_NGX_Result Number(const char* n, T* o) const
	{
		const auto i = m_values.find(n);
		if (!o || i == m_values.end() || i->second.kind != 1) {
			return (NVSDK_NGX_Result)0xBAD00005;   // FAIL_InvalidParameter
		}
		*o = std::is_integral_v<T> ? (T)i->second.whole : (T)i->second.number;
		return (NVSDK_NGX_Result)1;
	}
	template <class T>
	NVSDK_NGX_Result Pointer(const char* n, T** o) const
	{
		const auto i = m_values.find(n);
		if (!o || i == m_values.end() || i->second.kind != 2) {
			return (NVSDK_NGX_Result)0xBAD00005;
		}
		*o = (T*)i->second.pointer;
		return (NVSDK_NGX_Result)1;
	}
	void SetNumber(const char* n, double v, unsigned long long w) { Value& x = m_values[n]; x.kind = 1; x.number = v; x.whole = w; }
	void SetPointer(const char* n, void* p) { Value& x = m_values[n]; x.kind = 2; x.pointer = p; }

public:
	void Set(const char* n, unsigned long long v) override { SetNumber(n, (double)v, v); }
	void Set(const char* n, float v) override { SetNumber(n, v, (unsigned long long)(long long)v); }
	void Set(const char* n, double v) override { SetNumber(n, v, (unsigned long long)(long long)v); }
	void Set(const char* n, unsigned int v) override { SetNumber(n, v, v); }
	void Set(const char* n, int v) override { SetNumber(n, v, (unsigned long long)(long long)v); }
	void Set(const char* n, ID3D11Resource* v) override { SetPointer(n, v); }
	void Set(const char* n, ID3D12Resource* v) override { SetPointer(n, v); }
	void Set(const char* n, void* v) override { SetPointer(n, v); }
	NVSDK_NGX_Result Get(const char* n, unsigned long long* o) const override { return Number(n, o); }
	NVSDK_NGX_Result Get(const char* n, float* o) const override { return Number(n, o); }
	NVSDK_NGX_Result Get(const char* n, double* o) const override { return Number(n, o); }
	NVSDK_NGX_Result Get(const char* n, unsigned int* o) const override { return Number(n, o); }
	NVSDK_NGX_Result Get(const char* n, int* o) const override { return Number(n, o); }
	NVSDK_NGX_Result Get(const char* n, ID3D11Resource** o) const override { return Pointer(n, o); }
	NVSDK_NGX_Result Get(const char* n, ID3D12Resource** o) const override { return Pointer(n, o); }
	NVSDK_NGX_Result Get(const char* n, void** o) const override { return Pointer(n, o); }
	void Reset() override { m_values.clear(); }
};

// DLSS Frame Generation through NGX itself, as the frame generation branch drove it
// (aab07d17): NVIDIA's, through the driver's core with nvngx_dlssg.dll from
// external\framegen\Streamline\bin\x64; or Apex Compute's ANR FG, whose nvngx_dlssg.dll in
// external\anr\addon is a whole NGX provider of its own and is called as Veyra calls it.
// A camera that does not move, orthographic, a constant depth, vectors in pixels. The two
// cannot share a process (the same DLL name): give each a run of its own.
class CFgNgx : public IFgGenerator
{
	typedef NVSDK_NGX_Result (__cdecl* PFN_Caps)(NVSDK_NGX_Parameter** out);
	typedef NVSDK_NGX_Result (__cdecl* PFN_Allocate)(NVSDK_NGX_Parameter** out);
	typedef NVSDK_NGX_Result (__cdecl* PFN_Destroy)(NVSDK_NGX_Parameter* p);
	typedef NVSDK_NGX_Result (__cdecl* PFN_Init)(unsigned long long, const wchar_t*, ID3D12Device*, uint32_t, const void*);
	static constexpr uint32_t kFeature = 11;   // NVSDK_NGX_Feature_FrameGeneration

public:
	explicit CFgNgx(bool bAnr) : m_bAnr(bAnr) {}
	~CFgNgx() override
	{
		if (m_handle && m_release) {
			m_release(m_handle);
		}
		if (m_params && m_destroy) {
			m_destroy(m_params);
		}
		if (m_bStarted && m_d3d.dev) {
			if (m_bAnr) {
				if (m_shutdownAnr) {
					m_shutdownAnr(m_d3d.dev);
				}
			} else if (m_shutdownCore) {
				uint32_t out = 0;
				m_shutdownCore(m_d3d.dev, &out);
			}
		}
	}
	const char* Name() const override { return m_name.empty() ? (m_bAnr ? "ANR FG" : "DLSS FG") : m_name.c_str(); }

	bool Begin(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, std::string& error) override
	{
		m_bHdr = p.bHdr;
		if (!Ensure(p.W, p.H, error)) {
			return false;
		}
		std::vector<uint8_t> none(4 * (size_t)p.W * p.H, 0);
		std::vector<uint8_t> out;
		if (Evaluate(*p.now, none, 1, 1, true, out, nullptr, error)) {
			return true;
		}
		// DLSS-G refuses its first picture now and then (0xBAD00005, the same call that passes
		// on another run): the feature made again, and the picture given once more.
		Out("  (%s: %s; the feature made again)\n", Name(), error.c_str());
		m_release(m_handle);
		m_handle = nullptr;
		m_W = m_H = 0;
		return Ensure(p.W, p.H, error) && Evaluate(*p.now, none, 1, 1, true, out, nullptr, error);
	}

	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float, int index, int count, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		m_bHdr = p.bHdr;
		if (!Ensure(p.W, p.H, error)) {
			return false;
		}
		if ((unsigned)count > m_maxCount) {
			error = std::format("makes at most {} between two", m_maxCount);
			return false;
		}
		if (index == 1) {
			// The source's vectors for this pair, as the generator is given them.
			CComPtr<ID3D11Resource> field;
			p.vectors->GetResource(&field);
			if (!ReadTexture(dev, ctx, (ID3D11Texture2D*)field.p, 4, m_vectors)) {
				error = "the vectors read back";
				return false;
			}
			m_frameId++;
		}
		// ANR runs its network on Vulkan, which the timestamps of our Direct3D 12 queue do not
		// see: its cost is the time the call and the wait for it take, the upload included.
		LARGE_INTEGER f, t0, t1;
		QueryPerformanceFrequency(&f);
		QueryPerformanceCounter(&t0);
		bool ok = Evaluate(*p.now, m_vectors, (unsigned)index, (unsigned)count, false, out, &ms, error);
		QueryPerformanceCounter(&t1);
		if (m_bAnr && ok) {
			// And it writes the picture after our queue's fence has passed: read it again until it
			// has changed from what the fence left and then stays as it is, for 250 ms at most.
			std::vector<uint8_t> before = out, again;
			bool bChanged = false;
			for (int poll = 0; poll < 250; poll++) {
				Sleep(1);
				m_d3d.Start();
				m_d3d.ReadBack(m_output, 4 * p.W, &again);
				if (!m_d3d.Finish(nullptr, error)) {
					return false;
				}
				QueryPerformanceCounter(&t1);
				if (!bChanged) {
					bChanged = again != before;
				} else if (again == out) {
					break;
				}
				out.swap(again);
			}
			ms = (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart;
		}
		return ok;
	}

private:
	bool Ensure(int W, int H, std::string& error)
	{
		if (m_handle && m_W == W && m_H == H) {
			return true;
		}
		if (!m_bStarted && !Start(error)) {
			return false;
		}
		if (m_handle) {
			m_release(m_handle);
			m_handle = nullptr;
		}
		const DXGI_FORMAT format = m_bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
		m_backbuffer = m_d3d.Texture(W, H, format, D3D12_RESOURCE_FLAG_NONE);
		m_mvecs = m_d3d.Texture(W, H, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_NONE);
		m_depth = m_d3d.Texture(W, H, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE);
		m_output = m_d3d.Texture(W, H, format, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
		m_flags = m_d3d.Buffer(4, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
		if (!m_backbuffer || !m_mvecs || !m_depth || !m_output || !m_flags) {
			error = "the generator's textures";
			return false;
		}
		NVSDK_NGX_Parameter* const q = m_params;
		q->Set("CreationNodeMask", 1u);
		q->Set("VisibilityNodeMask", 1u);
		q->Set("Width", (unsigned)W);
		q->Set("Height", (unsigned)H);
		q->Set("DLSSG.BackbufferFormat", (unsigned)format);
		q->Set("DLSSG.InternalWidth", (unsigned)W);
		q->Set("DLSSG.InternalHeight", (unsigned)H);
		q->Set("DLSSG.DynamicResolution", 1u);
		m_d3d.Start();
		std::vector<float> depth((size_t)W * H, 0.5f);
		m_d3d.Upload(m_depth, (const uint8_t*)depth.data(), 4 * W);
		const NVSDK_NGX_Result r = m_create(m_d3d.list, kFeature, q, &m_handle);
		if (!m_d3d.Finish(nullptr, error)) {
			return false;
		}
		if (NGX_FAILED(r) || !m_handle) {
			m_handle = nullptr;
			error = std::format("the feature was not made at {}x{}: 0x{:08X}", W, H, (unsigned)r);
			return false;
		}
		unsigned maxCount = 0;
		if (q->Get("DLSSG.MultiFrameCountMax", &maxCount) == 1 && maxCount) {
			m_maxCount = maxCount;
		}
		// A feature evaluated at once after it was made refused its picture now and then (and
		// in HDR every time); the frame generation branch's probe never did that: a moment for
		// it first.
		Sleep(static_cast<DWORD>(_wtoi(_wgetenv(L"MPCVR_FG_NGXSETTLE") ? _wgetenv(L"MPCVR_FG_NGXSETTLE") : L"100")));
		m_W = W;
		m_H = H;
		m_name = std::format("{}, at most {} between two", m_bAnr ? "ANR FG" : "DLSS FG", m_maxCount);
		Out("  (%s, %dx%d)\n", m_name.c_str(), W, H);
		return true;
	}

	bool Start(std::string& error)
	{
		if (!m_d3d.Init(error)) {
			return false;
		}
		NVSDK_NGX_Result r = (NVSDK_NGX_Result)0xBAD00000;
		if (m_bAnr) {
			wchar_t full[MAX_PATH] = {};
			GetFullPathNameW(L"..\\..\\external\\anr\\addon\\Apex Neural Rendering FG\\dlssg", MAX_PATH, full, nullptr);
			const std::wstring dll = std::wstring(full) + L"\\nvngx_dlssg.dll";
			m_module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
			if (!m_module) {
				error = std::format("ANR: {} not loaded ({})", (const char*)CW2A(dll.c_str()), GetLastError());
				return false;
			}
			auto init = (PFN_Init)GetProcAddress(m_module, "NVSDK_NGX_D3D12_Init_Ext");
			auto populate = (PFN_NGX_D3D12_PopulateParameters)GetProcAddress(m_module, "NVSDK_NGX_D3D12_PopulateParameters_Impl");
			m_create = (PFN_NGX_D3D12_CreateFeature)GetProcAddress(m_module, "NVSDK_NGX_D3D12_CreateFeature");
			m_evaluate = (PFN_NGX_D3D12_EvaluateFeature)GetProcAddress(m_module, "NVSDK_NGX_D3D12_EvaluateFeature");
			m_release = (PFN_NGX_D3D12_ReleaseFeature)GetProcAddress(m_module, "NVSDK_NGX_D3D12_ReleaseFeature");
			m_shutdownAnr = (PFN_NGX_D3D12_Shutdown1)GetProcAddress(m_module, "NVSDK_NGX_D3D12_Shutdown1");
			if (!init || !populate || !m_create || !m_evaluate || !m_release || !m_shutdownAnr) {
				error = "ANR: an NGX entry point is missing";
				return false;
			}
			r = init(1, full, m_d3d.dev, 0x15, nullptr);
			if (NGX_FAILED(r)) {
				error = std::format("ANR did not start: 0x{:08X}", (unsigned)r);
				return false;
			}
			m_bStarted = true;
			m_params = &m_ownParams;
			r = populate(m_params);
			if (NGX_FAILED(r)) {
				error = std::format("ANR gave no parameters: 0x{:08X}", (unsigned)r);
				return false;
			}
		} else {
			m_module = NgxRuntime::Load(nullptr);
			if (!m_module) {
				error = "the driver's NGX runtime (_nvngx.dll) was not found";
				return false;
			}
			auto init = (PFN_Init)GetProcAddress(m_module, "NVSDK_NGX_D3D12_Init_Ext");
			auto caps = (PFN_Caps)GetProcAddress(m_module, "NVSDK_NGX_D3D12_GetCapabilityParameters");
			auto allocate = (PFN_Allocate)GetProcAddress(m_module, "NVSDK_NGX_D3D12_AllocateParameters");
			m_destroy = (PFN_Destroy)GetProcAddress(m_module, "NVSDK_NGX_D3D12_DestroyParameters");
			m_create = (PFN_NGX_D3D12_CreateFeature)GetProcAddress(m_module, "NVSDK_NGX_D3D12_CreateFeature");
			m_evaluate = (PFN_NGX_D3D12_EvaluateFeature)GetProcAddress(m_module, "NVSDK_NGX_D3D12_EvaluateFeature");
			m_release = (PFN_NGX_D3D12_ReleaseFeature)GetProcAddress(m_module, "NVSDK_NGX_D3D12_ReleaseFeature");
			m_shutdownCore = (PFN_NGX_D3D12_Shutdown1_Core)GetProcAddress(m_module, "NVSDK_NGX_D3D12_Shutdown1");
			if (!init || !caps || !allocate || !m_destroy || !m_create || !m_evaluate || !m_release || !m_shutdownCore) {
				error = "the driver's NGX runtime lacks a Direct3D 12 entry point";
				return false;
			}
			wchar_t full[MAX_PATH] = {};
			GetFullPathNameW(L"..\\..\\external\\framegen\\Streamline\\bin\\x64", MAX_PATH, full, nullptr);
			const wchar_t* paths[1] = { full };
			NVSDK_NGX_FeatureCommonInfo fci = {};
			fci.PathListInfo.Path = paths;
			fci.PathListInfo.Length = 1;
			// NGX's own log, which names a parameter it refuses, into fg_ngx.log.
			fci.LoggingInfo.LoggingCallback = [](const char* message, NVSDK_NGX_Logging_Level, uint32_t) {
				static FILE* log = _wfopen(L"fg_ngx.log", L"w");
				if (log && message) {
					fputs(message, log);
					fflush(log);
				}
			};
			fci.LoggingInfo.MinimumLoggingLevel = _wgetenv(L"MPCVR_FG_NGXVERBOSE") ? NGX_LOGGING_VERBOSE : NGX_LOGGING_ON;
			fci.LoggingInfo.DisableOtherLoggingSinks = true;
			wchar_t temp[MAX_PATH] = {};
			GetTempPathW(MAX_PATH, temp);
			for (const uint32_t version : { 0x15u, 0x14u, 0x13u }) {
				r = init(NGX_DLSSNR_APPID, temp, m_d3d.dev, version, &fci);
				if (r != (NVSDK_NGX_Result)0xBAD00006) {   // FAIL_OutOfDate
					break;
				}
			}
			if (NGX_FAILED(r)) {
				error = std::format("NGX did not start on Direct3D 12: 0x{:08X}", (unsigned)r);
				return false;
			}
			m_bStarted = true;
			NVSDK_NGX_Parameter* c = nullptr;
			if (NGX_FAILED(caps(&c)) || !c) {
				error = "NGX gave no capabilities";
				return false;
			}
			int available = 0;
			unsigned maxCount = 0;
			c->Get("FrameGeneration.Available", &available);
			c->Get("DLSSG.MultiFrameCountMax", &maxCount);
			m_destroy(c);
			if (!available) {
				error = "DLSS Frame Generation is not available on this card";
				return false;
			}
			m_maxCount = std::max(1u, maxCount);
			if (NGX_FAILED(allocate(&m_params)) || !m_params) {
				error = "NGX gave no parameters";
				return false;
			}
		}
		return true;
	}

	bool Evaluate(const std::vector<uint8_t>& picture, const std::vector<uint8_t>& vectors, unsigned index, unsigned count, bool bReset,
		std::vector<uint8_t>& out, double* ms, std::string& error)
	{
		const int W = m_W, H = m_H;
		m_d3d.Start();
		if (index == 1) {
			m_d3d.Upload(m_backbuffer, picture.data(), 4 * W);
			m_d3d.Upload(m_mvecs, vectors.data(), 4 * W);
		}
		// ANR copies the depth and the vectors through its Vulkan bridge, and takes them in
		// COPY_DEST where NVIDIA's reads them as shader resources (Veyra, DlssFgBackend.cpp).
		const D3D12_RESOURCE_STATES inputs = m_bAnr ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		m_d3d.Barrier(m_backbuffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		m_d3d.Barrier(m_mvecs, D3D12_RESOURCE_STATE_COMMON, inputs);
		m_d3d.Barrier(m_depth, D3D12_RESOURCE_STATE_COMMON, inputs);
		m_d3d.Barrier(m_output, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

		const float nearZ = 0.1f, farZ = 1000.0f, aspect = (float)W / H;
		float viewToClip[4][4] = {}, clipToView[4][4] = {}, identity[4][4] = {};
		for (int i = 0; i < 4; i++) {
			identity[i][i] = 1.0f;
		}
		if (m_bAnr) {
			// Veyra's camera for it: a perspective one, a quarter turn wide, its inverse to match.
			const float px = 1.0f / aspect, pz = farZ / (farZ - nearZ), pw = -nearZ * pz;
			viewToClip[0][0] = px;
			viewToClip[1][1] = 1.0f;
			viewToClip[2][2] = pz;
			viewToClip[2][3] = 1.0f;
			viewToClip[3][2] = pw;
			clipToView[0][0] = 1.0f / px;
			clipToView[1][1] = 1.0f;
			clipToView[2][3] = 1.0f / pw;
			clipToView[3][2] = 1.0f;
			clipToView[3][3] = -pz / pw;
		} else {
			viewToClip[0][0] = 1.0f / aspect;
			viewToClip[1][1] = 1.0f;
			viewToClip[2][2] = 1.0f / (nearZ - farZ);
			viewToClip[3][2] = farZ / (farZ - nearZ);
			viewToClip[3][3] = 1.0f;
			clipToView[0][0] = aspect;
			clipToView[1][1] = 1.0f;
			clipToView[2][2] = nearZ - farZ;
			clipToView[3][2] = farZ;
			clipToView[3][3] = 1.0f;
		}

		NVSDK_NGX_Parameter* const p = m_params;
		auto rect = [&](const char* base, unsigned x, unsigned y, unsigned w, unsigned h) {
			p->Set((std::string(base) + "BaseX").c_str(), x);
			p->Set((std::string(base) + "BaseY").c_str(), y);
			p->Set((std::string(base) + "Width").c_str(), w);
			p->Set((std::string(base) + "Height").c_str(), h);
		};
		p->Set("DLSSG.BackbufferFrameID", (unsigned long long)m_frameId);
		p->Set("DLSSG.Backbuffer", m_backbuffer.p);
		p->Set("DLSSG.MVecs", m_mvecs.p);
		p->Set("DLSSG.Depth", m_depth.p);
		p->Set("DLSSG.HUDLess", (ID3D12Resource*)nullptr);
		p->Set("DLSSG.UI", (ID3D12Resource*)nullptr);
		p->Set("DLSSG.UIAlpha", (ID3D12Resource*)nullptr);
		p->Set("DLSSG.BidirectionalDistortionField", (ID3D12Resource*)nullptr);
		p->Set("DLSSG.OutputInterpolated", m_output.p);
		p->Set("DLSSG.OutputReal", (ID3D12Resource*)nullptr);
		p->Set("DLSSG.OutputDisableInterpolation", m_flags.p);
		p->Set("DLSSG.MultiFrameCount", count);
		p->Set("DLSSG.MultiFrameIndex", index);
		p->Set("DLSSG.CameraViewToClip", (void*)viewToClip);
		p->Set("DLSSG.ClipToCameraView", (void*)clipToView);
		p->Set("DLSSG.ClipToLensClip", (void*)identity);
		p->Set("DLSSG.ClipToPrevClip", (void*)identity);
		p->Set("DLSSG.PrevClipToClip", (void*)identity);
		p->Set("DLSSG.JitterOffsetX", 0.0f);
		p->Set("DLSSG.JitterOffsetY", 0.0f);
		p->Set("DLSSG.MvecScaleX", 1.0f);
		p->Set("DLSSG.MvecScaleY", 1.0f);
		p->Set("DLSSG.CameraPinholeOffsetX", 0.0f);
		p->Set("DLSSG.CameraPinholeOffsetY", 0.0f);
		const char* const axes[3] = { "X", "Y", "Z" };
		const float up[3] = { 0, 1, 0 }, right[3] = { 1, 0, 0 }, fwd[3] = { 0, 0, 1 };
		for (int k = 0; k < 3; k++) {
			p->Set((std::string("DLSSG.CameraPos") + axes[k]).c_str(), 0.0f);
			p->Set((std::string("DLSSG.CameraUp") + axes[k]).c_str(), up[k]);
			p->Set((std::string("DLSSG.CameraRight") + axes[k]).c_str(), right[k]);
			p->Set((std::string("DLSSG.CameraFwd") + axes[k]).c_str(), fwd[k]);
		}
		p->Set("DLSSG.CameraNear", nearZ);
		p->Set("DLSSG.CameraFar", farZ);
		p->Set("DLSSG.CameraFOV", m_bAnr ? 1.5707963f : 1.04719755f);
		p->Set("DLSSG.CameraAspectRatio", aspect);
		p->Set("DLSSG.ColorBuffersHDR", m_bHdr ? 1u : 0u);
		p->Set("DLSSG.DepthInverted", m_bAnr ? 0u : 1u);
		p->Set("DLSSG.CameraMotionIncluded", 1u);
		p->Set("DLSSG.Reset", bReset ? 1u : 0u);
		p->Set("DLSSG.AutomodeOverrideReset", 0u);
		p->Set("DLSSG.NotRenderingGameFrames", 0u);
		p->Set("DLSSG.OrthoProjection", m_bAnr ? 0u : 1u);
		p->Set("DLSSG.MvecInvalidValue", FLT_MAX);
		p->Set("DLSSG.MvecDilated", 0u);
		p->Set("DLSSG.MenuDetectionEnabled", 0u);
		rect("DLSSG.MVecsSubrect", 0, 0, W, H);
		rect("DLSSG.DepthSubrect", 0, 0, W, H);
		rect("DLSSG.HUDLessSubrect", 0, 0, 0, 0);
		rect("DLSSG.UISubrect", 0, 0, 0, 0);
		rect("DLSSG.UIAlphaSubrect", 0, 0, 0, 0);
		rect("DLSSG.BidirectionalDistortionFieldSubrect", 0, 0, 0, 0);
		rect("DLSSG.InputBackbufferSubrect", 0, 0, W, H);
		rect("DLSSG.OutputInterpolatedSubrect", 0, 0, W, H);
		rect("DLSSG.OutputRealSubrect", 0, 0, 0, 0);
		p->Set("DLSSG.BidirectionalDistortionFieldLowPrecision.IsLowPrecision", 0u);
		p->Set("DLSSG.BidirectionalDistortionFieldLowPrecision.Bias", 0.0f);
		p->Set("DLSSG.BidirectionalDistortionFieldLowPrecision.Scale", 0.0f);
		p->Set("DLSSG.MinRelativeLinearDepthObjectSeparation", 0.0f);

		if (ms) {
			m_d3d.Mark(0);
		}
		const NVSDK_NGX_Result r = m_evaluate(m_d3d.list, m_handle, p, nullptr);
		if (ms) {
			m_d3d.Mark(1);
		}
		m_d3d.Barrier(m_output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Barrier(m_depth, inputs, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Barrier(m_mvecs, inputs, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Barrier(m_backbuffer, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.ReadBack(m_output, 4 * W, &out);
		if (!m_d3d.Finish(ms, error)) {
			return false;
		}
		if (NGX_FAILED(r)) {
			// What the vectors held, for a refusal that depends on them.
			size_t bad = 0;
			float largest = 0;
			std::vector<float> v(vectors.size() / 2);
			DirectX::PackedVector::XMConvertHalfToFloatStream(v.data(), sizeof(float), (const HALF*)vectors.data(), sizeof(HALF), v.size());
			for (float x : v) {
				if (!std::isfinite(x)) {
					bad++;
				} else {
					largest = std::max(largest, std::abs(x));
				}
			}
			error = std::format("the picture refused: 0x{:08X} (vectors: {} not finite, largest {:.1f} px)", (unsigned)r, bad, largest);
			return false;
		}
		// Whether the picture was whole when read: read it again a while later, and count
		// what changed (MPCVR_FG_REREAD=1).
		static const bool bReread = _wgetenv(L"MPCVR_FG_REREAD") != nullptr;
		if (bReread && !bReset) {
			Sleep(100);
			std::vector<uint8_t> again;
			m_d3d.Start();
			m_d3d.ReadBack(m_output, 4 * W, &again);
			if (m_d3d.Finish(nullptr, error)) {
				size_t differ = 0;
				for (size_t i = 0; i < out.size(); i++) {
					differ += out[i] != again[i];
				}
				Out("  (%s: %zu bytes of the picture changed 100 ms after it was read)\n", Name(), differ);
			}
		}
		return true;
	}

	bool m_bAnr;
	bool m_bHdr = false;
	std::string m_name;
	CFgD3D12 m_d3d;
	HMODULE m_module = nullptr;
	bool m_bStarted = false;
	PFN_NGX_D3D12_CreateFeature m_create = nullptr;
	PFN_NGX_D3D12_EvaluateFeature m_evaluate = nullptr;
	PFN_NGX_D3D12_ReleaseFeature m_release = nullptr;
	PFN_NGX_D3D12_Shutdown1 m_shutdownAnr = nullptr;
	PFN_NGX_D3D12_Shutdown1_Core m_shutdownCore = nullptr;
	PFN_Destroy m_destroy = nullptr;
	CFgNgxParams m_ownParams;
	NVSDK_NGX_Parameter* m_params = nullptr;
	NVSDK_NGX_Handle* m_handle = nullptr;
	unsigned m_maxCount = 1;
	int m_W = 0, m_H = 0;
	unsigned long long m_frameId = 0;
	CComPtr<ID3D12Resource> m_backbuffer, m_mvecs, m_depth, m_output, m_flags;
	std::vector<uint8_t> m_vectors;
};

#ifdef HAVE_FFX_FG
// AMD FSR 3.1's frame generation, as the frame generation branch drove it (53867d3b): the
// signed loader and provider of the FidelityFX SDK, no swap chain of FSR's (the
// generation alone, into our texture), a camera that does not move, one depth everywhere,
// the vectors in pixels.
class CFgFsr : public IFgGenerator
{
public:
	~CFgFsr() override
	{
		if (m_ctx) {
			m_destroy(&m_ctx, nullptr);
		}
	}
	const char* Name() const override { return m_name.empty() ? "FSR 3.1 FG" : m_name.c_str(); }

	bool Begin(ID3D11Device*, ID3D11DeviceContext*, const FgPair& p, std::string& error) override
	{
		m_bHdr = p.bHdr;
		if (!Ensure(p.W, p.H, error)) {
			return false;
		}
		std::vector<uint8_t> none(4 * (size_t)p.W * p.H, 0), out;
		return Run(*p.now, none, true, out, nullptr, error);
	}

	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float, int index, int count, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if (count != 1) {
			error = "makes one picture between two (its outputs past the first stay empty)";
			return false;
		}
		m_bHdr = p.bHdr;
		if (!Ensure(p.W, p.H, error)) {
			return false;
		}
		CComPtr<ID3D11Resource> field;
		p.vectors->GetResource(&field);
		std::vector<uint8_t> vectors;
		if (!ReadTexture(dev, ctx, (ID3D11Texture2D*)field.p, 4, vectors)) {
			error = "the vectors read back";
			return false;
		}
		return Run(*p.now, vectors, false, out, &ms, error);
	}

private:
	bool Ensure(int W, int H, std::string& error)
	{
		if (m_ctx && m_W == W && m_H == H) {
			return true;
		}
		if (!m_d3d.Init(error)) {
			return false;
		}
		if (!m_create) {
			wchar_t full[MAX_PATH] = {};
			GetFullPathNameW(L"..\\..\\external\\framegen\\FidelityFX-SDK\\Kits\\FidelityFX\\signedbin\\", MAX_PATH, full, nullptr);
			HMODULE provider = LoadLibraryExW((std::wstring(full) + L"amd_fidelityfx_framegeneration_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
			HMODULE loader = LoadLibraryExW((std::wstring(full) + L"amd_fidelityfx_loader_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
			if (!provider || !loader) {
				error = "FSR: the FidelityFX loader or provider was not loaded";
				return false;
			}
			m_create = (PfnFfxCreateContext)GetProcAddress(loader, "ffxCreateContext");
			m_destroy = (PfnFfxDestroyContext)GetProcAddress(loader, "ffxDestroyContext");
			m_configure = (PfnFfxConfigure)GetProcAddress(loader, "ffxConfigure");
			m_dispatch = (PfnFfxDispatch)GetProcAddress(loader, "ffxDispatch");
			if (!m_create || !m_destroy || !m_configure || !m_dispatch) {
				m_create = nullptr;
				error = "FSR: the loader lacks an entry point";
				return false;
			}
		}
		if (m_ctx) {
			m_destroy(&m_ctx, nullptr);
			m_ctx = nullptr;
		}
		ffxCreateBackendDX12Desc backend = {};
		backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
		backend.device = m_d3d.dev;
		ffxCreateContextDescFrameGenerationVersion version = {};
		version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
		version.header.pNext = &backend.header;
		version.version = FFX_FRAMEGENERATION_VERSION;
		ffxCreateContextDescFrameGeneration desc = {};
		desc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
		desc.header.pNext = &version.header;
		desc.displaySize = { (uint32_t)W, (uint32_t)H };
		desc.maxRenderSize = { (uint32_t)W, (uint32_t)H };
		const DXGI_FORMAT format = m_bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.flags = m_bHdr ? FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE : 0;
		desc.backBufferFormat = ffxApiGetSurfaceFormatDX12(format);
		const ffxReturnCode_t r = m_create(&m_ctx, &desc.header, nullptr);
		if (r != FFX_API_RETURN_OK || !m_ctx) {
			m_ctx = nullptr;
			error = std::format("FSR refused a context at {}x{}: {}", W, H, (unsigned)r);
			return false;
		}
		m_picture = m_d3d.Texture(W, H, format, D3D12_RESOURCE_FLAG_NONE);
		m_motion = m_d3d.Texture(W, H, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_NONE);
		m_depth = m_d3d.Texture(W, H, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE);
		m_output = m_d3d.Texture(W, H, format, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
		if (!m_picture || !m_motion || !m_depth || !m_output) {
			error = "FSR's textures";
			return false;
		}
		m_d3d.Start();
		std::vector<float> depth((size_t)W * H, 0.5f);
		m_d3d.Upload(m_depth, (const uint8_t*)depth.data(), 4 * W);
		if (!m_d3d.Finish(nullptr, error)) {
			return false;
		}
		m_W = W;
		m_H = H;
		m_name = "FSR 3.1 FG";
		Out("  (%s, %dx%d)\n", m_name.c_str(), W, H);
		return true;
	}

	bool Run(const std::vector<uint8_t>& picture, const std::vector<uint8_t>& vectors, bool bReset, std::vector<uint8_t>& out, double* ms, std::string& error)
	{
		const int W = m_W, H = m_H;
		m_frameId++;
		ffxConfigureDescFrameGeneration cfg = {};
		cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
		cfg.frameGenerationEnabled = true;
		cfg.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
		cfg.generationRect = { 0, 0, W, H };
		cfg.frameID = m_frameId;
		ffxReturnCode_t r = m_configure(&m_ctx, &cfg.header);
		if (r != FFX_API_RETURN_OK) {
			error = std::format("FSR refused its configuration: {}", (unsigned)r);
			return false;
		}
		m_d3d.Start();
		m_d3d.Upload(m_picture, picture.data(), 4 * W);
		m_d3d.Upload(m_motion, vectors.data(), 4 * W);
		m_d3d.Barrier(m_picture, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		m_d3d.Barrier(m_motion, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		m_d3d.Barrier(m_depth, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
		m_d3d.Barrier(m_output, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		if (ms) {
			m_d3d.Mark(0);
		}
		ffxDispatchDescFrameGenerationPrepareV2 prep = {};
		prep.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
		prep.frameID = m_frameId;
		prep.commandList = m_d3d.list;
		prep.renderSize = { (uint32_t)W, (uint32_t)H };
		prep.motionVectorScale = { 1.0f, 1.0f };
		prep.frameTimeDelta = 40.0f;
		prep.reset = bReset;
		prep.cameraNear = 0.1f;
		prep.cameraFar = 100.0f;
		prep.cameraFovAngleVertical = 1.0f;
		prep.viewSpaceToMetersFactor = 1.0f;
		prep.depth = ffxApiGetResourceDX12(m_depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
		prep.motionVectors = ffxApiGetResourceDX12(m_motion, FFX_API_RESOURCE_STATE_COMPUTE_READ);
		prep.cameraUp[1] = 1.0f;
		prep.cameraRight[0] = 1.0f;
		prep.cameraForward[2] = 1.0f;
		r = m_dispatch(&m_ctx, &prep.header);
		if (r == FFX_API_RETURN_OK) {
			ffxDispatchDescFrameGeneration d = {};
			d.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
			d.commandList = m_d3d.list;
			d.presentColor = ffxApiGetResourceDX12(m_picture, FFX_API_RESOURCE_STATE_COMPUTE_READ);
			d.outputs[0] = ffxApiGetResourceDX12(m_output, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
			d.numGeneratedFrames = 1;
			d.reset = bReset;
			d.backbufferTransferFunction = m_bHdr ? FFX_API_BACKBUFFER_TRANSFER_FUNCTION_PQ : FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
			d.minMaxLuminance[0] = 0.0001f;
			d.minMaxLuminance[1] = m_bHdr ? 1000.0f : 100.0f;
			d.generationRect = { 0, 0, W, H };
			d.frameID = m_frameId;
			r = m_dispatch(&m_ctx, &d.header);
		}
		if (ms) {
			m_d3d.Mark(1);
		}
		m_d3d.Barrier(m_output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Barrier(m_depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Barrier(m_motion, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Barrier(m_picture, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.ReadBack(m_output, 4 * W, &out);
		if (!m_d3d.Finish(ms, error)) {
			return false;
		}
		if (r != FFX_API_RETURN_OK) {
			error = std::format("FSR refused the generation: {}", (unsigned)r);
			return false;
		}
		return true;
	}

	CFgD3D12 m_d3d;
	bool m_bHdr = false;
	std::string m_name;
	PfnFfxCreateContext m_create = nullptr;
	PfnFfxDestroyContext m_destroy = nullptr;
	PfnFfxConfigure m_configure = nullptr;
	PfnFfxDispatch m_dispatch = nullptr;
	ffxContext m_ctx = nullptr;
	int m_W = 0, m_H = 0;
	uint64_t m_frameId = 0;
	CComPtr<ID3D12Resource> m_picture, m_motion, m_depth, m_output;
};
#endif

#ifdef HAVE_NVOFFRUC
// NVIDIA's FRUC (NvOFFRUC, Optical Flow SDK 5.0): its own motion through the Optical Flow
// engine, a picture at the time asked between the last two it was given. On Direct3D 11
// textures shared by NT handle, in 8-bit RGBA, kept in step by a shared fence, as its
// sample does: we signal when a picture is up, it signals when the one made is written.
class CFgFruc : public IFgGenerator
{
public:
	~CFgFruc() override { Release(); }
	const char* Name() const override { return "NVIDIA FRUC (Optical Flow SDK)"; }

	bool Begin(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, std::string& error) override
	{
		if (p.bHdr) {
			error = "8-bit colour only: no HDR";
			return false;
		}
		if (!Ensure(dev, ctx, p.W, p.H, error)) {
			return false;
		}
		std::vector<uint8_t> out;
		m_time = 0;
		return Process(ctx, *p.now, m_time, m_time, out, nullptr, error);
	}

	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int, int count, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		if (count != 1) {
			error = "takes one picture a call: one made between two";
			return false;
		}
		if (!Ensure(dev, ctx, p.W, p.H, error)) {
			return false;
		}
		const double before = m_time;
		m_time += 40.0;
		return Process(ctx, *p.now, m_time, before + t * 40.0, out, &ms, error);
	}

private:
	bool Ensure(ID3D11Device* dev, ID3D11DeviceContext* ctx, int W, int H, std::string& error)
	{
		if (m_fruc && m_W == W && m_H == H) {
			return true;
		}
		Release();
		if (!m_module) {
			wchar_t full[MAX_PATH] = {};
			GetFullPathNameW(L"..\\..\\Optical_Flow_SDK_5.0.7\\NvOFFRUC\\NvOFFRUCSample\\bin\\win64\\NvOFFRUC.dll", MAX_PATH, full, nullptr);
			m_module = LoadLibraryExW(full, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
			if (!m_module) {
				error = std::format("FRUC: NvOFFRUC.dll not loaded ({})", GetLastError());
				return false;
			}
			m_create = (PtrToFuncNvOFFRUCCreate)GetProcAddress(m_module, CreateProcName);
			m_register = (PtrToFuncNvOFFRUCRegisterResource)GetProcAddress(m_module, RegisterResourceProcName);
			m_unregister = (PtrToFuncNvOFFRUCUnregisterResource)GetProcAddress(m_module, UnregisterResourceProcName);
			m_process = (PtrToFuncNvOFFRUCProcess)GetProcAddress(m_module, ProcessProcName);
			m_destroy = (PtrToFuncNvOFFRUCDestroy)GetProcAddress(m_module, DestroyProcName);
			if (!m_create || !m_register || !m_unregister || !m_process || !m_destroy) {
				m_create = nullptr;
				error = "FRUC: an entry point is missing";
				return false;
			}
		}
		if (!m_create) {
			error = "FRUC: not loaded";
			return false;
		}
		CComQIPtr<ID3D11Device5> dev5(dev);
		m_ctx4 = ctx;
		if (!dev5 || !m_ctx4 || FAILED(dev5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&m_fence)))) {
			error = "FRUC: no shared fence on this device";
			return false;
		}
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = W;
		d.Height = H;
		d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = 1;
		d.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
		for (auto& t : m_render) {
			if (FAILED(dev->CreateTexture2D(&d, nullptr, &t))) {
				error = "FRUC's textures";
				return false;
			}
		}
		if (FAILED(dev->CreateTexture2D(&d, nullptr, &m_interp))) {
			error = "FRUC's textures";
			return false;
		}
		NvOFFRUC_CREATE_PARAM cp = {};
		cp.uiWidth = W;
		cp.uiHeight = H;
		cp.pDevice = dev;
		cp.eResourceType = DirectX11Resource;
		cp.eSurfaceFormat = ARGBSurface;
		cp.eCUDAResourceType = CudaResourceTypeUndefined;
		NvOFFRUC_STATUS s = m_create(&cp, &m_fruc);
		if (s != NvOFFRUC_SUCCESS) {
			m_fruc = nullptr;
			error = std::format("FRUC was not made at {}x{}: {}", W, H, (int)s);
			return false;
		}
		NvOFFRUC_REGISTER_RESOURCE_PARAM rp = {};
		for (size_t i = 0; i < std::size(m_render); i++) {
			rp.pArrResource[i] = m_render[i];
		}
		rp.pArrResource[std::size(m_render)] = m_interp;
		rp.pD3D11FenceObj = m_fence;
		rp.uiCount = (uint32_t)std::size(m_render) + 1;
		s = m_register(m_fruc, &rp);
		if (s != NvOFFRUC_SUCCESS) {
			error = std::format("FRUC refused our textures: {}", (int)s);
			return false;
		}
		m_W = W;
		m_H = H;
		Out("  (NVIDIA FRUC, %dx%d)\n", W, H);
		return true;
	}

	bool Process(ID3D11DeviceContext* ctx, const std::vector<uint8_t>& bgra, double inTime, double outTime, std::vector<uint8_t>& out,
		double* ms, std::string& error)
	{
		// The picture as RGBA, into the next of the textures FRUC reads from.
		std::vector<uint8_t> rgba(bgra.size());
		for (size_t i = 0; i < bgra.size(); i += 4) {
			rgba[i] = bgra[i + 2];
			rgba[i + 1] = bgra[i + 1];
			rgba[i + 2] = bgra[i];
			rgba[i + 3] = 255;
		}
		ID3D11Texture2D* const render = m_render[m_next];
		m_next = (m_next + 1) % std::size(m_render);
		ctx->UpdateSubresource(render, 0, nullptr, rgba.data(), 4 * m_W, 0);
		m_ctx4->Signal(m_fence, ++m_value);

		bool repeated = false;
		NvOFFRUC_PROCESS_IN_PARAMS in = {};
		in.stFrameDataInput.pFrame = render;
		in.stFrameDataInput.nTimeStamp = inTime;
		in.uSyncWait.FenceWaitValue.uiFenceValueToWaitOn = m_value;
		NvOFFRUC_PROCESS_OUT_PARAMS o = {};
		o.stFrameDataOutput.pFrame = m_interp;
		o.stFrameDataOutput.nTimeStamp = outTime;
		o.stFrameDataOutput.bHasFrameRepetitionOccurred = &repeated;
		o.uSyncSignal.FenceSignalValue.uiFenceValueToSignalOn = ++m_value;
		LARGE_INTEGER f, t0, t1;
		QueryPerformanceFrequency(&f);
		QueryPerformanceCounter(&t0);
		const NvOFFRUC_STATUS s = m_process(m_fruc, &in, &o);
		if (s != NvOFFRUC_SUCCESS) {
			error = std::format("FRUC refused the picture: {}", (int)s);
			return false;
		}
		// Its work is CUDA's, outside the device's queue: the time until its fence is reached.
		HANDLE h = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		m_fence->SetEventOnCompletion(m_value, h);
		WaitForSingleObject(h, 5000);
		CloseHandle(h);
		QueryPerformanceCounter(&t1);
		if (ms) {
			*ms = (t1.QuadPart - t0.QuadPart) * 1000.0 / f.QuadPart;
		}
		m_ctx4->Wait(m_fence, m_value);
		CComPtr<ID3D11Device> dev;
		ctx->GetDevice(&dev);
		std::vector<uint8_t> made;
		if (!ReadTexture(dev, ctx, m_interp, 4, made)) {
			error = "FRUC's picture read back";
			return false;
		}
		out.resize(made.size());
		for (size_t i = 0; i < made.size(); i += 4) {
			out[i] = made[i + 2];
			out[i + 1] = made[i + 1];
			out[i + 2] = made[i];
			out[i + 3] = 255;
		}
		return true;
	}

	void Release()
	{
		if (m_fruc) {
			NvOFFRUC_UNREGISTER_RESOURCE_PARAM up = {};
			for (size_t i = 0; i < std::size(m_render); i++) {
				up.pArrResource[i] = m_render[i];
			}
			up.pArrResource[std::size(m_render)] = m_interp;
			up.uiCount = (uint32_t)std::size(m_render) + 1;
			m_unregister(m_fruc, &up);
			m_destroy(m_fruc);
			m_fruc = nullptr;
		}
		for (auto& t : m_render) {
			t.Release();
		}
		m_interp.Release();
		m_fence.Release();
		m_ctx4.Release();
		m_W = m_H = 0;
	}

	HMODULE m_module = nullptr;
	PtrToFuncNvOFFRUCCreate m_create = nullptr;
	PtrToFuncNvOFFRUCRegisterResource m_register = nullptr;
	PtrToFuncNvOFFRUCUnregisterResource m_unregister = nullptr;
	PtrToFuncNvOFFRUCProcess m_process = nullptr;
	PtrToFuncNvOFFRUCDestroy m_destroy = nullptr;
	NvOFFRUCHandle m_fruc = nullptr;
	CComQIPtr<ID3D11DeviceContext4> m_ctx4;
	CComPtr<ID3D11Fence> m_fence;
	CComPtr<ID3D11Texture2D> m_render[3], m_interp;
	size_t m_next = 0;
	UINT64 m_value = 0;
	double m_time = 0;
	int m_W = 0, m_H = 0;
};
#endif

#ifdef HAVE_ONNXRUNTIME
// RIFE (Practical-RIFE, MIT), a learned interpolator, to measure ours against: it finds its own
// motion in the two pictures and draws the picture between with a network. The models are the
// ones vs-mlrt converts to ONNX (AmusementClub/vs-mlrt, its external-models release, the rife
// folder: models\rife\rife_v4.25.onnx and the like, not in git). Their one input is eleven
// planes, in this order:
// - the picture before and the picture now, in RGB from 0 to 1 (the PQ codes over 1023 in HDR);
// - the instant, from 0 at the picture before to 1 at the picture now;
// - the grid the network samples with: x and y from -1 to 1 across the picture, then the step
//   between two pixels, 2 / (width - 1) and 2 / (height - 1).
// The size has to be a multiple of 32 (64 for 4.26, 128 for 4.25 lite): the pictures are carried
// to it by repeating their last row and column, and the picture made is cropped back.
// rife_convert.py makes others from them: in half floats, the input and the output as well; and at
// RIFE's scale 0.5, whose first block looks at the picture reduced by 32, which takes a multiple
// twice as large. The input and the output are given and read in the type the model says.
// Two ways to run it, which give the same pictures (every column of the bench the same to the
// last digit):
// - through the CPU, with ONNX Runtime's DirectML on the first adapter: the time is the run's as
//   the CPU sees it, the pair's upload and the picture's read back included;
// - on the GPU (bGpu): DirectML on a Direct3D 12 device of the harness's own, the input and the
//   output in its buffers. The time is the GPU's between a mark before the network and one after
//   it, over three runs one after the other, so that the GPU's wait for the CPU to record the
//   first counts a third. The note gives a run's time on the CPU as well.
class CFgRife : public IFgGenerator
{
public:
	CFgRife(const wchar_t* model, const char* name, int multiple, bool bGpu)
		: m_model(model), m_name(std::string(name) + (bGpu ? ", on the GPU" : "")), m_multiple(multiple), m_bGpu(bGpu) {}
	~CFgRife() override { ReleaseGpu(); }
	const char* Name() const override { return m_name.c_str(); }
	std::string Note() const override
	{
		return m_bGpu && m_runs ? m_note + std::format(", a run {:.2f} ms on the CPU", m_cpuMs / m_runs) : m_note;
	}

	bool Make(ID3D11Device*, ID3D11DeviceContext*, const FgPair& p, float t, int, int, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		const int W = p.W, H = p.H;
		const int Wp = (W + m_multiple - 1) / m_multiple * m_multiple, Hp = (H + m_multiple - 1) / m_multiple * m_multiple;
		if (!m_session && !Start(Wp, Hp, error)) {
			return false;
		}
		const size_t plane = (size_t)Wp * Hp;
		const int64_t inShape[4] = { 1, 11, Hp, Wp }, outShape[4] = { 1, 3, Hp, Wp };
		bool bFirst = false;
		if (Wp != m_Wp || Hp != m_Hp) {
			// the grid and its steps, the same for every pair of a size
			m_input.assign(11 * plane, 0.0f);
			float* gx = &m_input[7 * plane];
			float* gy = &m_input[8 * plane];
			for (int y = 0; y < Hp; y++) {
				for (int x = 0; x < Wp; x++) {
					gx[(size_t)y * Wp + x] = 2.0f * x / (Wp - 1) - 1.0f;
					gy[(size_t)y * Wp + x] = 2.0f * y / (Hp - 1) - 1.0f;
				}
			}
			std::fill(&m_input[9 * plane], &m_input[10 * plane], 2.0f / (Wp - 1));
			std::fill(&m_input[10 * plane], &m_input[11 * plane], 2.0f / (Hp - 1));
			m_Wp = Wp;
			m_Hp = Hp;
			m_lastBefore = m_lastNow = nullptr;
			m_note = std::format("{}x{} given to the network as {}x{}", W, H, Wp, Hp);
			bFirst = true;
			if (m_bGpu && !SizeGpu(inShape, outShape, error)) {
				return false;
			}
		}
		if (p.before != m_lastBefore) {
			Fill(*p.before, W, H, p.bHdr, 0);
			m_lastBefore = p.before;
		}
		if (p.now != m_lastNow) {
			Fill(*p.now, W, H, p.bHdr, 3);
			m_lastNow = p.now;
		}
		std::fill(&m_input[6 * plane], &m_input[7 * plane], t);

		const float* data = nullptr;
		std::vector<Ort::Value> outputs;
		try {
			if (m_bGpu) {
				if (!RunGpu(bFirst, ms, error)) {
					return false;
				}
				data = m_result.data();
			} else {
				const char* inputNames[] = { "input" };
				const char* outputNames[] = { "output" };
				auto memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeCPU);
				Ort::Value tensor = m_bInHalf
					? Ort::Value::CreateTensor(memory, Half(), m_inputHalf.size() * 2, inShape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16)
					: Ort::Value::CreateTensor<float>(memory, m_input.data(), m_input.size(), inShape, 4);
				if (bFirst) {
					// the first run at a size builds the kernels: not the one timed
					m_session->Run(Ort::RunOptions{ nullptr }, inputNames, &tensor, 1, outputNames, 1);
				}
				LARGE_INTEGER qpf = {}, c0 = {}, c1 = {};
				QueryPerformanceFrequency(&qpf);
				QueryPerformanceCounter(&c0);
				outputs = m_session->Run(Ort::RunOptions{ nullptr }, inputNames, &tensor, 1, outputNames, 1);
				QueryPerformanceCounter(&c1);
				ms = double(c1.QuadPart - c0.QuadPart) * 1000.0 / qpf.QuadPart;
				const auto dims = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
				if (dims.size() != 4 || dims[1] != 3 || dims[2] != Hp || dims[3] != Wp) {
					error = "RIFE: an output of another shape than 1x3x" + std::to_string(Hp) + "x" + std::to_string(Wp);
					return false;
				}
				data = Output(outputs[0].GetTensorRawData(), 3 * plane);
			}
		}
		catch (const Ort::Exception& e) {
			error = std::string("RIFE: ") + e.what();
			return false;
		}
		out.resize(4 * (size_t)W * H);
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				const size_t i = (size_t)y * Wp + x, o = (size_t)y * W + x;
				const float r = std::clamp(data[i], 0.0f, 1.0f), g = std::clamp(data[plane + i], 0.0f, 1.0f), b = std::clamp(data[2 * plane + i], 0.0f, 1.0f);
				if (p.bHdr) {
					const uint32_t v = (3u << 30) | (uint32_t)std::lround(r * 1023.0f) | ((uint32_t)std::lround(g * 1023.0f) << 10) | ((uint32_t)std::lround(b * 1023.0f) << 20);
					memcpy(&out[4 * o], &v, 4);
				} else {
					out[4 * o + 0] = (uint8_t)std::lround(b * 255.0f);
					out[4 * o + 1] = (uint8_t)std::lround(g * 255.0f);
					out[4 * o + 2] = (uint8_t)std::lround(r * 255.0f);
					out[4 * o + 3] = 255;
				}
			}
		}
		return true;
	}

private:
	bool Start(int Wp, int Hp, std::string& error)
	{
		try {
			static Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "mpcvr-fg");
			Ort::SessionOptions options;
			// DirectML wants the memory pattern planner off and one stream (as EfRLFN's session)
			options.DisableMemPattern();
			options.SetExecutionMode(ORT_SEQUENTIAL);
			// The size, where the model names it (rife_convert.py): DirectML then builds the graph
			// as one as the session is made. vs-mlrt's own leave it free and unnamed.
			options.AddFreeDimensionOverrideByName("height", Hp);
			options.AddFreeDimensionOverrideByName("width", Wp);
			if (m_bGpu) {
				if (!m_d3d.Init(error)) {
					return false;
				}
				// DirectML's own device on the harness's Direct3D 12 one, the DLL ONNX Runtime loads
				typedef HRESULT(WINAPI* CreateFn)(ID3D12Device*, DML_CREATE_DEVICE_FLAGS, REFIID, void**);
				const HMODULE dml = LoadLibraryW(L"DirectML.dll");
				const CreateFn create = dml ? reinterpret_cast<CreateFn>(GetProcAddress(dml, "DMLCreateDevice")) : nullptr;
				if (!create || FAILED(create(m_d3d.dev, DML_CREATE_DEVICE_FLAG_NONE, IID_PPV_ARGS(&m_dml)))) {
					error = "RIFE: DirectML's device on Direct3D 12";
					return false;
				}
				Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION, reinterpret_cast<const void**>(&m_dmlApi)));
				Ort::ThrowOnError(m_dmlApi->SessionOptionsAppendExecutionProvider_DML1(options, m_dml, m_d3d.queue));
			} else {
				Ort::ThrowOnError(OrtSessionOptionsAppendExecutionProvider_DML(options, 0));
			}
			m_session = std::make_unique<Ort::Session>(env, m_model.c_str(), options);
			m_bInHalf = m_session->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
			m_bOutHalf = m_session->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetElementType() == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16;
		}
		catch (const Ort::Exception& e) {
			error = "RIFE: " + std::string(e.what());
			return false;
		}
		return true;
	}

	// the input in half floats, for a model that takes them
	uint16_t* Half()
	{
		m_inputHalf.resize(m_input.size());
		DirectX::PackedVector::XMConvertFloatToHalfStream(m_inputHalf.data(), sizeof(uint16_t), m_input.data(), sizeof(float), m_input.size());
		return m_inputHalf.data();
	}

	// the output as floats, whatever the model gives
	const float* Output(const void* p, size_t count)
	{
		if (!m_bOutHalf) {
			return static_cast<const float*>(p);
		}
		m_result.resize(count);
		DirectX::PackedVector::XMConvertHalfToFloatStream(m_result.data(), sizeof(float), static_cast<const uint16_t*>(p), sizeof(uint16_t), count);
		return m_result.data();
	}

	void ReleaseGpu()
	{
		m_binding.reset();
		m_inValue.reset();
		m_outValue.reset();
		if (m_dmlApi) {
			if (m_inAlloc) {
				m_dmlApi->FreeGPUAllocation(m_inAlloc);
			}
			if (m_outAlloc) {
				m_dmlApi->FreeGPUAllocation(m_outAlloc);
			}
		}
		m_inAlloc = m_outAlloc = nullptr;
		m_inBuf.Release();
		m_outBuf.Release();
		m_upload.Release();
		m_readback.Release();
	}

	// the input and the output in Direct3D 12 buffers DirectML works in, bound to the session
	bool SizeGpu(const int64_t* inShape, const int64_t* outShape, std::string& error)
	{
		ReleaseGpu();
		const UINT64 inBytes = (m_bInHalf ? 2ull : 4ull) * inShape[1] * inShape[2] * inShape[3];
		const UINT64 outBytes = (m_bOutHalf ? 2ull : 4ull) * outShape[1] * outShape[2] * outShape[3];
		m_inBuf = m_d3d.Buffer(inBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
		m_outBuf = m_d3d.Buffer(outBytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
		m_upload = m_d3d.Buffer(inBytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
		m_readback = m_d3d.Buffer(outBytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST);
		if (!m_inBuf || !m_outBuf || !m_upload || !m_readback) {
			error = "RIFE: the Direct3D 12 buffers";
			return false;
		}
		try {
			Ort::ThrowOnError(m_dmlApi->CreateGPUAllocationFromD3DResource(m_inBuf, &m_inAlloc));
			Ort::ThrowOnError(m_dmlApi->CreateGPUAllocationFromD3DResource(m_outBuf, &m_outAlloc));
			Ort::MemoryInfo memory("DML", OrtDeviceAllocator, 0, OrtMemTypeDefault);
			m_inValue = std::make_unique<Ort::Value>(Ort::Value::CreateTensor(memory, m_inAlloc, (size_t)inBytes, inShape, 4,
				m_bInHalf ? ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT));
			m_outValue = std::make_unique<Ort::Value>(Ort::Value::CreateTensor(memory, m_outAlloc, (size_t)outBytes, outShape, 4,
				m_bOutHalf ? ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16 : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT));
			m_binding = std::make_unique<Ort::IoBinding>(*m_session);
			m_binding->BindInput("input", *m_inValue);
			m_binding->BindOutput("output", *m_outValue);
		}
		catch (const Ort::Exception& e) {
			error = "RIFE: " + std::string(e.what());
			return false;
		}
		m_inBytes = inBytes;
		m_outBytes = outBytes;
		return true;
	}

	bool RunGpu(bool bFirst, double& ms, std::string& error)
	{
		if (bFirst) {
			// the first run at a size builds the kernels: not one timed
			m_session->Run(Ort::RunOptions{ nullptr }, *m_binding);
			m_binding->SynchronizeOutputs();
		}
		uint8_t* up = nullptr;
		if (FAILED(m_upload->Map(0, nullptr, reinterpret_cast<void**>(&up)))) {
			error = "RIFE: the upload buffer";
			return false;
		}
		memcpy(up, m_bInHalf ? static_cast<const void*>(Half()) : static_cast<const void*>(m_input.data()), (size_t)m_inBytes);
		m_upload->Unmap(0, nullptr);
		m_d3d.Start();
		m_d3d.Barrier(m_inBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
		m_d3d.list->CopyBufferRegion(m_inBuf, 0, m_upload, 0, m_inBytes);
		m_d3d.Barrier(m_inBuf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
		m_d3d.Mark(0);
		if (!m_d3d.Finish(nullptr, error)) {
			return false;
		}
		LARGE_INTEGER qpf = {}, c0 = {}, c1 = {};
		QueryPerformanceFrequency(&qpf);
		constexpr int kRuns = 3;
		for (int r = 0; r < kRuns; r++) {
			QueryPerformanceCounter(&c0);
			m_session->Run(Ort::RunOptions{ nullptr }, *m_binding);
			QueryPerformanceCounter(&c1);
			m_cpuMs += double(c1.QuadPart - c0.QuadPart) * 1000.0 / qpf.QuadPart;
			m_runs++;
		}
		m_d3d.Start();
		m_d3d.Mark(1);
		m_d3d.Barrier(m_outBuf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
		m_d3d.list->CopyBufferRegion(m_readback, 0, m_outBuf, 0, m_outBytes);
		m_d3d.Barrier(m_outBuf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
		double gpu = 0;
		if (!m_d3d.Finish(&gpu, error)) {
			return false;
		}
		m_binding->SynchronizeOutputs();
		ms = gpu / kRuns;
		const uint8_t* p = nullptr;
		if (FAILED(m_readback->Map(0, nullptr, (void**)&p))) {
			error = "RIFE: the read back buffer";
			return false;
		}
		if (m_bOutHalf) {
			Output(p, (size_t)m_outBytes / 2);
		} else {
			m_result.assign(reinterpret_cast<const float*>(p), reinterpret_cast<const float*>(p) + m_outBytes / 4);
		}
		m_readback->Unmap(0, nullptr);
		return true;
	}

	// a picture's three planes into the input from plane c0, carried to the network's size by its
	// last row and column
	void Fill(const std::vector<uint8_t>& pic, int W, int H, bool bHdr, int c0)
	{
		const size_t plane = (size_t)m_Wp * m_Hp;
		float* r = &m_input[c0 * plane];
		float* g = &m_input[(c0 + 1) * plane];
		float* b = &m_input[(c0 + 2) * plane];
		for (int y = 0; y < m_Hp; y++) {
			const int sy = std::min(y, H - 1);
			for (int x = 0; x < m_Wp; x++) {
				const size_t s = 4 * ((size_t)sy * W + std::min(x, W - 1)), i = (size_t)y * m_Wp + x;
				if (bHdr) {
					uint32_t v;
					memcpy(&v, &pic[s], 4);
					r[i] = (v & 1023) / 1023.0f;
					g[i] = ((v >> 10) & 1023) / 1023.0f;
					b[i] = ((v >> 20) & 1023) / 1023.0f;
				} else {
					r[i] = pic[s + 2] / 255.0f;
					g[i] = pic[s + 1] / 255.0f;
					b[i] = pic[s] / 255.0f;
				}
			}
		}
	}

	std::wstring m_model;
	std::string m_name, m_note;
	int m_multiple = 32;
	bool m_bGpu = false;
	std::unique_ptr<Ort::Session> m_session;
	bool m_bInHalf = false;    // the model's input in half floats
	bool m_bOutHalf = false;   // and its output
	std::vector<float> m_input;
	std::vector<uint16_t> m_inputHalf;
	int m_Wp = 0, m_Hp = 0;
	const std::vector<uint8_t>* m_lastBefore = nullptr;
	const std::vector<uint8_t>* m_lastNow = nullptr;
	// bGpu
	CFgD3D12 m_d3d;
	CComPtr<IDMLDevice> m_dml;
	const OrtDmlApi* m_dmlApi = nullptr;
	CComPtr<ID3D12Resource> m_inBuf, m_outBuf, m_upload, m_readback;
	void* m_inAlloc = nullptr;
	void* m_outAlloc = nullptr;
	std::unique_ptr<Ort::Value> m_inValue, m_outValue;
	std::unique_ptr<Ort::IoBinding> m_binding;
	UINT64 m_inBytes = 0, m_outBytes = 0;
	std::vector<float> m_result;
	double m_cpuMs = 0;
	int m_runs = 0;
};
#endif

// riferender: RIFE as the filter runs it (CRifeGenerator, compiled from the filter's sources): its
// Direct3D 12 device on the harness's GPU, its passes, its session and its fences, the pair given
// as the renderer gives it, the filter's model (CRifeGenerator::ModelFile) from models\rife, and
// the runtime beside the harness. The model is rife426h's network with its end cut off, the last
// warp and the blend the filter's in 32-bit floats: up to 2560x1440 its pictures have to be
// rife426h's or a little better, and above it the network works at half the size, which nothing
// else on the bench does. Its time is the filter's, from the pair's packing to the picture made,
// on its own queue, one run at a time.
class CFgRifeRender : public IFgGenerator
{
public:
	~CFgRifeRender() override { m_rife.Release(); }
	const char* Name() const override { return "RIFE, the filter's"; }
	std::string Note() const override { return m_note; }

	bool Make(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FgPair& p, float t, int, int, std::vector<uint8_t>& out, double& ms, std::string& error) override
	{
		CComPtr<ID3D11Resource> pBefore, pNow;
		p.beforeView->GetResource(&pBefore);
		p.nowView->GetResource(&pNow);
		CComQIPtr<ID3D11Texture2D> pBeforeTex(pBefore), pNowTex(pNow);
		if (!pBeforeTex || !pNowTex) {
			error = "RIFE, the filter's: the pair is not two textures";
			return false;
		}
		if (m_W != p.W || m_H != p.H || m_bHdr != p.bHdr) {
			m_rife.Release();
			wchar_t exe[MAX_PATH] = {};
			GetModuleFileNameW(nullptr, exe, MAX_PATH);
			std::wstring dir = exe;
			dir.resize(dir.find_last_of(L'\\'));
			D3D11_TEXTURE2D_DESC d = {};
			pNowTex->GetDesc(&d);
			if (!m_rife.Start(dev, (UINT)p.W, (UINT)p.H, d.Format, dir, dir + L"\\models\\rife")) {
				error = "RIFE, the filter's: not started";
				return false;
			}
			for (int i = 0; i < 1800 && m_rife.GetState() == CRifeGenerator::Loading; i++) {
				Sleep(100);
			}
			if (m_rife.GetState() != CRifeGenerator::Ready) {
				error = "RIFE, the filter's: " + std::string(CW2A(m_rife.Status().c_str()));
				return false;
			}
			m_W = p.W;
			m_H = p.H;
			m_bHdr = p.bHdr;
			m_note = std::format("{}, {:.2f} ms as it was warmed up, ready in {:.1f} s", (const char*)CW2A(m_rife.ModelName().c_str()),
				m_rife.WarmMs(), m_rife.ReadySeconds());
			if (!m_rife.TensorRTWhy().empty()) {
				m_note += " (TensorRT: " + std::string(CW2A(m_rife.TensorRTWhy().c_str())) + ")";
			}
			m_pairId = 0;
		}
		// Each picture numbered once: the bench's pairs need not follow each other.
		if (p.pairId != m_pairId) {
			if (!m_rife.SetPair(ctx, pBeforeTex, 2 * p.pairId + 1, pNowTex, 2 * p.pairId + 2)) {
				error = "RIFE, the filter's: the pair not given";
				return false;
			}
			m_pairId = p.pairId;
		}
		const uint64_t job = m_rife.Submit(t, 0);
		ctx->Flush();
		if (!job) {
			error = "RIFE, the filter's: the picture not asked for";
			return false;
		}
		const ULONGLONG start = GetTickCount64();
		while (!m_rife.Done(job)) {
			if (GetTickCount64() - start > 10000) {
				error = "RIFE, the filter's: a picture not made in 10 s";
				return false;
			}
			Sleep(1);
		}
		Tex2D_t* const made = m_rife.Output(ctx, job, 0);
		std::vector<uint8_t> rgba;
		if (!made || !ReadTexture(dev, ctx, made->pTexture, 4, rgba)) {
			error = "RIFE, the filter's: made nothing (" + std::string(CW2A(m_rife.Status().c_str())) + ")";
			return false;
		}
		m_rife.ReadTimes();
		ms = m_rife.LastMs();
		if (p.bHdr) {
			out.swap(rgba);   // R10G10B10A2 already
			return true;
		}
		out.resize(rgba.size());
		for (size_t i = 0; i < rgba.size(); i += 4) {
			out[i] = rgba[i + 2];
			out[i + 1] = rgba[i + 1];
			out[i + 2] = rgba[i];
			out[i + 3] = 255;
		}
		return true;
	}

private:
	CRifeGenerator m_rife;
	int m_W = 0, m_H = 0;
	bool m_bHdr = false;
	uint64_t m_pairId = 0;
	std::string m_note;
};

struct FgSegment {
	std::vector<std::vector<uint8_t>> pics;    // BGRA: the truth
	std::vector<std::vector<uint8_t>> given;   // with a film grain: the pictures given, grained; else empty, pics given
	std::vector<bool> cutAfter;
	const std::vector<std::vector<uint8_t>>& Given() const { return given.empty() ? pics : given; }
};

// The film as one file of raw pictures, three bytes a pixel, at the size asked for: the stretches named by
// --fgstretches, first:count each, or all of it. (ffmpeg writes one in seconds, where PNG files take minutes.)
void MarkFgCuts(FgSegment& seg);
bool LoadFgRaw(int W, int H, std::vector<FgSegment>& out, std::string& error)
{
	FILE* f = _wfopen(g_fgFilm.c_str(), L"rb");
	if (!f) {
		error = "the film cannot be read";
		return false;
	}
	const size_t bytes = 3 * (size_t)W * H;
	_fseeki64(f, 0, SEEK_END);
	const int all = (int)(_ftelli64(f) / bytes);
	std::vector<std::pair<int, int>> wanted;
	for (const wchar_t* s = g_fgStretches.c_str(); *s;) {
		wchar_t* end = nullptr;
		const int first = (int)wcstol(s, &end, 10), count = *end == L':' ? (int)wcstol(end + 1, &end, 10) : 1;
		wanted.push_back({ first, count });
		s = *end == L',' ? end + 1 : L"";
	}
	if (wanted.empty()) {
		wanted.push_back({ 0, all });
	}
	std::vector<uint8_t> rgb(bytes);
	for (const auto& [first, count] : wanted) {
		FgSegment seg;
		for (int k = first; k < std::min(first + count, all); k++) {
			_fseeki64(f, (long long)bytes * k, SEEK_SET);
			if (fread(rgb.data(), 1, bytes, f) != bytes) {
				break;
			}
			std::vector<uint8_t> bgra(4 * (size_t)W * H);
			for (size_t i = 0; i < (size_t)W * H; i++) {
				bgra[4 * i] = rgb[3 * i + 2];
				bgra[4 * i + 1] = rgb[3 * i + 1];
				bgra[4 * i + 2] = rgb[3 * i];
				bgra[4 * i + 3] = 255;
			}
			seg.pics.push_back(std::move(bgra));
		}
		if (seg.pics.size() > 1) {
			MarkFgCuts(seg);
			out.push_back(std::move(seg));
		}
	}
	fclose(f);
	if (out.empty()) {
		error = "no stretch of the film could be read";
	}
	return !out.empty();
}

void MarkFgCuts(FgSegment& seg)
{
	seg.cutAfter.assign(seg.pics.size(), false);
	for (size_t k = 0; k + 1 < seg.pics.size(); k++) {
		double d = 0;
		for (size_t p = 0; p < seg.pics[k].size(); p += 16) {
			d += std::abs((int)seg.pics[k][p + 1] - (int)seg.pics[k + 1][p + 1]);
		}
		seg.cutAfter[k] = d / (seg.pics[k].size() / 16) > 20.0;
	}
}

// The film's stretches; with a grain, each picture given a film grain of its own as --tfgmotion's
// film does (the same seeds), the clean one kept as the truth.
bool LoadFgSegments(IWICImagingFactory* factory, int W, int H, std::vector<FgSegment>& out, std::string& error, const FgGrain& grain = {})
{
	if (g_fgFilm.ends_with(L".rgb")) {
		return LoadFgRaw(W, H, out, error);
	}
	for (int i = 1; i <= 16; i++) {
		const std::wstring dir = std::format(L"{}\\seg{}", g_fgFilm, i);
		if (GetFileAttributesW((dir + L"\\f001.png").c_str()) == INVALID_FILE_ATTRIBUTES) {
			continue;
		}
		FgSegment seg;
		for (int k = 1;; k++) {
			const std::wstring path = std::format(L"{}\\f{:03}.png", dir, k);
			if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
				break;
			}
			std::vector<float> rgba;
			if (!LoadPicture(factory, path.c_str(), W, H, rgba, error)) {
				return false;
			}
			seg.pics.push_back(ToBgra(rgba));
			if (grain.sigma > 0) {
				AddFilmGrain(rgba, W, H, grain.sigma, grain.size, 0x46470000u + 7919u * (uint32_t)out.size() + 97u * (uint32_t)k);
				seg.given.push_back(ToBgra(rgba));
			}
		}
		MarkFgCuts(seg);
		out.push_back(std::move(seg));
	}
	if (out.empty()) {
		error = "no film: the folder's seg1.. holds none";
		return false;
	}
	return true;
}

// A BGRA picture as a 24-bit BMP, for a look (--fgsave).
void SaveFgBmp(const std::wstring& path, const std::vector<uint8_t>& bgra, int W, int H)
{
	FILE* f = _wfopen(path.c_str(), L"wb");
	if (!f) {
		return;
	}
	const int stride = (W * 3 + 3) & ~3;
	const uint32_t size = 54 + stride * H;
	uint8_t head[54] = { 'B', 'M' };
	*(uint32_t*)(head + 2) = size;
	*(uint32_t*)(head + 10) = 54;
	*(uint32_t*)(head + 14) = 40;
	*(int32_t*)(head + 18) = W;
	*(int32_t*)(head + 22) = -H;
	*(uint16_t*)(head + 26) = 1;
	*(uint16_t*)(head + 28) = 24;
	fwrite(head, 1, 54, f);
	std::vector<uint8_t> row(stride, 0);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			memcpy(&row[3 * x], &bgra[4 * ((size_t)y * W + x)], 3);
		}
		fwrite(row.data(), 1, stride, f);
	}
	fclose(f);
}

FgSource FgSourceByName(const std::wstring& name)
{
	static const std::pair<const wchar_t*, FgSource> names[] = {
		{ L"raw", SrcRaw }, { L"sr", SrcSR }, { L"nr", SrcNR }, { L"echo", SrcEcho }, { L"combined", SrcCombined },
		{ L"rawrf", SrcRawRF }, { L"srrf", SrcSRRF }, { L"echorf", SrcEchoRF }, { L"zero", SrcZero },
		// the filter's two entries of EchoFG's list with Edge Aegis (at half resolution above 2560 wide,
		// as the filter has it by default: FgSourceAt)
		{ L"echoea", SrcEchoPairEA }, { L"merged", SrcFilterMerged },
	};
	for (const auto& [n, s] : names) {
		if (name == n) {
			return s;
		}
	}
	return SrcSR;
}

// A source as the filter runs it at this width: Edge Aegis at half resolution above 2560 wide.
FgSource FgSourceAt(FgSource s, int W)
{
	if (W > 2560) {
		return s == SrcEchoPairEA ? SrcEchoPairEAHalf : s == SrcFilterMerged ? SrcFilterMergedHalf : s;
	}
	return s;
}

// A source's motion the other way round (before -> now: before(x) ~ now(x + w)), the one it was
// measured or checked with; null for a source that has none.
ID3D11ShaderResourceView* FgBackward(ID3D11Device* dev, CFgSources& src, FgSource s)
{
	switch (s) {
	case SrcRaw: case SrcRawRF: return src.bFlow ? src.View(dev, src.rawBack.GetMotionVectors()) : nullptr;
	case SrcSR: case SrcSRRF: return src.bFlow ? src.View(dev, src.srBack.GetMotionVectors()) : nullptr;
	case SrcEcho: case SrcEchoRF: return src.echoBack.MotionView();
	case SrcEchoPair: case SrcEchoPairEA: case SrcEchoPairEAHalf: return src.pairBack.MotionView();
	case SrcFilterMerged: case SrcFilterMergedHalf: return src.bFlow ? src.filterStage.VectorsView(2) : nullptr;
	default: return nullptr;
	}
}

// Where a point of one picture is not brought back to itself by the two fields, each way round:
// by 2 px or more, a point of either picture (occlusions, and where the motion is unsure),
// widened by r pixels. fwd: now -> before, back: before -> now, two floats a pixel. which: 1 the
// points of the picture now (uncovered), 2 of the picture before (covered), 3 either.
void FgOcclusionMask(const std::vector<float>& fwd, const std::vector<float>& back, int W, int H, int r, std::vector<uint8_t>& mask,
	int which = 3)
{
	std::vector<uint8_t> hit((size_t)W * H, 0);
	auto check = [&](const std::vector<float>& one, const std::vector<float>& other, int x, int y) {
		const size_t i = 2 * ((size_t)y * W + x);
		const float vx = one[i], vy = one[i + 1];
		const int tx = (int)std::lround(x + vx), ty = (int)std::lround(y + vy);
		if (tx < 0 || ty < 0 || tx >= W || ty >= H) {
			return false;
		}
		const size_t j = 2 * ((size_t)ty * W + tx);
		const float dx = vx + other[j], dy = vy + other[j + 1];
		return dx * dx + dy * dy >= 4.0f;
	};
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			hit[(size_t)y * W + x] = ((which & 1) && check(fwd, back, x, y)) || ((which & 2) && check(back, fwd, x, y));
		}
	}
	// widened along the rows, then along the columns
	std::vector<uint8_t> wide((size_t)W * H, 0);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			if (hit[(size_t)y * W + x]) {
				for (int k = std::max(0, x - r); k <= std::min(W - 1, x + r); k++) {
					wide[(size_t)y * W + k] = 1;
				}
			}
		}
	}
	mask.assign((size_t)W * H, 0);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			if (wide[(size_t)y * W + x]) {
				for (int k = std::max(0, y - r); k <= std::min(H - 1, y + r); k++) {
					mask[(size_t)k * W + x] = 1;
				}
			}
		}
	}
}

// The squared differences of the colour channels where the mask is set, added to sum and n.
void FgMaskedError(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, const std::vector<uint8_t>& mask, bool bHdr,
	double& sum, double& n)
{
	for (size_t i = 0; i < mask.size(); i++) {
		if (!mask[i]) {
			continue;
		}
		if (bHdr) {
			const uint32_t pa = ((const uint32_t*)a.data())[i], pb = ((const uint32_t*)b.data())[i];
			for (int c = 0; c < 3; c++) {
				const double d = (double)((pa >> (10 * c)) & 1023) - (double)((pb >> (10 * c)) & 1023);
				sum += d * d;
			}
		} else {
			for (int c = 0; c < 3; c++) {
				const double d = (double)a[4 * i + c] - (double)b[4 * i + c];
				sum += d * d;
			}
		}
		n += 3;
	}
}

// Two floats a pixel from an RG16F texture.
bool ReadField(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* view, int W, int H, std::vector<float>& out)
{
	if (!view) {
		return false;
	}
	CComPtr<ID3D11Resource> res;
	view->GetResource(&res);
	CComQIPtr<ID3D11Texture2D> tex(res);
	D3D11_TEXTURE2D_DESC desc = {};
	if (!tex) {
		return false;
	}
	tex->GetDesc(&desc);
	std::vector<uint8_t> bytes;
	if (desc.Format != DXGI_FORMAT_R16G16_FLOAT || (int)desc.Width != W || (int)desc.Height != H || !ReadTexture(dev, ctx, tex, 4, bytes)) {
		return false;
	}
	out.resize(2 * (size_t)W * H);
	DirectX::PackedVector::XMConvertHalfToFloatStream(out.data(), sizeof(float), (const DirectX::PackedVector::HALF*)bytes.data(),
		sizeof(DirectX::PackedVector::HALF), out.size());
	return true;
}

} // namespace

// PSNR of two R10G10B10A2 pictures over their 10-bit codes (PQ), as FgPsnr does with 8-bit.
double FgPsnr10(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int W, int H, int region, int band)
{
	const uint32_t* pa = (const uint32_t*)a.data();
	const uint32_t* pb = (const uint32_t*)b.data();
	double sum = 0;
	size_t n = 0;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const bool inBand = x < band || x >= W - band || y < band || y >= H - band;
			if ((region == 1 && inBand) || (region == 2 && !inBand)) {
				continue;
			}
			const size_t i = (size_t)y * W + x;
			for (int c = 0; c < 3; c++) {
				const double d = (double)((pa[i] >> (10 * c)) & 1023) - (double)((pb[i] >> (10 * c)) & 1023);
				sum += d * d;
				n++;
			}
		}
	}
	const double mse = n ? sum / n : 0;
	return mse > 0 ? 10.0 * std::log10(1023.0 * 1023.0 / mse) : 99.0;
}

// A BGRA picture at another size, by WIC's Fant scaler: the one LoadPicture enlarges the
// film's pictures with, so that a picture made small and enlarged differs from the truth
// only by where it was made.
bool ScaleBgra(IWICImagingFactory* factory, const std::vector<uint8_t>& in, int w, int h, int W, int H, std::vector<uint8_t>& out)
{
	// Opaque first: a generator may leave its alpha at nothing (FSR does), and the scaler
	// weighs the colour by it.
	std::vector<uint8_t> opaque = in;
	for (size_t i = 3; i < opaque.size(); i += 4) {
		opaque[i] = 255;
	}
	CComPtr<IWICBitmap> bitmap;
	CComPtr<IWICBitmapScaler> scaler;
	HRESULT hr = factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA, 4 * w, (UINT)opaque.size(), opaque.data(), &bitmap);
	if (SUCCEEDED(hr)) {
		hr = factory->CreateBitmapScaler(&scaler);
	}
	if (SUCCEEDED(hr)) {
		hr = scaler->Initialize(bitmap, W, H, WICBitmapInterpolationModeFant);
	}
	out.resize(4 * (size_t)W * H);
	if (SUCCEEDED(hr)) {
		hr = scaler->CopyPixels(nullptr, 4 * W, (UINT)out.size(), out.data());
	}
	return SUCCEEDED(hr);
}

// What --tfggen takes beyond the generators' list and the film's size.
struct FgGenOptions {
	std::vector<COccSynth11::Rule> occ;   // OccFG's rows, one a rule
	int grain = 0;                        // 1 film grain, 2 heavy film grain
	bool bFilterCells = false;            // EchoFG and OccFG in the cells the filter gives them
	UINT cells = 0;                       // EchoFG in cells of this many pixels; 0: of 2, or as bFilterCells says
	bool bCellVectors = false;            // the raw vectors drawn at EchoFG's cells' size
	float echoGrain = 0.0f;               // EchoFG's grain matching: 1 as the renderer has it, 0 none
	int saveFrom = 1;                     // --fgsavefrom M: --fgsave's pairs from the M-th on
	bool bPairLog = false;                // --fgpairlog: each pair's uncovered PSNR, a line a pair
	std::wstring features;                // --fgfeatures <file>: what EchoFG's judge learns from
	bool bSaveFields = false;             // --fgsavefields: with --fgsave, the pair, the picture after and the fields
};

static int RunFgGen(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& gens, int size, int step, const std::wstring& sourceName,
	unsigned vfgMode, int save, int genAt, bool bHdr, int motionAt, const FgGenOptions& opt)
{
	const int W = size == 2160 ? 3840 : 1920, H = size == 2160 ? 2160 : 1080;
	// --fgat 1080 with --fgsize 2160: the generators, and the motion they are given, at the
	// film's own 1920x1080, their pictures enlarged to the 4K of the truth. Not with --fghdr.
	const bool bAt = genAt == 1080 && size == 2160 && !bHdr;
	// --fgmotionat 1080 with --fgsize 2160: the generators at 4K, their motion measured at
	// 1920x1080 and its vectors scaled up -- one motion before the enlargement, a generator
	// after it, as a chain with DLSS (which cannot be given made pictures) would have it.
	const bool bMotionAt = motionAt == 1080 && size == 2160 && !bAt;
	const int gW = bAt ? 1920 : W, gH = bAt ? 1080 : H;
	const int mW = (bAt || bMotionAt) ? 1920 : W, mH = (bAt || bMotionAt) ? 1080 : H;   // where the motion is measured
	const FgSource source = FgSourceAt(FgSourceByName(sourceName), mW);
	const FgGrain grain = opt.grain == 1 ? FgGrain{ "film grain", 0.012f, 0.8f } : opt.grain == 2 ? FgGrain{ "heavy film grain", 0.018f, 1.1f } : FgGrain{};
	Head(std::format("Frame generators against the film's truth, {}x{}{}{}{}{}, one picture in {}, vectors from {}", W, H,
		bAt ? " (made at 1920x1080, enlarged)" : "", bMotionAt ? " (the motion measured at 1920x1080, scaled up)" : "",
		bHdr ? ", PQ HDR10 (the SDR white at 203 nits), PSNR of the 10-bit codes" : "",
		grain.name ? std::format(", a {} on every picture given (the truth clean)", grain.name) : std::string(),
		step, kFgSourceNames[source]).c_str());
	g_report = _wfopen(std::format(L"temporal_results_fggen_{}_{}{}{}{}{}{}.txt", size, step, bAt ? L"_at1080" : L"", bMotionAt ? L"_motion1080" : L"",
		bHdr ? L"_hdr" : L"", (opt.grain ? std::format(L"_grain{}", opt.grain) : std::wstring()) + (opt.echoGrain > 0 ? L"_echograin" : L""),
		sourceName != L"sr" ? L"_" + sourceName : std::wstring()).c_str(), L"w");
	const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	CComPtr<IWICImagingFactory> factory;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
	std::string error;
	CStabilizerPasses sp;
	CFgPasses fp;
	std::vector<FgSegment> segments, inputs;
	CFgSources src;
	bool ok = factory && sp.Init(dev, error) && fp.Init(dev, error) && LoadFgSegments(factory, W, H, segments, error, grain)
		&& (mW == W || LoadFgSegments(factory, mW, mH, inputs, error, grain)) && src.Create(dev, ctx, sp, mW, mH, bHdr ? 2 : 0, error);
	if (ok && bHdr) {
		// The film as an HDR10 picture, R10G10B10A2 a pixel in the same four bytes.
		for (std::vector<FgSegment>* list : { &segments, &inputs }) {
			for (FgSegment& seg : *list) {
				for (std::vector<std::vector<uint8_t>>* pics : { &seg.pics, &seg.given }) {
					for (std::vector<uint8_t>& pic : *pics) {
						const std::vector<uint32_t> pq = ToPq(pic);
						memcpy(pic.data(), pq.data(), pic.size());
					}
				}
			}
		}
	}
	Check(ok, ("the film, the sources and the passes" + (ok ? std::string() : ": " + error)).c_str());

	if (!opt.features.empty()) {
		g_fgFeatures.file = _wfopen(opt.features.c_str(), L"wb");
	}
	std::vector<std::unique_ptr<IFgGenerator>> generators;
	auto wants = [&](const wchar_t* g) { return gens.empty() || (L"," + gens + L",").find(std::wstring(L",") + g + L",") != std::wstring::npos; };
	generators.push_back(std::make_unique<CFgBlend>());
	if (wants(L"echo")) {
		generators.push_back(std::make_unique<CFgEcho>(opt.bFilterCells, opt.cells, false, opt.echoGrain));
	}
	if (wants(L"occ2")) {
		generators.push_back(std::make_unique<CFgEcho>(opt.bFilterCells, opt.cells, false, opt.echoGrain, true));
	}
	if (wants(L"occ3")) {
		generators.push_back(std::make_unique<CFgOcc3>(opt.echoGrain));
	}
	if (!gens.empty() && wants(L"occ3rife")) {
		generators.push_back(std::make_unique<CFgOcc3>(opt.echoGrain, true));
	}
	if (!gens.empty() && wants(L"occrife")) {
		generators.push_back(std::make_unique<CFgEcho>(opt.bFilterCells, opt.cells, false, opt.echoGrain, true, true));
	}
	if (!gens.empty() && wants(L"echofresh")) {   // (only when asked for: the filter no longer makes them so)
		generators.push_back(std::make_unique<CFgEcho>(opt.bFilterCells, opt.cells, true, opt.echoGrain));
	}
	if (!gens.empty() && wants(L"occ")) {   // (only when asked for: not a generator of the filter's)
		for (const COccSynth11::Rule& rule : opt.occ) {
			generators.push_back(std::make_unique<CFgOcc>(rule, opt.bFilterCells));
		}
	}
	if (wants(L"vfg")) {
		generators.push_back(std::make_unique<CFgVfg>(vfgMode, true));
	}
#ifdef HAVE_ONNXRUNTIME
	// (only when asked for: learned interpolators to measure ours against, not ones to ship)
	// rife, rifelite, rife426 and the others through the CPU; with gpu after the name, on the GPU
	const struct { const wchar_t* gen; const wchar_t* model; const char* name; int multiple; } rifes[] = {
		{ L"rife", L"models\\rife\\rife_v4.25.onnx", "RIFE 4.25", 32 },
		{ L"rifelite", L"models\\rife\\rife_v4.25_lite.onnx", "RIFE 4.25 lite", 128 },
		{ L"rife426", L"models\\rife\\rife_v4.26.onnx", "RIFE 4.26", 64 },
		// rife_convert.py's, the size given as the session is made: f as it is, h in half floats,
		// s05 at scale 0.5
		{ L"rife426f", L"models\\rife\\rife_v4.26_f32.onnx", "RIFE 4.26, its size known", 64 },
		{ L"rife426h", L"models\\rife\\rife_v4.26_fp16.onnx", "RIFE 4.26 fp16", 64 },
		{ L"rife426s05", L"models\\rife\\rife_v4.26_s05.onnx", "RIFE 4.26 scale 0.5", 128 },
		{ L"rife426hs05", L"models\\rife\\rife_v4.26_fp16_s05.onnx", "RIFE 4.26 fp16 scale 0.5", 128 },
	};
	for (const auto& r : rifes) {
		for (const bool bGpu : { false, true }) {
			if (!gens.empty() && wants((std::wstring(r.gen) + (bGpu ? L"gpu" : L"")).c_str())) {
				generators.push_back(std::make_unique<CFgRife>(r.model, r.name, r.multiple, bGpu));
			}
		}
	}
#endif
	if (!gens.empty() && wants(L"riferender")) {
		generators.push_back(std::make_unique<CFgRifeRender>());
	}
	if (wants(L"vfgnocut")) {
		generators.push_back(std::make_unique<CFgVfg>(vfgMode, false));
	}
#ifdef HAVE_FFX_FG
	if (wants(L"fsr")) {
		generators.push_back(std::make_unique<CFgFsr>());
	}
#endif
#ifdef HAVE_NVOFFRUC
	if (wants(L"fruc")) {
		generators.push_back(std::make_unique<CFgFruc>());
	}
#endif
	// DLSS FG and ANR load a DLL of the same name: one or the other a run.
	if (!gens.empty() && wants(L"dlssg")) {
		generators.push_back(std::make_unique<CFgNgx>(false));
	} else if (!gens.empty() && wants(L"anr")) {
		generators.push_back(std::make_unique<CFgNgx>(true));
	}

	struct Score {
		double whole[7] = {}, edge[7] = {}, inner[7] = {}, cut = 0, ms = 0;
		double occSum = 0, occN = 0;   // the masked pixels' squared differences, every pair's together
		double unSum = 0, unN = 0, coSum = 0, coN = 0;   // the same where uncovered, where covered
		int n = 0, cuts = 0, made = 0;
		bool bFailed = false;
		std::string why;
	};
	std::vector<Score> scores(generators.size());
	const int truths = step - 1;
	const int band = 64 * W / 1920;
	Tex2D_t frames[2];
	const DXGI_FORMAT frameFormat = bHdr ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
	ok = ok && SUCCEEDED(frames[0].Create(dev, frameFormat, mW, mH, Tex2D_DefaultShader))
		&& SUCCEEDED(frames[1].Create(dev, frameFormat, mW, mH, Tex2D_DefaultShader));
	// With the motion measured small: the pictures the generators read, at their own size, and
	// the vectors scaled up to it.
	Tex2D_t genFrames[2];
	FgField upField, upBack;
	if (bMotionAt) {
		ok = ok && SUCCEEDED(genFrames[0].Create(dev, frameFormat, gW, gH, Tex2D_DefaultShader))
			&& SUCCEEDED(genFrames[1].Create(dev, frameFormat, gW, gH, Tex2D_DefaultShader))
			&& upField.Create(dev, gW, gH, DXGI_FORMAT_R16G16_FLOAT) && upBack.Create(dev, gW, gH, DXGI_FORMAT_R16G16_FLOAT);
	}
	// The occlusions' column: where Optical Flow's raw field and the one the other way round
	// disagree, on the pictures as the truth has them (not with the generators made small).
	const bool bMask = src.bFlow && mW == W && gW == W;
	const int maskWiden = 4 * W / 1920;
	std::vector<uint8_t> mask, maskUn, maskCo;
	double maskPixels = 0, maskOf = 0;
	// OccFG's kNext and kPrev: the pictures either side of the pair, and Optical Flow's motion of the
	// pair's own to them, as rawBack measures the pair the other way round.
	bool bSides = false, bCamera = false;
	for (const COccSynth11::Rule& rule : opt.occ) {
		bSides = bSides || (rule.flags & (COccSynth11::kNext | COccSynth11::kPrev | COccSynth11::kLayer)) != 0;
		bCamera = bCamera || (rule.flags & COccSynth11::kLayerCam) != 0;
	}
	bSides = bSides && src.bFlow && mW == W && gW == W;
	// kLayerCam: the camera's motion stood for by the pair's median vector, the same everywhere
	Tex2D_t cameraField;
	std::vector<float> cameraValues;
	if (bCamera) {
		ok = ok && SUCCEEDED(cameraField.Create(dev, DXGI_FORMAT_R32G32_FLOAT, gW, gH, Tex2D_DefaultShader));
	}
	CDlssStabilizer nextFlow, prevFlow, nextBackFlow, prevBackFlow;
	Tex2D_t sideFrames[2];   // the picture after the pair, the picture before it
	if (bSides) {
		const CDlssStabilizer::FlowSettings plain;
		for (CDlssStabilizer* flow : { &nextFlow, &prevFlow, &nextBackFlow, &prevBackFlow }) {
			ok = ok && SUCCEEDED(flow->Create(dev, ctx, mW, mH, sp.InputLayout(), sp.VertexShader(), sp.SamplerPoint(), sp.SamplerLinear(), true, plain))
				&& flow->HasFlow();
		}
		ok = ok && SUCCEEDED(sideFrames[0].Create(dev, frameFormat, mW, mH, Tex2D_DefaultShader))
			&& SUCCEEDED(sideFrames[1].Create(dev, frameFormat, mW, mH, Tex2D_DefaultShader));
	}
	uint64_t pairSerial = 0;
	auto psnr = [&](const std::vector<uint8_t>& made, const std::vector<uint8_t>& truth, int region) {
		return bHdr ? FgPsnr10(made, truth, W, H, region, band) : FgPsnr(made, truth, W, H, false, region, band);
	};
	int pairs = 0, cutPairs = 0;
	for (size_t sIndex = 0; sIndex < segments.size(); sIndex++) {
		if (!ok) {
			break;
		}
		const FgSegment& seg = segments[sIndex];
		const FgSegment& measured = mW == W ? seg : inputs[sIndex];   // what the motion is measured on
		const FgSegment& in = bAt ? measured : seg;                   // what the generators are given
		Tex2D_t* const views = bMotionAt ? genFrames : frames;
		src.Reset();
		for (size_t i = 0, n = 0; i < seg.pics.size(); i += step, n++) {
			const int cur = n & 1;
			ctx->UpdateSubresource(frames[cur].pTexture, 0, nullptr, measured.Given()[i].data(), 4 * mW, 0);
			if (bMotionAt) {
				ctx->UpdateSubresource(genFrames[cur].pTexture, 0, nullptr, in.Given()[i].data(), 4 * gW, 0);
			}
			src.Measure(dev, ctx, fp, frames[cur].pShaderResource, n ? frames[1 - cur].pShaderResource.p : nullptr);
			if (!n) {
				FgPair first;
				first.W = gW;
				first.H = gH;
				first.bHdr = bHdr;
				first.now = &in.Given()[i];
				first.nowView = views[cur].pShaderResource;
				for (size_t g = 0; g < generators.size(); g++) {
					if (!scores[g].bFailed && !generators[g]->Begin(dev, ctx, first, scores[g].why)) {
						scores[g].bFailed = true;
					}
				}
				continue;
			}
			const size_t a = i - step;
			bool bCut = false;
			for (size_t j = a; j < i; j++) {
				bCut = bCut || seg.cutAfter[j];
			}
			(bCut ? cutPairs : pairs)++;
			FgPair p;
			p.W = gW;
			p.H = gH;
			p.bHdr = bHdr;
			p.before = &in.Given()[a];
			p.now = &in.Given()[i];
			p.beforeView = views[1 - cur].pShaderResource;
			p.nowView = views[cur].pShaderResource;
			p.vectors = src.View(dev, src.Field(source));
			p.backward = FgBackward(dev, src, source);
			if (bMotionAt) {
				CFgPasses::Constants c;
				c.size[0] = gW;
				c.size[1] = gH;
				c.srcSize[0] = mW;
				c.srcSize[1] = mH;
				fp.Run(ctx, CFgPasses::Upscale, { nullptr, nullptr, p.vectors }, upField.uav, 0, c);
				p.vectors = upField.srv;
				if (p.backward) {
					fp.Run(ctx, CFgPasses::Upscale, { nullptr, nullptr, p.backward }, upBack.uav, 0, c);
					p.backward = upBack.srv;
				}
			}
			if (opt.bCellVectors && source == SrcRaw && src.bFlow && mW == gW) {
				// The same measurement (the filter's stage), drawn at the cells' size.
				const UINT cells = opt.cells ? opt.cells : opt.bFilterCells && gW > 2560 ? 4 : 2;
				CMotionStage::Output o;
				o.width = (gW + cells - 1) / cells;
				o.height = (gH + cells - 1) / cells;
				o.bShared = false;
				p.vectors = src.View(dev, src.filterStage.Vectors(ctx, 3, o));
			}
			p.bReset = n == 1;
			p.pairId = ++pairSerial;
			if (bCamera && cameraField.pTexture) {
				std::vector<float> field;
				if (ReadField(dev, ctx, p.vectors, gW, gH, field)) {
					float median[2] = {};
					for (int c = 0; c < 2; c++) {
						std::vector<float> one(field.size() / 2);
						for (size_t k = 0; k < one.size(); k++) {
							one[k] = field[2 * k + c];
						}
						std::nth_element(one.begin(), one.begin() + one.size() / 2, one.end());
						median[c] = one[one.size() / 2];
					}
					cameraValues.resize(field.size());
					for (size_t k = 0; k < cameraValues.size(); k += 2) {
						cameraValues[k] = median[0];
						cameraValues[k + 1] = median[1];
					}
					ctx->UpdateSubresource(cameraField.pTexture, 0, nullptr, cameraValues.data(), 8 * gW, 0);
					p.camera = cameraField.pShaderResource;
				}
			}
			if (bSides) {
				// now(x) ~ next(x + n), before(x) ~ prev(x + p): each pair's second picture measured
				// against its first, from nothing
				bool bNoNext = i + step >= seg.pics.size(), bNoPrev = a < (size_t)step;
				for (size_t j = i; !bNoNext && j < i + step; j++) {
					bNoNext = seg.cutAfter[j];
				}
				for (size_t j = bNoPrev ? a : a - step; !bNoPrev && j < a; j++) {
					bNoPrev = seg.cutAfter[j];
				}
				if (!bNoNext) {
					ctx->UpdateSubresource(sideFrames[0].pTexture, 0, nullptr, measured.Given()[i + step].data(), 4 * mW, 0);
					nextFlow.Reset();
					nextFlow.PrepareMotion(ctx, sideFrames[0].pShaderResource);
					nextFlow.PrepareMotion(ctx, frames[cur].pShaderResource);
					p.next = src.View(dev, nextFlow.GetMotionVectors());
					nextBackFlow.Reset();
					nextBackFlow.PrepareMotion(ctx, frames[cur].pShaderResource);
					nextBackFlow.PrepareMotion(ctx, sideFrames[0].pShaderResource);
					p.nextBack = src.View(dev, nextBackFlow.GetMotionVectors());
				}
				if (!bNoPrev) {
					ctx->UpdateSubresource(sideFrames[1].pTexture, 0, nullptr, measured.Given()[a - step].data(), 4 * mW, 0);
					prevFlow.Reset();
					prevFlow.PrepareMotion(ctx, sideFrames[1].pShaderResource);
					prevFlow.PrepareMotion(ctx, frames[1 - cur].pShaderResource);
					p.prev = src.View(dev, prevFlow.GetMotionVectors());
					prevBackFlow.Reset();
					prevBackFlow.PrepareMotion(ctx, frames[1 - cur].pShaderResource);
					prevBackFlow.PrepareMotion(ctx, sideFrames[1].pShaderResource);
					p.prevBack = src.View(dev, prevBackFlow.GetMotionVectors());
				}
			}
			bool bMasked = false;
			if (bMask && !bCut) {
				std::vector<float> fwd, back;
				bMasked = ReadField(dev, ctx, src.View(dev, src.raw.GetMotionVectors()), W, H, fwd)
					&& ReadField(dev, ctx, src.View(dev, src.rawBack.GetMotionVectors()), W, H, back);
				if (bMasked) {
					FgOcclusionMask(fwd, back, W, H, maskWiden, mask);
					FgOcclusionMask(fwd, back, W, H, maskWiden, maskUn, 1);
					FgOcclusionMask(fwd, back, W, H, maskWiden, maskCo, 2);
					for (uint8_t v : mask) {
						maskPixels += v;
					}
					maskOf += (double)mask.size();
				}
			}
			std::string pairLog;
			if (opt.bPairLog && bMasked) {
				double un = 0;
				for (uint8_t v : maskUn) {
					un += v;
				}
				pairLog = std::format("  pair {:3}{}: uncovered {:5.1f} %", pairs + cutPairs, bCut ? " (cut)" : "", 100.0 * un / std::max<size_t>(1, maskUn.size()));
			}
			for (size_t g = 0; g < generators.size(); g++) {
				Score& s = scores[g];
				if (s.bFailed) {
					continue;
				}
				double pairUnSum = 0, pairUnN = 0;
				for (int m = 1; m <= truths; m++) {
					std::vector<uint8_t> made;
					double ms = 0;
					p.truth = bCut ? nullptr : &seg.pics[a + m];
					if (!generators[g]->Make(dev, ctx, p, (float)m / step, m, truths, made, ms, s.why)) {
						s.bFailed = true;
						break;
					}
					if (bAt) {
						std::vector<uint8_t> big;
						if (!ScaleBgra(factory, made, gW, gH, W, H, big)) {
							s.why = "the picture made could not be enlarged";
							s.bFailed = true;
							break;
						}
						made.swap(big);
					}
					const std::vector<uint8_t>& truth = seg.pics[a + m];
					if (pairs + cutPairs >= opt.saveFrom && pairs + cutPairs < opt.saveFrom + save && !bHdr) {
						SaveFgBmp(std::format(L"fg_made_{}_{}_{}.bmp", g, pairs + cutPairs, m), made, W, H);
						if (!g) {
							SaveFgBmp(std::format(L"fg_truth_{}_{}.bmp", pairs + cutPairs, m), truth, W, H);
						}
						if (opt.bSaveFields && !g && m == 1 && !bAt) {
							// the pair, the picture after it and the fields given, for a look along a row
							const int k = pairs + cutPairs;
							SaveFgBmp(std::format(L"fg_before_{}.bmp", k), seg.pics[a], W, H);
							SaveFgBmp(std::format(L"fg_now_{}.bmp", k), seg.pics[i], W, H);
							if (i + step < seg.pics.size()) {
								SaveFgBmp(std::format(L"fg_after_{}.bmp", k), seg.pics[i + step], W, H);
							}
							const std::pair<const wchar_t*, ID3D11ShaderResourceView*> fields[] = {
								{ L"v", p.vectors }, { L"w", p.backward }, { L"n", p.next }, { L"nb", p.nextBack } };
							for (const auto& f : fields) {
								std::vector<float> values;
								if (f.second && ReadField(dev, ctx, f.second, W, H, values)) {
									if (FILE* out = _wfopen(std::format(L"fg_field_{}_{}.f32", f.first, k).c_str(), L"wb")) {
										fwrite(values.data(), sizeof(float), values.size(), out);
										fclose(out);
									}
								}
							}
						}
					}
					s.ms += ms;
					s.made++;
					if (bCut) {
						s.cut += psnr(made, truth, 0);
						s.cuts++;
					} else {
						s.whole[m - 1] += psnr(made, truth, 0);
						s.edge[m - 1] += psnr(made, truth, 2);
						s.inner[m - 1] += psnr(made, truth, 1);
						if (bMasked) {
							FgMaskedError(made, truth, mask, bHdr, s.occSum, s.occN);
							FgMaskedError(made, truth, maskUn, bHdr, s.unSum, s.unN);
							FgMaskedError(made, truth, maskCo, bHdr, s.coSum, s.coN);
							if (!pairLog.empty()) {
								FgMaskedError(made, truth, maskUn, bHdr, pairUnSum, pairUnN);
							}
						}
					}
				}
				if (!s.bFailed && !bCut) {
					s.n++;
				}
				if (!pairLog.empty()) {
					const double mse = pairUnN ? pairUnSum / pairUnN : 0;
					pairLog += std::format("  {:6.2f}", mse > 0 ? 10.0 * std::log10((bHdr ? 1023.0 * 1023.0 : 255.0 * 255.0) / mse) : 99.0);
				}
			}
			if (!pairLog.empty()) {
				Out("%s\n", pairLog.c_str());
			}
		}
	}

	if (g_fgFeatures.file) {
		fclose(g_fgFeatures.file);
		g_fgFeatures.file = nullptr;
	}
	Out("\n  %zu stretches, %d pairs (and %d a cut lies between, apart); PSNR of the colour channels against the truth,\n"
		"  over the whole picture, along its edges (%d px) and inside them; then the GPU a picture made\n", segments.size(), pairs, cutPairs, band);
	const bool bOccColumn = maskOf > 0;
	if (bOccColumn) {
		Out("  occlusions: the pixels where Optical Flow's raw field and the one the other way round disagree by 2 px or more,\n"
			"  widened %d px (%.1f %% of the pictures), every pair's together; uncovered, those of the picture now (what the\n"
			"  picture before does not show), covered, those of the picture before\n", maskWiden, 100.0 * maskPixels / maskOf);
	}
	Out("  %-24s", "");
	for (int m = 1; m <= truths; m++) {
		Out("   at %d/%d: whole    edges   inside", m, step);
	}
	Out("   across a cut%s   GPU ms\n", bOccColumn ? "   occlusions  uncovered    covered" : "");
	const double peak = bHdr ? 1023.0 : 255.0;
	for (size_t g = 0; g < generators.size(); g++) {
		const Score& s = scores[g];
		Out("  %-24s", generators[g]->Name());
		if (s.bFailed && !s.n) {
			Out("   %s\n", s.why.c_str());
			continue;
		}
		for (int m = 0; m < truths; m++) {
			Out("        %8.2f %8.2f %8.2f", s.whole[m] / std::max(1, s.n), s.edge[m] / std::max(1, s.n), s.inner[m] / std::max(1, s.n));
		}
		Out("   %8.2f", s.cuts ? s.cut / s.cuts : 0);
		if (bOccColumn) {
			const auto db = [&](double sum, double n) {
				const double mse = n ? sum / n : 0;
				return mse > 0 ? 10.0 * std::log10(peak * peak / mse) : 99.0;
			};
			Out("      %8.2f   %8.2f   %8.2f", db(s.occSum, s.occN), db(s.unSum, s.unN), db(s.coSum, s.coN));
		}
		Out("     %8.2f%s\n", s.made ? s.ms / s.made : 0, s.bFailed ? ("   (stopped: " + s.why + ")").c_str() : "");
	}
	for (const auto& g : generators) {
		const std::string note = g->Note();
		if (!note.empty()) {
			Out("  %s\n", note.c_str());
		}
	}
	if (g_report) {
		fclose(g_report);
		g_report = nullptr;
	}
	generators.clear();
	factory.Release();   // before COM goes
	if (SUCCEEDED(coInit)) {
		CoUninitialize();
	}
	return ok ? 0 : 1;
}

} // namespace temporal
